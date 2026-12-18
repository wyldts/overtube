#include "aac.hpp"

#include "audio.hpp"
#include "util.hpp"

#include "faad2/libfaad/neaacdec.h"

#include <cmath>
#include <cstring>

namespace {
    constexpr std::size_t kMaxFrameBytes = 8192;  // ADTS: 13 bits de longitud

    int16_t Clip(float value) {
        if (value > 32767.0f) return 32767;
        if (value < -32768.0f) return -32768;
        return static_cast<int16_t>(std::lrintf(value));
    }

    NeAACDecHandle Faad(void* decoder) { return static_cast<NeAACDecHandle>(decoder); }
}

bool AacDecoder::Init() {
    m_decoder = NeAACDecOpen();
    if (!m_decoder) {
        Log("AAC: sin memoria para el decodificador");
        return false;
    }
    NeAACDecConfigurationPtr config = NeAACDecGetCurrentConfiguration(Faad(m_decoder));
    config->outputFormat = FAAD_FMT_16BIT;
    config->downMatrix = 1;  // 5.1 y demás, a estéreo
    config->defObjectType = LC;
    if (!NeAACDecSetConfiguration(Faad(m_decoder), config)) {
        Log("AAC: configuración no aceptada");
        Exit();
        return false;
    }
    m_stereo.resize(2048 * 2);
    m_frame.reserve(kMaxFrameBytes);
    m_started = false;
    return true;
}

void AacDecoder::Exit() {
    if (m_decoder) {
        NeAACDecClose(Faad(m_decoder));
        m_decoder = nullptr;
    }
    m_started = false;
}

void AacDecoder::Reset() {
    if (m_decoder) {
        // Tras un salto: la trama siguiente no depende de la anterior.
        NeAACDecPostSeekReset(Faad(m_decoder), 0);
    }
    std::memset(m_history, 0, sizeof(m_history));
    m_position = 1.0;
    m_rate = 0;
}

int AacDecoder::Decode(const uint8_t* data, std::size_t size, int16_t* out, int max_frames) {
    if (!m_decoder || size == 0 || size > kMaxFrameBytes) {
        return -1;
    }
    m_frame.assign(data, data + size);
    if (!m_started) {
        // La primera trama: FAAD2 saca de la cabecera ADTS el tipo, la
        // frecuencia y los canales.
        unsigned long rate = 0;
        unsigned char channels = 0;
        if (NeAACDecInit(Faad(m_decoder), m_frame.data(), static_cast<unsigned long>(size),
                         &rate, &channels) < 0) {
            return -1;
        }
        m_started = true;
    }
    NeAACDecFrameInfo info;
    std::memset(&info, 0, sizeof(info));
    const int16_t* pcm = static_cast<const int16_t*>(
        NeAACDecDecode(Faad(m_decoder), &info, m_frame.data(), static_cast<unsigned long>(size)));
    if (info.error != 0) {
        return -1;
    }
    if (!pcm || info.channels == 0 || info.samplerate == 0 || info.samples == 0) {
        return 0;  // p. ej. la trama que se salta tras un salto
    }
    const int channels = info.channels;
    const int frames = static_cast<int>(info.samples / channels);
    m_delay_ms = static_cast<int64_t>(frames) * 1000 / static_cast<int64_t>(info.samplerate);
    if (static_cast<std::size_t>(frames) * 2 > m_stereo.size()) {
        m_stereo.resize(static_cast<std::size_t>(frames) * 2);
    }
    // A estéreo: mono se duplica; con más canales (sin mezclar) AAC pone
    // primero el central, así que izquierda y derecha son el 2.º y el 3.º.
    for (int i = 0; i < frames; ++i) {
        const int16_t* source = pcm + i * channels;
        if (channels == 1) {
            m_stereo[i * 2] = m_stereo[i * 2 + 1] = source[0];
        } else if (channels == 2) {
            m_stereo[i * 2] = source[0];
            m_stereo[i * 2 + 1] = source[1];
        } else {
            m_stereo[i * 2] = source[1];
            m_stereo[i * 2 + 1] = source[2];
        }
    }
    return Resample(m_stereo.data(), frames, static_cast<int>(info.samplerate), out, max_frames);
}

// Catmull-Rom entre muestras: sin filtros largos, suficiente para pasar de
// 44,1 a 48 kHz en un reproductor pequeño, y continuo entre bloques.
int AacDecoder::Resample(const int16_t* stereo, int frames, int rate, int16_t* out,
                         int max_frames) {
    if (rate == AudioOut::kSampleRate) {
        const int count = frames < max_frames ? frames : max_frames;
        std::memcpy(out, stereo, static_cast<std::size_t>(count) * 2 * sizeof(int16_t));
        return count;
    }
    if (rate != m_rate) {
        std::memset(m_history, 0, sizeof(m_history));
        m_position = 1.0;
        m_rate = rate;
    }
    const double step = static_cast<double>(rate) / AudioOut::kSampleRate;
    // Trabajo: las 3 muestras guardadas + las nuevas.
    const int total = frames + 3;
    m_work.resize(static_cast<std::size_t>(total) * 2);
    for (int i = 0; i < 3; ++i) {
        m_work[i * 2] = m_history[i][0];
        m_work[i * 2 + 1] = m_history[i][1];
    }
    for (int i = 0; i < frames; ++i) {
        m_work[(i + 3) * 2] = stereo[i * 2];
        m_work[(i + 3) * 2 + 1] = stereo[i * 2 + 1];
    }
    int written = 0;
    double position = m_position;
    while (written < max_frames) {
        const int index = static_cast<int>(position);
        if (index + 2 >= total) {
            break;
        }
        const float t = static_cast<float>(position - index);
        const float t2 = t * t;
        const float t3 = t2 * t;
        for (int channel = 0; channel < 2; ++channel) {
            const float p0 = m_work[(index - 1) * 2 + channel];
            const float p1 = m_work[index * 2 + channel];
            const float p2 = m_work[(index + 1) * 2 + channel];
            const float p3 = m_work[(index + 2) * 2 + channel];
            const float value = 0.5f * ((2.0f * p1) + (-p0 + p2) * t +
                                        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                                        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
            out[written * 2 + channel] = Clip(value);
        }
        ++written;
        position += step;
    }
    // Guardar las tres últimas y llevar la posición al siguiente bloque.
    for (int i = 0; i < 3; ++i) {
        m_history[i][0] = m_work[(total - 3 + i) * 2];
        m_history[i][1] = m_work[(total - 3 + i) * 2 + 1];
    }
    m_position = position - frames;
    if (m_position < 1.0) {
        m_position = 1.0;  // solo si max_frames cortó la salida
    }
    return written;
}
