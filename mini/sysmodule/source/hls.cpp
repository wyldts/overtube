#include "hls.hpp"

#include <cstdlib>
#include <cstring>

namespace {
    // Siguiente línea de text a partir de pos, sin \r ni \n.
    bool NextLine(const std::string& text, std::size_t& pos, std::string& line) {
        if (pos >= text.size()) {
            return false;
        }
        std::size_t end = text.find('\n', pos);
        if (end == std::string::npos) {
            end = text.size();
        }
        line.assign(text, pos, end - pos);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.pop_back();
        }
        pos = end + 1;
        return true;
    }

    bool StartsWith(const std::string& text, const char* prefix) {
        return text.compare(0, std::strlen(prefix), prefix) == 0;
    }

    // Valor de un atributo (NOMBRE=valor o NOMBRE="valor") de una etiqueta.
    std::string Attribute(const std::string& line, const char* name) {
        const std::string key = std::string(name) + "=";
        std::size_t pos = 0;
        for (;;) {
            pos = line.find(key, pos);
            if (pos == std::string::npos) {
                return std::string();
            }
            // Que sea el nombre entero (no el final de otro, p. ej. "AUDIO").
            const char before = pos > 0 ? line[pos - 1] : ':';
            if (before == ':' || before == ',') {
                break;
            }
            pos += key.size();
        }
        pos += key.size();
        if (pos < line.size() && line[pos] == '"') {
            const std::size_t end = line.find('"', pos + 1);
            return line.substr(pos + 1, end == std::string::npos ? std::string::npos :
                                                                   end - pos - 1);
        }
        const std::size_t end = line.find(',', pos);
        return line.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    }
}

std::string ResolveUrl(const std::string& base_url, const std::string& uri) {
    if (uri.find("://") != std::string::npos) {
        return uri;
    }
    const std::size_t scheme = base_url.find("://");
    if (scheme == std::string::npos) {
        return uri;
    }
    if (!uri.empty() && uri[0] == '/') {
        const std::size_t host_end = base_url.find('/', scheme + 3);
        return base_url.substr(0, host_end) + uri;
    }
    std::size_t query = base_url.find('?');
    const std::size_t slash = base_url.rfind('/', query);
    return base_url.substr(0, slash + 1) + uri;
}

bool HlsPlaylist::Parse(const std::string& text, const std::string& base_url) {
    Begin(base_url);
    Feed(text.data(), text.size());
    return Finish();
}

void HlsPlaylist::Begin(const std::string& base_url) {
    m_prefix.clear();
    m_suffixes.clear();
    m_segments.clear();
    m_init_url.clear();
    m_duration_ms = 0;
    m_endlist = false;
    m_live = false;
    m_live_count = 0;
    m_media_sequence = 0;
    m_segment_ms = 5000;
    m_sq_template_head.clear();
    m_sq_template_tail.clear();
    m_base_url = base_url;
    m_partial.clear();
    m_header = false;
    m_total_s = 0;
    m_pending_duration = -1;
}

void HlsPlaylist::Feed(const char* data, std::size_t size) {
    std::size_t pos = 0;
    while (pos < size) {
        const void* found = std::memchr(data + pos, '\n', size - pos);
        if (!found) {
            m_partial.append(data + pos, size - pos);
            return;
        }
        const std::size_t end = static_cast<std::size_t>(static_cast<const char*>(found) - data);
        m_partial.append(data + pos, end - pos);
        ProcessLine(m_partial);
        m_partial.clear();
        pos = end + 1;
    }
}

bool HlsPlaylist::Finish() {
    if (!m_partial.empty()) {
        ProcessLine(m_partial);
        m_partial.clear();
    }
    m_duration_ms = static_cast<int64_t>(m_total_s * 1000.0 + 0.5);
    m_suffixes.shrink_to_fit();
    m_segments.shrink_to_fit();
    return m_header && !m_segments.empty();
}

