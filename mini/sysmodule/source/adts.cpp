#include "adts.hpp"

#include <cstring>

namespace {
    constexpr int kSampleRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                    22050, 16000, 12000, 11025, 8000,  7350};

    bool IsAdtsSync(const uint8_t* data) {
        return data[0] == 0xFF && (data[1] & 0xF6) == 0xF0;
    }

    bool IsId3(const uint8_t* data) {
        return data[0] == 'I' && data[1] == 'D' && data[2] == '3';
    }

    uint32_t SyncSafe(const uint8_t* data) {
        return (static_cast<uint32_t>(data[0] & 0x7F) << 21) |
               (static_cast<uint32_t>(data[1] & 0x7F) << 14) |
               (static_cast<uint32_t>(data[2] & 0x7F) << 7) | (data[3] & 0x7F);
    }

    // Busca el instante (90 kHz) en los marcos PRIV de una etiqueta ID3.
    bool FindTimestamp(const uint8_t* tag, std::size_t size, int64_t& pts) {
        static const char kOwner[] = "com.apple.streaming.transportStreamTimestamp";
        const int version = tag[3];
        std::size_t pos = 10;
        while (pos + 10 <= size) {
            const uint8_t* frame = tag + pos;
            if (frame[0] == 0) {
                break;  // relleno
            }
            const uint32_t frame_size = version >= 4 ? SyncSafe(frame + 4) :
                (static_cast<uint32_t>(frame[4]) << 24) | (frame[5] << 16) |
                (frame[6] << 8) | frame[7];
            if (pos + 10 + frame_size > size) {
                break;
            }
            if (std::memcmp(frame, "PRIV", 4) == 0 &&
                frame_size >= sizeof(kOwner) + 8 &&
                std::memcmp(frame + 10, kOwner, sizeof(kOwner)) == 0) {
                const uint8_t* value = frame + 10 + sizeof(kOwner);
                uint64_t raw = 0;
                for (int i = 0; i < 8; ++i) {
                    raw = (raw << 8) | value[i];
                }
                pts = static_cast<int64_t>(raw & 0x1FFFFFFFFULL);
                return true;
            }
            pos += 10 + frame_size;
        }
        return false;
    }
}

void AdtsDemuxer::Reset() {
    m_have_base = false;
    m_base_ms = 0;
    m_frames = 0;
}

AdtsDemuxer::Result AdtsDemuxer::Next(ByteBuffer& input, OpusPacket& packet) {
    for (;;) {
        const std::size_t available = input.Available();
        if (available < 10) {
            return Result::NeedData;
        }
        const uint8_t* data = input.Data();
        if (IsId3(data)) {
            std::size_t tag_size = 10 + SyncSafe(data + 6);
            if (data[5] & 0x10) {
                tag_size += 10;  // pie de la etiqueta
            }
            if (available < tag_size) {
                return Result::NeedData;
            }
            int64_t pts = 0;
            if (FindTimestamp(data, tag_size, pts)) {
                m_base_ms = pts / 90;
                m_frames = 0;
                m_have_base = true;
            }
            input.Consume(tag_size);
            continue;
        }
        if (IsAdtsSync(data)) {
            const int rate_index = (data[2] >> 2) & 0x0F;
            const std::size_t frame_length = (static_cast<std::size_t>(data[3] & 0x03) << 11) |
                (static_cast<std::size_t>(data[4]) << 3) | (data[5] >> 5);
            if (rate_index >= 13 || frame_length < 7) {
                input.Consume(1);
                continue;
            }
            if (available < frame_length) {
                return Result::NeedData;
            }
            m_sample_rate = kSampleRates[rate_index];
            const int blocks = (data[6] & 0x03) + 1;
            packet.data = data;
            packet.size = frame_length;
            // Sin ID3 todavía (no debería pasar): se cuenta desde 0.
            packet.timestamp_ms = m_base_ms +
                static_cast<int64_t>(m_frames * 1000 / static_cast<uint64_t>(m_sample_rate));
            m_frames += 1024ULL * blocks;
            input.Consume(frame_length);
            return Result::Packet;
        }
        // Basura: avanzar hasta la siguiente cabecera reconocible.
        std::size_t skip = 1;
        while (skip + 3 <= available && !IsAdtsSync(data + skip) && !IsId3(data + skip)) {
            ++skip;
        }
        input.Consume(skip);
    }
}
