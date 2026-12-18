#include "fmp4.hpp"

#include <cstring>

namespace {
    uint32_t Be32(const uint8_t* data) {
        return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
               (static_cast<uint32_t>(data[2]) << 8) | data[3];
    }

    uint64_t Be64(const uint8_t* data) {
        return (static_cast<uint64_t>(Be32(data)) << 32) | Be32(data + 4);
    }

    bool IsType(const uint8_t* type, const char* name) {
        return std::memcmp(type, name, 4) == 0;
    }

    // Recorre las cajas de [data, data + size) y llama a visit(tipo, contenido,
    // tamaño) con cada una. Devuelve false si alguna está mal formada.
    template <typename Visit>
    bool ForEachBox(const uint8_t* data, std::size_t size, Visit visit) {
        std::size_t pos = 0;
        while (pos + 8 <= size) {
            uint64_t box_size = Be32(data + pos);
            const uint8_t* type = data + pos + 4;
            std::size_t header = 8;
            if (box_size == 1) {
                if (pos + 16 > size) {
                    return false;
                }
                box_size = Be64(data + pos + 8);
                header = 16;
            } else if (box_size == 0) {
                box_size = size - pos;
            }
            if (box_size < header || box_size > size - pos) {
                return false;
            }
            if (!visit(type, data + pos + header, static_cast<std::size_t>(box_size - header))) {
                return false;
            }
            pos += static_cast<std::size_t>(box_size);
        }
        return true;
    }
}

void Fmp4Demuxer::Reset() {
    // La escala de tiempo y los valores por defecto vienen del trozo de
    // inicialización, que se vuelve a bajar tras cada salto.
    m_timescale = 0;
    m_default_duration = 0;
    m_default_size = 0;
    m_samples.clear();
    m_next_sample = 0;
    m_moof_size = 0;
    m_data_offset = 0;
    m_in_mdat = false;
    m_mdat_left = 0;
    m_lead_left = 0;
}

bool Fmp4Demuxer::ParseMoov(const uint8_t* data, std::size_t size) {
    return ForEachBox(data, size, [this](const uint8_t* type, const uint8_t* body,
                                         std::size_t length) {
        if (IsType(type, "trak") || IsType(type, "mdia") || IsType(type, "mvex")) {
            return ParseMoov(body, length);
        }
        if (IsType(type, "mdhd") && length >= 24) {
            const bool v1 = body[0] == 1;
            if (v1 && length < 32) {
                return false;
            }
            m_timescale = Be32(body + (v1 ? 20 : 12));
        } else if (IsType(type, "trex") && length >= 24) {
            m_default_duration = Be32(body + 12);
            m_default_size = Be32(body + 16);
        }
        return true;
    });
}

bool Fmp4Demuxer::ParseMoof(const uint8_t* data, std::size_t size) {
    uint32_t default_duration = m_default_duration;
    uint32_t default_size = m_default_size;
    int64_t base_time = 0;
    bool have_offset = false;
    return ForEachBox(data, size, [&](const uint8_t* type, const uint8_t* body,
                                      std::size_t length) {
        if (IsType(type, "traf")) {
            return ParseMoof(body, length);
        }
        if (IsType(type, "tfhd") && length >= 8) {
            const uint32_t flags = Be32(body) & 0xFFFFFF;
            std::size_t pos = 8;
            if (flags & 0x1) pos += 8;   // base-data-offset
            if (flags & 0x2) pos += 4;   // sample-description-index
            if (flags & 0x8) {
                if (pos + 4 > length) return false;
                default_duration = Be32(body + pos);
                pos += 4;
            }
            if (flags & 0x10) {
                if (pos + 4 > length) return false;
                default_size = Be32(body + pos);
                pos += 4;
            }
        } else if (IsType(type, "tfdt") && length >= 8) {
            base_time = body[0] == 1 && length >= 12 ? static_cast<int64_t>(Be64(body + 4)) :
                                                       static_cast<int64_t>(Be32(body + 4));
        } else if (IsType(type, "trun") && length >= 8) {
            const uint32_t flags = Be32(body) & 0xFFFFFF;
            const uint32_t count = Be32(body + 4);
            std::size_t pos = 8;
            if (flags & 0x1) {
                if (pos + 4 > length) return false;
                if (!have_offset) {
                    m_data_offset = static_cast<int32_t>(Be32(body + pos));
                    have_offset = true;
                }
                pos += 4;
            }
            if (flags & 0x4) pos += 4;   // first-sample-flags
            std::size_t per_sample = 0;
            if (flags & 0x100) per_sample += 4;
            if (flags & 0x200) per_sample += 4;
            if (flags & 0x400) per_sample += 4;
            if (flags & 0x800) per_sample += 4;
            if (count > 100000 || pos + per_sample * count > length) {
                return false;
            }
            // El instante sigue donde acabó el trun anterior.
            int64_t time = m_samples.empty() ? base_time :
                m_samples.back().time + static_cast<int64_t>(default_duration);
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t duration = default_duration;
                uint32_t sample_size = default_size;
                if (flags & 0x100) { duration = Be32(body + pos); pos += 4; }
                if (flags & 0x200) { sample_size = Be32(body + pos); pos += 4; }
                if (flags & 0x400) pos += 4;
                if (flags & 0x800) pos += 4;
                m_samples.push_back({sample_size, time});
                time += duration;
            }
        }
        return true;
    });
}

