#include "webm.hpp"

#include <cstring>

namespace {
    // Identificadores Matroska/WebM.
    constexpr uint32_t kSegment = 0x18538067;
    constexpr uint32_t kInfo = 0x1549A966;
    constexpr uint32_t kTimecodeScale = 0x2AD7B1;
    constexpr uint32_t kTracks = 0x1654AE6B;
    constexpr uint32_t kTrackEntry = 0xAE;
    constexpr uint32_t kTrackNumber = 0xD7;
    constexpr uint32_t kTrackType = 0x83;
    constexpr uint32_t kCodecPrivate = 0x63A2;
    constexpr uint32_t kAudio = 0xE1;
    constexpr uint32_t kChannels = 0x9F;
    constexpr uint32_t kCluster = 0x1F43B675;
    constexpr uint32_t kTimecode = 0xE7;
    constexpr uint32_t kSimpleBlock = 0xA3;
    constexpr uint32_t kBlockGroup = 0xA0;
    constexpr uint32_t kBlock = 0xA1;

    constexpr uint64_t kMaxLeafSize = 256 * 1024;

    bool IsMaster(uint32_t id) {
        return id == kSegment || id == kInfo || id == kTracks || id == kTrackEntry ||
            id == kAudio || id == kCluster || id == kBlockGroup;
    }

    bool IsLeafWeRead(uint32_t id) {
        return id == kTimecodeScale || id == kTrackNumber || id == kTrackType ||
            id == kCodecPrivate || id == kChannels || id == kTimecode ||
            id == kSimpleBlock || id == kBlock;
    }

    // Identificador EBML (conserva los bits de longitud). Devuelve su longitud,
    // 0 si faltan datos o -1 si no es válido.
    int ReadElementId(const uint8_t* p, std::size_t available, uint32_t& id) {
        if (available < 1) {
            return 0;
        }
        int length;
        if (p[0] & 0x80) length = 1;
        else if (p[0] & 0x40) length = 2;
        else if (p[0] & 0x20) length = 3;
        else if (p[0] & 0x10) length = 4;
        else return -1;
        if (available < static_cast<std::size_t>(length)) {
            return 0;
        }
        id = 0;
        for (int i = 0; i < length; ++i) {
            id = (id << 8) | p[i];
        }
        return length;
    }

    // Entero de longitud variable (vint). unknown: todos los bits a 1.
    int ReadVint(const uint8_t* p, std::size_t available, uint64_t& value,
                 bool* unknown) {
        if (available < 1) {
            return 0;
        }
        int length = 1;
        uint8_t mask = 0x80;
        while (length <= 8 && !(p[0] & mask)) {
            mask >>= 1;
            ++length;
        }
        if (length > 8) {
            return -1;
        }
        if (available < static_cast<std::size_t>(length)) {
            return 0;
        }
        value = p[0] & (mask - 1);
        bool all_ones = value == static_cast<uint64_t>(mask - 1);
        for (int i = 1; i < length; ++i) {
            value = (value << 8) | p[i];
            if (p[i] != 0xFF) {
                all_ones = false;
            }
        }
        if (unknown) {
            *unknown = all_ones;
        }
        return length;
    }

    uint64_t ReadUint(const uint8_t* p, std::size_t size) {
        uint64_t value = 0;
        for (std::size_t i = 0; i < size && i < 8; ++i) {
            value = (value << 8) | p[i];
        }
        return value;
    }
}

