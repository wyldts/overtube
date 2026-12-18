#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Decodifica AAC (LC o HE-AAC) con FAAD2 (third_party/faad2, GPL-2.0 o
// posterior: "Code from FAAD2 is copyright (c) Nero AG, www.nero.com") y lo
// pasa a estéreo de 16 bits a 48 kHz, lo que espera AudioOut.
//
// (El AAC de ffmpeg no sirve aquí: sus tablas ocupan unos 17 MB, más que la
// memoria del Mini. Helix, el que había antes, tiene una licencia (RPSL) que
// no se puede juntar con la GPL de ffmpeg.)
class AacDecoder {
public:
    bool Init();
    void Exit();
    // Vacía el estado (tras un salto).
    void Reset();

    // Una trama ADTS completa (con cabecera). Devuelve los fotogramas
    // estéreo a 48 kHz escritos en out (como mucho max_frames), o -1 si
    // falla.
    int Decode(const uint8_t* data, std::size_t size, int16_t* out, int max_frames);

    // FAAD2 entrega cada trama una trama tarde (el solapamiento de la MDCT):
    // lo que sale con el paquete N suena en el instante del paquete N-1. Esto
    // es la duración de una trama en ms, para restarla del instante.
    int64_t DelayMs() const { return m_delay_ms; }

private:
    int Resample(const int16_t* stereo, int frames, int rate, int16_t* out, int max_frames);

    void* m_decoder = nullptr;
    bool m_started = false;         // ya leyó la cabecera ADTS (NeAACDecInit)
    int64_t m_delay_ms = 0;
    std::vector<int16_t> m_stereo;  // pasada a estéreo
    std::vector<uint8_t> m_frame;   // copia de la trama (FAAD2 no la toma const)

    // Remuestreo (interpolación cúbica de Catmull-Rom): las tres últimas
    // muestras del bloque anterior y la posición de la siguiente de salida.
    std::vector<float> m_work;
    float m_history[3][2] = {};
    double m_position = 1.0;
    int m_rate = 0;
};
