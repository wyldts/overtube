#pragma once

#include "webm.hpp"

#include <cstddef>
#include <cstdint>

// Audio de los trozos HLS de YouTube ("packed audio"): cada trozo empieza con
// una etiqueta ID3 que dice su instante (PRIV com.apple.streaming.
// transportStreamTimestamp, a 90 kHz) y sigue con tramas AAC en ADTS.
class AdtsDemuxer {
public:
    enum class Result { Packet, NeedData, Error };

    void Reset();
    // packet.data apunta dentro de input y vale hasta el siguiente Next().
    Result Next(ByteBuffer& input, OpusPacket& packet);

private:
    bool m_have_base = false;
    int64_t m_base_ms = 0;       // instante de la primera trama tras la ID3
    uint64_t m_frames = 0;       // tramas desde esa ID3
    int m_sample_rate = 44100;
};
