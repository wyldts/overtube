#pragma once

#include "webm.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

// Desmultiplexor de MP4 fragmentado (el VP9 de los trozos HLS de YouTube):
// un trozo de inicialización (ftyp + moov) y después, por cada trozo,
// moof + mdat. Una sola pista. Igual que WebmDemuxer, trabaja con los datos a
// medida que llegan.
class Fmp4Demuxer {
public:
    enum class Result { Packet, NeedData, Error };

    void Reset();
    // packet.data apunta dentro de input y vale hasta el siguiente Next().
    Result Next(ByteBuffer& input, OpusPacket& packet);

private:
    struct Sample {
        uint32_t size;
        int64_t time;  // en unidades de m_timescale
    };

    bool ParseMoov(const uint8_t* data, std::size_t size);
    bool ParseMoof(const uint8_t* data, std::size_t size);

    uint32_t m_timescale = 0;
    uint32_t m_default_duration = 0;  // de trex
    uint32_t m_default_size = 0;

    std::vector<Sample> m_samples;    // los del último moof
    std::size_t m_next_sample = 0;
    uint64_t m_moof_size = 0;
    int64_t m_data_offset = 0;        // de trun, respecto al principio del moof
    bool m_in_mdat = false;
    uint64_t m_mdat_left = 0;         // bytes del mdat aún sin leer
    uint64_t m_lead_left = 0;         // relleno antes de la primera muestra
};