void ByteBuffer::Append(const void* data, std::size_t size) {
    if (m_pos > 0) {
        m_data.erase(m_data.begin(), m_data.begin() + m_pos);
        m_pos = 0;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    m_data.insert(m_data.end(), bytes, bytes + size);
}

void WebmDemuxer::Reset(bool from_start) {
    m_resync = !from_start;
    m_skip = 0;
    m_cluster_timecode = 0;
    m_block.clear();
    m_frame_offsets.clear();
    m_frame_sizes.clear();
    m_next_frame = 0;
}

WebmDemuxer::Result WebmDemuxer::Resync(ByteBuffer& input) {
    for (;;) {
        const uint8_t* p = input.Data();
        const std::size_t available = input.Available();
        std::size_t i = 0;
        bool found = false;
        for (; i + 4 <= available; ++i) {
            if (p[i] == 0x1F && p[i + 1] == 0x43 && p[i + 2] == 0xB6 && p[i + 3] == 0x75) {
                found = true;
                break;
            }
        }
        if (!found) {
            // Guardar los 3 últimos bytes por si el identificador queda partido.
            const std::size_t keep = available < 3 ? available : 3;
            input.Consume(available - keep);
            return Result::NeedData;
        }
        input.Consume(i);
        p = input.Data();
        const std::size_t rest = input.Available();
        uint64_t size;
        bool unknown;
        const int size_length = ReadVint(p + 4, rest - 4, size, &unknown);
        if (size_length == 0) {
            return Result::NeedData;
        }
        if (size_length < 0) {
            input.Consume(1);
            continue;
        }
        if (rest < static_cast<std::size_t>(4 + size_length + 1)) {
            return Result::NeedData;
        }
        // Un Cluster de verdad empieza por su Timecode.
        if (p[4 + size_length] != 0xE7) {
            input.Consume(1);
            continue;
        }
        m_resync = false;
        return Result::Packet;
    }
}

bool WebmDemuxer::ParseBlock(const uint8_t* data, std::size_t size) {
    uint64_t track;
    const int track_length = ReadVint(data, size, track, nullptr);
    if (track_length <= 0 || size < static_cast<std::size_t>(track_length) + 3) {
        return false;
    }
    m_frame_offsets.clear();
    m_frame_sizes.clear();
    m_next_frame = 0;
    if (m_audio_track && track != m_audio_track) {
        return true;
    }

    const int16_t relative = static_cast<int16_t>((data[track_length] << 8) |
                                                  data[track_length + 1]);
    const uint8_t flags = data[track_length + 2];
    std::size_t pos = track_length + 3;
    const int lacing = (flags >> 1) & 3;

    m_block.assign(data, data + size);
    const uint8_t* block = m_block.data();
    m_block_timestamp_ms = static_cast<int64_t>(
        (m_cluster_timecode + relative) * static_cast<int64_t>(m_timecode_scale) / 1000000);

    if (lacing == 0) {
        m_frame_offsets.push_back(pos);
        m_frame_sizes.push_back(size - pos);
        return true;
    }

    if (pos >= size) {
        return false;
    }
    const std::size_t count = static_cast<std::size_t>(block[pos]) + 1;
    ++pos;
    std::vector<std::size_t> lengths(count, 0);

    if (lacing == 1) {  // Xiph
        for (std::size_t i = 0; i + 1 < count; ++i) {
            std::size_t length = 0;
            uint8_t byte;
            do {
                if (pos >= size) {
                    return false;
                }
                byte = block[pos++];
                length += byte;
            } while (byte == 255);
            lengths[i] = length;
        }
    } else if (lacing == 3) {  // EBML
        uint64_t first;
        int n = ReadVint(block + pos, size - pos, first, nullptr);
        if (n <= 0) {
            return false;
        }
        pos += n;
        lengths[0] = first;
        int64_t previous = static_cast<int64_t>(first);
        for (std::size_t i = 1; i + 1 < count; ++i) {
            uint64_t raw;
            n = ReadVint(block + pos, size - pos, raw, nullptr);
            if (n <= 0) {
                return false;
            }
            pos += n;
            const int64_t bias = (int64_t(1) << (7 * n - 1)) - 1;
            previous += static_cast<int64_t>(raw) - bias;
            if (previous < 0) {
                return false;
            }
            lengths[i] = static_cast<std::size_t>(previous);
        }
    } else {  // tamaño fijo
        const std::size_t remaining = size - pos;
        if (remaining % count != 0) {
            return false;
        }
        for (std::size_t i = 0; i < count; ++i) {
            lengths[i] = remaining / count;
        }
    }

    if (lacing != 2) {
        std::size_t used = 0;
        for (std::size_t i = 0; i + 1 < count; ++i) {
            used += lengths[i];
        }
        if (pos + used > size) {
            return false;
        }
        lengths[count - 1] = size - pos - used;
    }

    for (std::size_t i = 0; i < count; ++i) {
        if (pos + lengths[i] > size) {
            m_frame_offsets.clear();
            m_frame_sizes.clear();
            return false;
        }
        m_frame_offsets.push_back(pos);
        m_frame_sizes.push_back(lengths[i]);
        pos += lengths[i];
    }
    return true;
}

WebmDemuxer::Result WebmDemuxer::Next(ByteBuffer& input, OpusPacket& packet) {
    for (;;) {
        if (m_next_frame < m_frame_sizes.size()) {
            packet.timestamp_ms = m_block_timestamp_ms;
            packet.data = m_block.data() + m_frame_offsets[m_next_frame];
            packet.size = m_frame_sizes[m_next_frame];
            ++m_next_frame;
            return Result::Packet;
        }

        if (m_skip) {
            const uint64_t count = m_skip < input.Available() ? m_skip : input.Available();
            input.Consume(static_cast<std::size_t>(count));
            m_skip -= count;
            if (m_skip) {
                return Result::NeedData;
            }
            continue;
        }

        if (m_resync) {
            if (Resync(input) == Result::NeedData) {
                return Result::NeedData;
            }
            continue;
        }

        const uint8_t* p = input.Data();
        const std::size_t available = input.Available();
        uint32_t id;
        const int id_length = ReadElementId(p, available, id);
        if (id_length == 0) {
            return Result::NeedData;
        }
        if (id_length < 0) {
            m_resync = true;  // datos corruptos: buscar el siguiente Cluster
            continue;
        }
        uint64_t size;
        bool unknown = false;
        const int size_length = ReadVint(p + id_length, available - id_length, size, &unknown);
        if (size_length == 0) {
            return Result::NeedData;
        }
        if (size_length < 0) {
            input.Consume(1);
            m_resync = true;
            continue;
        }
        const std::size_t header = static_cast<std::size_t>(id_length + size_length);

        if (IsMaster(id)) {
            input.Consume(header);
            continue;
        }
        if (unknown) {
            input.Consume(header);
            m_resync = true;
            continue;
        }
        if (!IsLeafWeRead(id) || size > kMaxLeafSize) {
            input.Consume(header);
            m_skip = size;
            continue;
        }
        if (available < header + size) {
            return Result::NeedData;
        }

        const uint8_t* data = p + header;
        const std::size_t length = static_cast<std::size_t>(size);
        switch (id) {
        case kTimecodeScale: {
            const uint64_t scale = ReadUint(data, length);
            m_timecode_scale = scale ? scale : 1000000;
            break;
        }
        case kTimecode:
            m_cluster_timecode = static_cast<int64_t>(ReadUint(data, length));
            break;
        case kTrackNumber:
            m_current_track = ReadUint(data, length);
            break;
        case kTrackType:
            if (ReadUint(data, length) == m_track_type && !m_audio_track) {
                m_audio_track = m_current_track;
            }
            break;
        case kChannels:
            m_channels = static_cast<int>(ReadUint(data, length));
            break;
        case kCodecPrivate:
            if (length >= 10 && std::memcmp(data, "OpusHead", 8) == 0) {
                m_channels = data[9];
            }
            break;
        case kSimpleBlock:
        case kBlock:
            if (!ParseBlock(data, length)) {
                input.Consume(header + length);
                return Result::Error;
            }
            break;
        default:
            break;
        }
        input.Consume(header + length);
    }
}

namespace {
    constexpr uint32_t kEbmlHeader = 0x1A45DFA3;
    constexpr uint32_t kCues = 0x1C53BB6B;
    constexpr uint32_t kCuePoint = 0xBB;
    constexpr uint32_t kCueTime = 0xB3;
    constexpr uint32_t kCueTrackPositions = 0xB7;
    constexpr uint32_t kCueClusterPosition = 0xF1;

    // Lee la cabecera de un elemento en data[pos..size). false si no cabe.
    bool ReadHeader(const uint8_t* data, std::size_t size, std::size_t pos,
                    uint32_t& id, uint64_t& length, std::size_t& header) {
        if (pos >= size) {
            return false;
        }
        const int id_length = ReadElementId(data + pos, size - pos, id);
        if (id_length <= 0) {
            return false;
        }
        bool unknown = false;
        const int size_length = ReadVint(data + pos + id_length, size - pos - id_length,
                                         length, &unknown);
        if (size_length <= 0) {
            return false;
        }
        if (unknown) {
            length = UINT64_MAX;
        }
        header = static_cast<std::size_t>(id_length + size_length);
        return true;
    }

    void ParseCuePoint(const uint8_t* data, std::size_t end, std::size_t pos,
                       uint64_t scale, uint64_t segment_data, std::vector<CuePoint>& cues) {
        int64_t time = -1;
        uint64_t position = UINT64_MAX;
        while (pos < end) {
            uint32_t id;
            uint64_t length;
            std::size_t header;
            if (!ReadHeader(data, end, pos, id, length, header) ||
                length > end - pos - header) {
                return;
            }
            const uint8_t* value = data + pos + header;
            if (id == kCueTime) {
                time = static_cast<int64_t>(ReadUint(value, length));
            } else if (id == kCueTrackPositions) {
                // Dentro: CueTrack, CueClusterPosition...
                std::size_t inner = pos + header;
                const std::size_t inner_end = inner + length;
                while (inner < inner_end) {
                    uint32_t child;
                    uint64_t child_length;
                    std::size_t child_header;
                    if (!ReadHeader(data, inner_end, inner, child, child_length, child_header) ||
                        child_length > inner_end - inner - child_header) {
                        break;
                    }
                    if (child == kCueClusterPosition && position == UINT64_MAX) {
                        position = ReadUint(data + inner + child_header, child_length);
                    }
                    inner += child_header + child_length;
                }
            }
            pos += header + length;
        }
        if (time >= 0 && position != UINT64_MAX) {
            cues.push_back({static_cast<int64_t>(time * scale / 1000000),
                            segment_data + position});
        }
    }
}

bool ParseWebmIndex(const uint8_t* data, std::size_t size, std::vector<CuePoint>& cues) {
    cues.clear();
    uint32_t id;
    uint64_t length;
    std::size_t header;
    std::size_t pos = 0;
    // Cabecera EBML.
    if (!ReadHeader(data, size, pos, id, length, header) || id != kEbmlHeader) {
        return false;
    }
    pos += header + length;
    // Segment: las posiciones del índice cuentan desde el comienzo de sus datos.
    if (!ReadHeader(data, size, pos, id, length, header) || id != kSegment) {
        return false;
    }
    pos += header;
    const uint64_t segment_data = pos;
    uint64_t scale = 1000000;

    while (pos < size) {
        if (!ReadHeader(data, size, pos, id, length, header)) {
            break;
        }
        if (id == kCluster) {
            break;  // el índice siempre va antes que el audio en los de YouTube
        }
        if (length == UINT64_MAX || length > size - pos - header) {
            if (id == kCues) {
                return false;  // no se descargó entero
            }
            break;
        }
        const std::size_t body = pos + header;
        const std::size_t end = body + static_cast<std::size_t>(length);
        if (id == kInfo) {
            std::size_t inner = body;
            while (inner < end) {
                uint32_t child;
                uint64_t child_length;
                std::size_t child_header;
                if (!ReadHeader(data, end, inner, child, child_length, child_header) ||
                    child_length > end - inner - child_header) {
                    break;
                }
                if (child == kTimecodeScale) {
                    const uint64_t value = ReadUint(data + inner + child_header, child_length);
                    scale = value ? value : 1000000;
                }
                inner += child_header + child_length;
            }
        } else if (id == kCues) {
            std::size_t inner = body;
            while (inner < end) {
                uint32_t child;
                uint64_t child_length;
                std::size_t child_header;
                if (!ReadHeader(data, end, inner, child, child_length, child_header) ||
                    child_length > end - inner - child_header) {
                    break;
                }
                if (child == kCuePoint) {
                    ParseCuePoint(data, inner + child_header + child_length,
                                  inner + child_header, scale, segment_data, cues);
                }
                inner += child_header + child_length;
            }
            return !cues.empty();
        }
        pos = end;
    }
    return false;
}
