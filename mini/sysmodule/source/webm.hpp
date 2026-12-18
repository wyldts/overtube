#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Bytes descargados pendientes de procesar.
class ByteBuffer {
public:
    const uint8_t* Data() const { return m_data.data() + m_pos; }
    std::size_t Available() const { return m_data.size() - m_pos; }
    void Consume(std::size_t count) { m_pos += count; }
    void Append(const void* data, std::size_t size);
    void Clear() { m_data.clear(); m_pos = 0; }

private:
    std::vector<uint8_t> m_data;
    std::size_t m_pos = 0;
};

struct OpusPacket {
    int64_t timestamp_ms;
    const uint8_t* data;
    std::size_t size;
};

// Desmultiplexor WebM (Matroska) mínimo para el audio Opus y el vídeo VP9 de
// YouTube (una pista por archivo).
// Recorre los elementos "en plano": entra en los contenedores que importan y
// salta el resto, así que puede trabajar con el archivo a trozos.
class WebmDemuxer {
public:
    enum class Result { Packet, NeedData, Error };

    // from_start: el flujo empieza en el byte 0. Si no, se busca el primer
    // Cluster (para empezar a mitad de archivo tras un salto).
    void Reset(bool from_start);

    Result Next(ByteBuffer& input, OpusPacket& packet);

    int Channels() const { return m_channels; }

    // Pista que se extrae: 2 = audio (por defecto), 1 = vídeo.
    void SetTrackType(uint64_t type) { m_track_type = type; }

private:
    bool ParseBlock(const uint8_t* data, std::size_t size);
    Result Resync(ByteBuffer& input);

    bool m_resync = false;
    uint64_t m_skip = 0;
    uint64_t m_timecode_scale = 1000000;  // ns por unidad (1 ms)
    int64_t m_cluster_timecode = 0;
    uint64_t m_audio_track = 0;           // 0 = el primero que aparezca
    uint64_t m_current_track = 0;
    uint64_t m_track_type = 2;
    int m_channels = 2;

    std::vector<uint8_t> m_block;
    std::vector<std::size_t> m_frame_offsets;
    std::vector<std::size_t> m_frame_sizes;
    std::size_t m_next_frame = 0;
    int64_t m_block_timestamp_ms = 0;
};

// Punto de acceso del índice (Cues): instante y byte absoluto del Cluster.
struct CuePoint {
    int64_t time_ms;
    uint64_t offset;
};

// Lee la cabecera y el índice de un WebM a partir de sus primeros bytes
// (desde el byte 0 hasta el final de indexRange). Devuelve false si no
// encuentra el índice.
bool ParseWebmIndex(const uint8_t* data, std::size_t size, std::vector<CuePoint>& cues);