void HlsPlaylist::ProcessLine(std::string& line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
        line.pop_back();
    }
    if (line.empty()) {
        return;
    }
    if (StartsWith(line, "#EXTM3U")) {
        m_header = true;
    } else if (StartsWith(line, "#EXT-X-MEDIA-SEQUENCE:")) {
        m_media_sequence = std::strtoull(line.c_str() + 22, nullptr, 10);
    } else if (StartsWith(line, "#EXT-X-TARGETDURATION:")) {
        const double seconds = std::strtod(line.c_str() + 22, nullptr);
        if (seconds >= 0.5 && seconds <= 30) {
            m_segment_ms = static_cast<int64_t>(seconds * 1000.0 + 0.5);
        }
    } else if (StartsWith(line, "#EXT-X-ENDLIST")) {
        m_endlist = true;
    } else if (StartsWith(line, "#EXTINF:")) {
        m_pending_duration = std::strtod(line.c_str() + 8, nullptr);
    } else if (StartsWith(line, "#EXT-X-MAP:")) {
        const std::string uri = Attribute(line, "URI");
        if (m_init_url.empty() && !uri.empty()) {
            m_init_url = ResolveUrl(m_base_url, uri);
        }
    } else if (line[0] != '#') {
        if (m_pending_duration < 0) {
            return;  // dirección sin #EXTINF: no es una lista "media"
        }
        const std::string url = ResolveUrl(m_base_url, line);
        // Plantilla para los trozos siguientes de un directo: la dirección del
        // último con el número de "/sq/N/" cambiado.
        const std::size_t sq = url.find("/sq/");
        const std::size_t number_end = sq == std::string::npos ? std::string::npos :
                                                                 url.find('/', sq + 4);
        if (number_end != std::string::npos && number_end > sq + 4) {
            m_sq_template_head.assign(url, 0, sq + 4);
            m_sq_template_tail.assign(url, number_end, std::string::npos);
        } else {
            m_sq_template_head.clear();
            m_sq_template_tail.clear();
        }
        AddUrl(url);
        m_total_s += m_pending_duration;
        m_pending_duration = -1;
    }
}

// Las direcciones comparten casi todo: se guarda la parte común una vez y de
// cada trozo, el resto. Si una dirección nueva comparte menos, lo que sobra
// de la parte común pasa al principio de lo guardado de cada trozo (solo
// ocurre con las primeras).
void HlsPlaylist::AddUrl(const std::string& url) {
    Segment segment;
    segment.start_ms = static_cast<int64_t>(m_total_s * 1000.0 + 0.5);
    if (m_segments.empty()) {
        m_prefix = url;
    } else {
        std::size_t common = 0;
        while (common < m_prefix.size() && common < url.size() && m_prefix[common] == url[common]) {
            ++common;
        }
        if (common < m_prefix.size()) {
            const std::string extra = m_prefix.substr(common);
            std::string rebuilt;
            rebuilt.reserve(m_suffixes.size() + extra.size() * m_segments.size());
            for (Segment& old : m_segments) {
                const uint32_t offset = static_cast<uint32_t>(rebuilt.size());
                rebuilt += extra;
                rebuilt.append(m_suffixes, old.suffix_offset, old.suffix_length);
                old.suffix_offset = offset;
                old.suffix_length += static_cast<uint32_t>(extra.size());
            }
            m_suffixes.swap(rebuilt);
            m_prefix.resize(common);
        }
    }
    segment.suffix_offset = static_cast<uint32_t>(m_suffixes.size());
    segment.suffix_length = static_cast<uint32_t>(url.size() - m_prefix.size());
    m_suffixes.append(url, m_prefix.size(), std::string::npos);
    m_segments.push_back(segment);
}

void HlsPlaylist::SetLive() {
    if (!CanBeLive() || m_segments.empty()) {
        return;
    }
    m_live_count = m_segments.size();
    m_live = true;
    // En directo, las direcciones salen de la plantilla.
    std::vector<Segment>().swap(m_segments);
    std::string().swap(m_suffixes);
    std::string().swap(m_prefix);
}

std::string HlsPlaylist::Url(std::size_t index) const {
    if (m_live) {
        return m_sq_template_head + std::to_string(index) + m_sq_template_tail;
    }
    if (index >= m_segments.size()) {
        return std::string();
    }
    const Segment& segment = m_segments[index];
    return m_prefix + m_suffixes.substr(segment.suffix_offset, segment.suffix_length);
}

int64_t HlsPlaylist::StartMs(std::size_t index) const {
    if (m_live) {
        return static_cast<int64_t>(index) * m_segment_ms;
    }
    if (index >= m_segments.size()) {
        return m_duration_ms;
    }
    return m_segments[index].start_ms;
}

