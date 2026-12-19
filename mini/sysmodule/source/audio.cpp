#include "audio.hpp"

#include "util.hpp"

#include <cstdlib>
#include <cstring>

bool AudioOut::Init() {
    Result rc = audoutInitialize();
    if (R_FAILED(rc)) {
        Log("audoutInitialize falló: 0x%x", rc);
        return false;
    }
    if (audoutGetSampleRate() != kSampleRate || audoutGetChannelCount() != kChannels) {
        Log("audout con formato inesperado: %u Hz, %u canales", audoutGetSampleRate(),
            audoutGetChannelCount());
    }

    const std::size_t bytes = kBlockFrames * kChannels * sizeof(int16_t);
    m_block_bytes = (bytes + 0xFFF) & ~static_cast<std::size_t>(0xFFF);
    m_memory = std::aligned_alloc(0x1000, m_block_bytes * kBlockCount);
    if (!m_memory) {
        Log("sin memoria para el audio");
        audoutExit();
        return false;
    }
    std::memset(m_memory, 0, m_block_bytes * kBlockCount);
    for (int i = 0; i < kBlockCount; ++i) {
        Block& block = m_blocks[i];
        block.samples = reinterpret_cast<int16_t*>(static_cast<uint8_t*>(m_memory) +
                                                   m_block_bytes * i);
        block.buffer.next = nullptr;
        block.buffer.buffer = block.samples;
        block.buffer.buffer_size = m_block_bytes;
        block.buffer.data_size = 0;
        block.buffer.data_offset = 0;
        block.queued = false;
    }
    m_pending.reserve(static_cast<std::size_t>(kBlockFrames) * kChannels * 2);

    rc = audoutStartAudioOut();
    if (R_FAILED(rc)) {
        Log("audoutStartAudioOut falló: 0x%x", rc);
        std::free(m_memory);
        m_memory = nullptr;
        audoutExit();
        return false;
    }
    m_ready = true;
    return true;
}

void AudioOut::Exit() {
    if (!m_ready) {
        return;
    }
    audoutStopAudioOut();
    bool flushed;
    audoutFlushAudioOutBuffers(&flushed);
    audoutExit();
    std::free(m_memory);
    m_memory = nullptr;
    m_ready = false;
}

void AudioOut::Push(const int16_t* pcm, std::size_t frames, int64_t start_ms) {
    if (m_pending_frames == 0) {
        m_pending_start_ms = start_ms;
        m_pending.clear();
    }
    m_pending.insert(m_pending.end(), pcm, pcm + frames * kChannels);
    m_pending_frames += frames;
}

bool AudioOut::NeedsData() const {
    if (!m_ready) {
        return false;
    }
    // Hay hueco en la cola y lo pendiente no llega a un bloque.
    return m_queued < kBlockCount && m_pending_frames < static_cast<std::size_t>(kBlockFrames);
}

void AudioOut::Reclaim() {
    AudioOutBuffer* released = nullptr;
    u32 count = 0;
    while (R_SUCCEEDED(audoutGetReleasedAudioOutBuffer(&released, &count)) && count > 0 &&
           released) {
        for (Block& block : m_blocks) {
            if (&block.buffer == released && block.queued) {
                block.queued = false;
                --m_queued;
                m_position_ms = block.start_ms + block.media_ms;
                m_clock_ms = m_position_ms;
                m_clock_at = NowMs();
                break;
            }
        }
        released = nullptr;
        count = 0;
    }
}

void AudioOut::Submit(std::size_t frames) {
    Block* free_block = nullptr;
    for (Block& block : m_blocks) {
        if (!block.queued) {
            free_block = &block;
            break;
        }
    }
    if (!free_block) {
        return;
    }
    const std::size_t samples = frames * kChannels;
    if (m_software_gain >= 0.999f) {
        std::memcpy(free_block->samples, m_pending.data(), samples * sizeof(int16_t));
    } else {
        const int gain = static_cast<int>(m_software_gain * 65536.0f);
        for (std::size_t i = 0; i < samples; ++i) {
            free_block->samples[i] = static_cast<int16_t>((m_pending[i] * gain) >> 16);
        }
    }
    const int64_t media_ms =
        static_cast<int64_t>(frames) * 1000 * m_speed / (100LL * kSampleRate);
    free_block->start_ms = m_pending_start_ms;
    free_block->media_ms = media_ms;
    free_block->frames = frames;
    free_block->buffer.next = nullptr;
    free_block->buffer.data_size = samples * sizeof(int16_t);
    free_block->buffer.data_offset = 0;
    armDCacheFlush(free_block->samples, free_block->buffer.data_size);
    if (R_FAILED(audoutAppendAudioOutBuffer(&free_block->buffer))) {
        Log("audoutAppendAudioOutBuffer falló");
        return;
    }
    free_block->queued = true;
    ++m_queued;
    if (m_clock_at == 0) {
        m_clock_ms = free_block->start_ms;
        m_clock_at = NowMs();
    }

    // Lo que sobra pasa a ser el principio de lo pendiente.
    m_pending.erase(m_pending.begin(), m_pending.begin() + samples);
    m_pending_frames -= frames;
    m_pending_start_ms += media_ms;
}

void AudioOut::Pump() {
    if (!m_ready) {
        return;
    }
    Reclaim();
    while (m_queued < kBlockCount && m_pending_frames >= static_cast<std::size_t>(kBlockFrames)) {
        const int before = m_queued;
        Submit(kBlockFrames);
        if (m_queued == before) {
            break;
        }
    }
}

void AudioOut::Drain() {
    Pump();
    while (m_ready && m_pending_frames > 0 && m_queued < kBlockCount) {
        const std::size_t frames = m_pending_frames < static_cast<std::size_t>(kBlockFrames) ?
            m_pending_frames : kBlockFrames;
        const int before = m_queued;
        Submit(frames);
        if (m_queued == before) {
            break;
        }
    }
}

void AudioOut::Flush(int64_t position_ms) {
    m_pending.clear();
    m_pending_frames = 0;
    m_position_ms = position_ms;
    m_clock_ms = position_ms;
    m_clock_at = 0;
    if (!m_ready) {
        return;
    }
    audoutStopAudioOut();
    bool flushed = false;
    audoutFlushAudioOutBuffers(&flushed);
    AudioOutBuffer* released = nullptr;
    u32 count = 0;
    while (R_SUCCEEDED(audoutGetReleasedAudioOutBuffer(&released, &count)) && count > 0) {
        released = nullptr;
        count = 0;
    }
    for (Block& block : m_blocks) {
        block.queued = false;
    }
    m_queued = 0;
    audoutStartAudioOut();
}

int64_t AudioOut::SmoothPositionMs() const {
    if (m_clock_at == 0 || m_queued == 0) {
        return m_position_ms;
    }
    int64_t elapsed = (NowMs() - m_clock_at) * m_speed / 100;
    // Como mucho un bloque: si el audio se atasca, el vídeo espera.
    const int64_t block_ms = static_cast<int64_t>(kBlockFrames) * 1000 * m_speed / (100LL * kSampleRate);
    if (elapsed > block_ms) {
        elapsed = block_ms;
    }
    return m_clock_ms + elapsed;
}

void AudioOut::SetVolume(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    const float volume = percent / 100.0f;
    if (m_ready && R_SUCCEEDED(audoutSetAudioOutVolume(volume))) {
        m_software_gain = 1.0f;
    } else {
        m_software_gain = volume;
    }
}