Fmp4Demuxer::Result Fmp4Demuxer::Next(ByteBuffer& input, OpusPacket& packet) {
    for (;;) {
        const std::size_t available = input.Available();
        if (m_in_mdat) {
            if (m_lead_left > 0) {
                const std::size_t skip = available < m_lead_left ?
                    available : static_cast<std::size_t>(m_lead_left);
                input.Consume(skip);
                m_lead_left -= skip;
                m_mdat_left -= skip;
                if (m_lead_left > 0) {
                    return Result::NeedData;
                }
                continue;
            }
            if (m_next_sample < m_samples.size()) {
                const Sample& sample = m_samples[m_next_sample];
                if (sample.size > m_mdat_left) {
                    m_samples.clear();  // no cabe: el moof no cuadra con el mdat
                    continue;
                }
                if (available < sample.size) {
                    return Result::NeedData;
                }
                packet.data = input.Data();
                packet.size = sample.size;
                packet.timestamp_ms = m_timescale ?
                    sample.time * 1000 / static_cast<int64_t>(m_timescale) : 0;
                input.Consume(sample.size);
                m_mdat_left -= sample.size;
                ++m_next_sample;
                return Result::Packet;
            }
            // Resto del mdat sin muestras conocidas: se salta.
            const std::size_t skip = available < m_mdat_left ?
                available : static_cast<std::size_t>(m_mdat_left);
            input.Consume(skip);
            m_mdat_left -= skip;
            if (m_mdat_left > 0) {
                return Result::NeedData;
            }
            m_in_mdat = false;
            continue;
        }

        if (available < 8) {
            return Result::NeedData;
        }
        const uint8_t* data = input.Data();
        uint64_t box_size = Be32(data);
        std::size_t header = 8;
        if (box_size == 1) {
            if (available < 16) {
                return Result::NeedData;
            }
            box_size = Be64(data + 8);
            header = 16;
        }
        const uint8_t* type = data + 4;
        if (box_size < header) {
            // Datos dañados: se descarta todo lo que hay y se espera al
            // siguiente trozo, que empieza con una caja.
            input.Consume(available);
            return Result::Error;
        }
        if (IsType(type, "mdat")) {
            input.Consume(header);
            m_in_mdat = true;
            m_mdat_left = box_size - header;
            m_next_sample = 0;
            // Normalmente las muestras empiezan justo tras la cabecera del
            // mdat; si trun dice que más adelante, se salta lo de en medio.
            const int64_t lead = m_data_offset - static_cast<int64_t>(m_moof_size + header);
            m_lead_left = lead > 0 && static_cast<uint64_t>(lead) <= m_mdat_left ?
                static_cast<uint64_t>(lead) : 0;
            continue;
        }
        if (IsType(type, "moov") || IsType(type, "moof")) {
            if (box_size > 4 * 1024 * 1024) {
                input.Consume(available);
                return Result::Error;
            }
            if (available < box_size) {
                return Result::NeedData;
            }
            bool ok;
            if (IsType(type, "moov")) {
                ok = ParseMoov(data + header, static_cast<std::size_t>(box_size - header));
            } else {
                m_samples.clear();
                m_next_sample = 0;
                m_data_offset = static_cast<int64_t>(box_size) + 8;
                m_moof_size = box_size;
                ok = ParseMoof(data + header, static_cast<std::size_t>(box_size - header));
            }
            input.Consume(static_cast<std::size_t>(box_size));
            if (!ok) {
                m_samples.clear();
                return Result::Error;
            }
            continue;
        }
        // ftyp, styp, sidx, emsg, free...: se saltan.
        if (available < box_size) {
            m_in_mdat = true;  // saltar como si fuera un mdat sin muestras
            m_samples.clear();
            m_lead_left = 0;
            m_mdat_left = box_size;
            continue;
        }
        input.Consume(static_cast<std::size_t>(box_size));
    }
}
