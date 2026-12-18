#include "ts.hpp"

namespace {
    constexpr std::size_t kPacketSize = 188;
    constexpr std::size_t kMaxFrame = 2 * 1024 * 1024;  // un fotograma no puede ser mayor

    // Instante de 33 bits de una cabecera PES, en ms.
    int64_t ReadTimestampMs(const uint8_t* p) {
        const int64_t value = (static_cast<int64_t>(p[0] >> 1) & 7) << 30 |
                              static_cast<int64_t>(p[1]) << 22 |
                              static_cast<int64_t>(p[2] >> 1) << 15 |
                              static_cast<int64_t>(p[3]) << 7 | p[4] >> 1;
        return value / 90;
    }
}

void TsDemuxer::Reset() {
    m_pmt_pid = -1;
    m_video_pid = -1;
    m_pes.clear();
    m_pes_pts_ms = -1;
    m_pes_dts_ms = -1;
    m_pes_expected = 0;
    m_in_pes = false;
    m_out.clear();
    m_out_ready = false;
}

void TsDemuxer::ParsePat(const uint8_t* payload, std::size_t size) {
    if (size < 1) return;
    const std::size_t start = 1 + payload[0];  // pointer_field
    if (size < start + 12) return;
    const uint8_t* section = payload + start;
    const std::size_t length = ((section[1] & 0x0F) << 8) | section[2];
    // Primer programa que no sea el 0 (la tabla de red).
    for (std::size_t i = 8; i + 4 <= 3 + length - 4 && start + i + 4 <= size; i += 4) {
        const int program = (section[i] << 8) | section[i + 1];
        if (program != 0) {
            m_pmt_pid = ((section[i + 2] & 0x1F) << 8) | section[i + 3];
            return;
        }
    }
}

void TsDemuxer::ParsePmt(const uint8_t* payload, std::size_t size) {
    if (size < 1) return;
    const std::size_t start = 1 + payload[0];
    if (size < start + 12) return;
    const uint8_t* section = payload + start;
    const std::size_t avail = size - start;
    const std::size_t length = ((section[1] & 0x0F) << 8) | section[2];
    const std::size_t end = 3 + length - 4 < avail ? 3 + length - 4 : avail;
    const std::size_t info_length = ((section[10] & 0x0F) << 8) | section[11];
    for (std::size_t i = 12 + info_length; i + 5 <= end;) {
        const int stream_type = section[i];
        const int pid = ((section[i + 1] & 0x1F) << 8) | section[i + 2];
        const std::size_t es_info = ((section[i + 3] & 0x0F) << 8) | section[i + 4];
        if (stream_type == 0x1B) {  // H.264
            m_video_pid = pid;
            return;
        }
        i += 5 + es_info;
    }
}

// Pasa el fotograma en curso a la salida. false si no había nada.
bool TsDemuxer::Flush() {
    if (!m_in_pes) {
        return false;
    }
    m_in_pes = false;
    if (m_pes.empty() || m_pes_pts_ms < 0) {
        m_pes.clear();
        return false;
    }
    m_out.swap(m_pes);
    m_pes.clear();
    m_out_pts_ms = m_pes_pts_ms;
    m_out_dts_ms = m_pes_dts_ms >= 0 ? m_pes_dts_ms : m_pes_pts_ms;
    m_out_ready = true;
    return true;
}

bool TsDemuxer::StartPes(const uint8_t* payload, std::size_t size) {
    if (size < 9 || payload[0] != 0 || payload[1] != 0 || payload[2] != 1) {
        return false;
    }
    const std::size_t pes_length = (payload[4] << 8) | payload[5];
    const int flags = payload[7];
    const std::size_t header_length = payload[8];
    if (size < 9 + header_length) {
        return false;
    }
    m_pes_pts_ms = -1;
    m_pes_dts_ms = -1;
    if ((flags & 0x80) && header_length >= 5) {
        m_pes_pts_ms = ReadTimestampMs(payload + 9);
    }
    if ((flags & 0xC0) == 0xC0 && header_length >= 10) {
        m_pes_dts_ms = ReadTimestampMs(payload + 14);
    }
    m_pes_expected = pes_length ? pes_length - 3 - header_length : 0;
    m_pes.clear();
    m_pes.insert(m_pes.end(), payload + 9 + header_length, payload + size);
    m_in_pes = true;
    return true;
}

TsDemuxer::Result TsDemuxer::Next(ByteBuffer& input, OpusPacket& packet) {
    m_out_ready = false;
    for (;;) {
        if (m_out_ready) {
            packet.data = m_out.data();
            packet.size = m_out.size();
            packet.timestamp_ms = m_out_dts_ms;
            return Result::Packet;
        }
        // Buscar la sincronía (0x47) si hace falta.
        while (input.Available() >= kPacketSize && input.Data()[0] != 0x47) {
            input.Consume(1);
        }
        if (input.Available() < kPacketSize) {
            return Result::NeedData;
        }
        const uint8_t* p = input.Data();
        const int pid = ((p[1] & 0x1F) << 8) | p[2];
        const bool unit_start = (p[1] & 0x40) != 0;
        const int adaptation = (p[3] >> 4) & 3;
        std::size_t offset = 4;
        if (adaptation & 2) {
            offset += 1 + p[4];
        }
        if (!(adaptation & 1) || offset >= kPacketSize) {
            input.Consume(kPacketSize);
            continue;
        }
        const uint8_t* payload = p + offset;
        const std::size_t size = kPacketSize - offset;

        if (pid == 0 && unit_start) {
            ParsePat(payload, size);
        } else if (pid == m_pmt_pid && unit_start) {
            ParsePmt(payload, size);
        } else if (pid == m_video_pid && m_video_pid >= 0) {
            if (unit_start) {
                Flush();
                StartPes(payload, size);
            } else if (m_in_pes) {
                if (m_pes.size() + size > kMaxFrame) {
                    m_pes.clear();
                    m_in_pes = false;  // dañado: se descarta
                } else {
                    m_pes.insert(m_pes.end(), payload, payload + size);
                }
            }
            if (m_in_pes && m_pes_expected && m_pes.size() >= m_pes_expected) {
                m_pes.resize(m_pes_expected);
                Flush();
            }
        }
        input.Consume(kPacketSize);
    }
}

bool H264HasIdr(const uint8_t* data, std::size_t size) {
    for (std::size_t i = 0; i + 3 < size; ++i) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            const int type = data[i + 3] & 0x1F;
            if (type == 5) {
                return true;
            }
            i += 2;
        }
    }
    return false;
}