std::size_t HlsPlaylist::SegmentAt(int64_t ms) const {
    if (m_live) {
        return ms > 0 ? static_cast<std::size_t>(ms / m_segment_ms) : 0;
    }
    std::size_t low = 0;
    std::size_t high = m_segments.size();
    while (high - low > 1) {
        const std::size_t middle = (low + high) / 2;
        if (m_segments[middle].start_ms <= ms) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return low;
}

bool g_hls_allow_360 = false;  // 240p por defecto; el overlay pide 360p si se elige

bool PickHlsVariants(const std::string& master, const std::string& base_url,
                     bool allow_vp9, bool allow_avc, HlsChoice& choice) {
    choice = HlsChoice();
    struct Audio {
        std::string group;
        std::string url;
    };
    struct Variant {
        std::string codecs;
        std::string audio_group;
        std::string url;
        int width;
        int height;
    };
    std::vector<Audio> audios;
    std::vector<Variant> variants;

    std::size_t pos = 0;
    std::string line;
    std::string pending_inf;
    while (NextLine(master, pos, line)) {
        if (StartsWith(line, "#EXT-X-MEDIA:")) {
            if (Attribute(line, "TYPE") == "AUDIO" && !Attribute(line, "URI").empty()) {
                audios.push_back({Attribute(line, "GROUP-ID"),
                                  ResolveUrl(base_url, Attribute(line, "URI"))});
            }
        } else if (StartsWith(line, "#EXT-X-STREAM-INF:")) {
            pending_inf = line;
        } else if (!line.empty() && line[0] != '#' && !pending_inf.empty()) {
            Variant variant;
            variant.codecs = Attribute(pending_inf, "CODECS");
            variant.audio_group = Attribute(pending_inf, "AUDIO");
            variant.url = ResolveUrl(base_url, line);
            const std::string resolution = Attribute(pending_inf, "RESOLUTION");
            variant.width = std::atoi(resolution.c_str());
            const std::size_t x = resolution.find('x');
            variant.height = x == std::string::npos ? 0 : std::atoi(resolution.c_str() + x + 1);
            variants.push_back(variant);
            pending_inf.clear();
        }
    }

    // Audio: el grupo que acompaña a vídeos con AAC-LC (mp4a.40.2), que es el
    // de más calidad; si no, el primero.
    for (const Variant& variant : variants) {
        if (variant.codecs.find("mp4a.40.2") == std::string::npos) {
            continue;
        }
        for (const Audio& audio : audios) {
            if (audio.group == variant.audio_group) {
                choice.audio_url = audio.url;
                break;
            }
        }
        if (!choice.audio_url.empty()) {
            break;
        }
    }
    if (choice.audio_url.empty() && !audios.empty()) {
        choice.audio_url = audios[0].url;
    }

    // Vídeo: 360p (solo H.264) mejor que 240p, y 240p mejor que 144p; VP9
    // mejor que H.264 a igual tamaño (gasta menos); a igualdad, más fotogramas
    // por segundo (aparece después en la lista de YouTube). El tamaño es el
    // lado corto, para que los vídeos verticales (240x426) también valgan.
    int best_score = -1;
    for (const Variant& variant : variants) {
        const bool vp9 = variant.codecs.compare(0, 4, "vp09") == 0;
        const bool avc = variant.codecs.compare(0, 4, "avc1") == 0;
        if ((vp9 && !allow_vp9) || (avc && !allow_avc) || (!vp9 && !avc)) {
            continue;
        }
        const int side = variant.width > 0 && variant.width < variant.height ? variant.width
                                                                             : variant.height;
        int score;
        if (side == 360 && avc && g_hls_allow_360) {
            score = 30;  // H.264 de 360p: unos 10 MB de los 14 del Mini (VP9 no se ha medido)
        } else if (side == 240) {
            score = 20;
        } else if (side == 144) {
            score = 10;
        } else {
            continue;  // más grande no cabe en la memoria del Mini
        }
        if (vp9) {
            score += 5;
        }
        if (score >= best_score) {
            best_score = score;
            choice.video_url = variant.url;
            choice.video_codec = vp9 ? "vp9" : "avc";
            choice.video_width = variant.width;
            choice.video_height = variant.height;
        }
    }
    // Sin audio aparte, el audio va dentro del vídeo: el Mini no lo admite.
    return !choice.audio_url.empty();
}
