#pragma once

#include "webm.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

// Desmultiplexor MPEG-TS mínimo para el vídeo H.264 de los trozos HLS de
// YouTube: una sola pista de vídeo (tipo 0x1B), un PES por fotograma. Saca
// cada fotograma en formato Annex B con su instante en ms (el mismo reloj de
// 90 kHz que el audio). Igual que los otros desmultiplexores, trabaja con los
// datos a medida que llegan; los trozos van seguidos en el mismo flujo.
class TsDemuxer {
public:
    enum class Result { Packet, NeedData, Error };

    void Reset();
    // packet.data apunta a un búfer interno y vale hasta el siguiente Next().
    // packet.timestamp_ms es el instante de decodificación (DTS, o PTS si no
    // hay); el de presentación queda en LastPtsMs().
    Result Next(ByteBuffer& input, OpusPacket& packet);
    int64_t LastPtsMs() const { return m_out_pts_ms; }

private:
    void ParsePat(const uint8_t* payload, std::size_t size);
    void ParsePmt(const uint8_t* payload, std::size_t size);
    bool StartPes(const uint8_t* payload, std::size_t size);
    bool Flush();

    int m_pmt_pid = -1;
    int m_video_pid = -1;
    std::vector<uint8_t> m_pes;     // datos del fotograma en curso
    int64_t m_pes_pts_ms = -1;
    int64_t m_pes_dts_ms = -1;
    std::size_t m_pes_expected = 0; // 0 = longitud sin fijar (hasta el siguiente PES)
    bool m_in_pes = false;
    std::vector<uint8_t> m_out;     // fotograma ya completo, entregado por Next()
    int64_t m_out_pts_ms = 0;
    int64_t m_out_dts_ms = 0;
    bool m_out_ready = false;
};

// ¿Hay un fotograma IDR (clave) entre las unidades NAL de este fotograma?
bool H264HasIdr(const uint8_t* data, std::size_t size);
