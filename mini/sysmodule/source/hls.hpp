#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Lista de reproducción HLS de un solo flujo (audio o vídeo) de YouTube: los
// trozos de unos 5 s de un vídeo, con su instante y su dirección.
//
// Las direcciones de los trozos comparten casi todo (servidor, firma...), así
// que se guarda la parte común una vez y de cada trozo solo lo que cambia:
// un vídeo de 3 horas ocupa unos cientos de KB en lugar de varios MB.
class HlsPlaylist {
public:
    // Lee una lista "media" (#EXTINF + dirección por trozo). base_url sirve
    // para las direcciones relativas.
    bool Parse(const std::string& text, const std::string& base_url);

    // La misma lectura por partes, a medida que llega la descarga: la lista de
    // un vídeo de 12 horas pesa 11 MB, más que la memoria del Mini.
    void Begin(const std::string& base_url);
    void Feed(const char* data, std::size_t size);
    bool Finish();

    std::size_t Count() const { return m_live ? m_live_count : m_segments.size(); }
    std::string Url(std::size_t index) const;
    int64_t StartMs(std::size_t index) const;
    int64_t DurationMs() const { return m_duration_ms; }
    // Trozo que contiene el instante ms (el último si se pasa del final).
    std::size_t SegmentAt(int64_t ms) const;

    // Directo (lista sin #EXT-X-ENDLIST con /sq/N/ en las direcciones, tras
    // SetLive): los trozos se numeran por su número de secuencia de YouTube
    // (el mismo en el audio y en el vídeo) y el instante de cada uno es
    // número × duración del trozo. Url() vale también para los trozos que aún
    // no están en la lista (se cambia el número en la dirección del último),
    // StartMs y SegmentAt siguen esa cuenta y Count() es lo que trae la lista.
    bool CanBeLive() const { return !m_endlist && !m_sq_template_head.empty(); }
    // Pasa a modo directo (si se puede) y suelta las direcciones guardadas.
    void SetLive();
    bool Live() const { return m_live; }
    int64_t SegmentMs() const { return m_segment_ms; }
    uint64_t FirstSequence() const { return m_media_sequence; }
    // Último trozo que traía la lista al leerla.
    uint64_t LastSequence() const {
        const std::size_t count = Count();
        return m_media_sequence + (count ? count - 1 : 0);
    }
    // Segmento de inicialización (#EXT-X-MAP, solo en MP4 fragmentado).
    const std::string& InitUrl() const { return m_init_url; }

private:
    struct Segment {
        int64_t start_ms;
        uint32_t suffix_offset;
        uint32_t suffix_length;
    };

    std::string m_prefix;
    std::string m_suffixes;
    std::vector<Segment> m_segments;
    void ProcessLine(std::string& line);
    void AddUrl(const std::string& url);

    std::string m_init_url;
    int64_t m_duration_ms = 0;

    // Directo.
    bool m_endlist = false;
    bool m_live = false;
    std::size_t m_live_count = 0;
    uint64_t m_media_sequence = 0;
    int64_t m_segment_ms = 5000;
    std::string m_sq_template_head;  // dirección del último trozo hasta "/sq/"
    std::string m_sq_template_tail;  // y desde la "/" que sigue al número

    // Lectura en curso.
    std::string m_base_url;
    std::string m_partial;
    bool m_header = false;
    double m_total_s = 0;
    double m_pending_duration = -1;
};

using HlsPlaylistPtr = std::shared_ptr<const HlsPlaylist>;

// Variante elegida de una lista "master" de YouTube.
struct HlsChoice {
    std::string audio_url;   // lista del audio AAC (vacía = no hay)
    std::string video_url;   // lista del vídeo (vacía = no hay)
    std::string video_codec; // "vp9" o "avc"
    int video_width = 0;
    int video_height = 0;
};

// Elige en la lista "master" el audio AAC-LC (si no, el que haya) y el vídeo
// más pequeño que se pueda decodificar (VP9 si viene en MP4 fragmentado o
// H.264), preferiblemente de 360p (si g_hls_allow_360) o 240p.
extern bool g_hls_allow_360;  // «calidad 360» / «calidad 240» (por defecto 240p)
bool PickHlsVariants(const std::string& master, const std::string& base_url,
                     bool allow_vp9, bool allow_avc, HlsChoice& choice);

// Directo: pasa los instantes de los trozos (PTS a 90 kHz de MPEG-TS, en ms,
// que vuelven a 0 cada 26,5 h) a la cuenta de la lista (número de trozo ×
// duración). El audio fija la referencia con su primer trozo y el vídeo usa
// la misma, así que los dos quedan a la par.
struct LiveClock {
    bool valid = false;
    int64_t ref_raw_ms = 0;  // instante del trozo en su reloj
    int64_t ref_pos_ms = 0;  // el mismo instante en la cuenta de la lista

    int64_t Map(int64_t raw_ms) const {
        constexpr int64_t kWrapMs = (1LL << 33) / 90;
        int64_t delta = raw_ms - ref_raw_ms;
        while (delta < -kWrapMs / 2) delta += kWrapMs;
        while (delta > kWrapMs / 2) delta -= kWrapMs;
        return ref_pos_ms + delta;
    }
};

// Dirección absoluta de uri respecto a base_url.
std::string ResolveUrl(const std::string& base_url, const std::string& uri);
