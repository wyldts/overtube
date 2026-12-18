#include "downloader.hpp"

#include "util.hpp"

#include <cstdio>

namespace {
    constexpr std::size_t kThreadStack = 0x20000;
    constexpr int kThreadPriority = 0x2B;  // algo más que el hilo principal (0x2C)
    constexpr int kMaxRetries = 4;
    constexpr int kMaxLiveWaits = 45;  // unos 45 s sin trozo nuevo: fin del directo
}

bool Downloader::Start() {
    mutexInit(&m_mutex);
    condvarInit(&m_wake);
    if (!m_http.Init()) {
        return false;
    }
    Result rc = threadCreate(&m_thread, &Downloader::ThreadEntry, this, nullptr,
                             kThreadStack, kThreadPriority, -2);
    if (R_FAILED(rc)) {
        Log("no se pudo crear el hilo de descarga: 0x%x", rc);
        return false;
    }
    rc = threadStart(&m_thread);
    if (R_FAILED(rc)) {
        threadClose(&m_thread);
        return false;
    }
    m_thread_started = true;
    return true;
}

void Downloader::Exit() {
    if (m_thread_started) {
        mutexLock(&m_mutex);
        m_quit = true;
        ++m_generation;
        condvarWakeAll(&m_wake);
        mutexUnlock(&m_mutex);
        threadWaitForExit(&m_thread);
        threadClose(&m_thread);
        m_thread_started = false;
    }
    m_http.Exit();
}

void Downloader::Open(const std::string& url, const std::string& user_agent,
                      uint64_t content_length, uint64_t offset) {
    mutexLock(&m_mutex);
    ++m_generation;
    m_url = url;
    m_user_agent = user_agent;
    m_length = content_length;
    m_next_offset = offset < content_length ? offset : content_length;
    m_playlist.reset();
    m_data.clear();
    m_error = 0;
    condvarWakeAll(&m_wake);
    mutexUnlock(&m_mutex);
}

void Downloader::OpenSegments(const HlsPlaylistPtr& playlist, const std::string& user_agent,
                              std::size_t first_segment) {
    mutexLock(&m_mutex);
    ++m_generation;
    m_playlist = playlist;
    m_url = "hls";  // no vacío: hay algo abierto
    m_user_agent = user_agent;
    m_with_init = playlist && !playlist->InitUrl().empty();
    if (playlist && playlist->Live()) {
        // Directo: first_segment es el número de trozo de YouTube y no hay fin.
        m_first_segment = first_segment;
        m_length = 1ULL << 40;
    } else {
        const std::size_t count = playlist ? playlist->Count() : 0;
        m_first_segment = first_segment < count ? first_segment : count;
        m_length = (count - m_first_segment) + (m_with_init ? 1 : 0);
    }
    m_live_waits = 0;
    m_next_offset = 0;
    m_data.clear();
    m_error = 0;
    condvarWakeAll(&m_wake);
    mutexUnlock(&m_mutex);
}

void Downloader::Close() {
    mutexLock(&m_mutex);
    ++m_generation;
    m_url.clear();
    m_playlist.reset();
    m_data.clear();
    m_data.shrink_to_fit();
    m_error = 0;
    mutexUnlock(&m_mutex);
}

std::size_t Downloader::Read(ByteBuffer& out) {
    // Como mucho 128 KB cada vez: así el búfer del decodificador no crece
    // hasta el tamaño de un trozo HLS entero (con 360p, casi 1 MB).
    constexpr std::size_t kMaxRead = 128 * 1024;
    mutexLock(&m_mutex);
    const std::size_t count = m_data.size() < kMaxRead ? m_data.size() : kMaxRead;
    if (count) {
        out.Append(m_data.data(), count);
        m_data.erase(m_data.begin(), m_data.begin() + static_cast<std::ptrdiff_t>(count));
        condvarWakeAll(&m_wake);  // hay hueco: que siga descargando
    }
    mutexUnlock(&m_mutex);
    return count;
}

bool Downloader::Finished() {
    mutexLock(&m_mutex);
    const bool finished = !m_url.empty() && m_next_offset >= m_length && m_data.empty();
    mutexUnlock(&m_mutex);
    return finished;
}

int Downloader::Error() {
    mutexLock(&m_mutex);
    const int error = m_error;
    mutexUnlock(&m_mutex);
    return error;
}

void Downloader::ThreadEntry(void* self) {
    static_cast<Downloader*>(self)->Run();
}

bool Downloader::Fetch(uint64_t generation, const std::string& url,
                       const std::string& user_agent, uint64_t from, uint64_t to,
                       int& http_status) {
    char range[64];
    std::snprintf(range, sizeof(range), "%crange=%llu-%llu",
                  url.find('?') == std::string::npos ? '?' : '&',
                  static_cast<unsigned long long>(from), static_cast<unsigned long long>(to));
    const std::vector<std::string> headers = {
        "User-Agent: " + user_agent,
        "Accept: */*",
        "Origin: https://www.youtube.com",
        "Referer: https://www.youtube.com/",
    };
    Http::Response response;
    const bool ok = m_http.Stream(url + range, headers,
        [this, generation](const void* data, std::size_t size) {
            mutexLock(&m_mutex);
            const bool current = generation == m_generation && !m_quit;
            if (current) {
                const uint8_t* bytes = static_cast<const uint8_t*>(data);
                m_data.insert(m_data.end(), bytes, bytes + size);
                m_next_offset += size;
            }
            mutexUnlock(&m_mutex);
            return current;
        }, response);
    http_status = static_cast<int>(response.status);
    if (!ok && response.error != "cancelado") {
        Log("descarga %llu-%llu: %s", static_cast<unsigned long long>(from),
            static_cast<unsigned long long>(to), response.error.c_str());
    }
    return ok;
}

// Un trozo HLS entero: se guarda aparte y se entrega solo si llega completo.
bool Downloader::FetchSegment(uint64_t generation, const std::string& url,
                              const std::string& user_agent, int& http_status) {
    const std::vector<std::string> headers = {
        "User-Agent: " + user_agent,
        "Accept: */*",
    };
    std::vector<uint8_t>& segment = m_segment;
    segment.clear();
    Http::Response response;
    const bool ok = m_http.Stream(url, headers,
        [this, generation, &segment](const void* data, std::size_t size) {
            mutexLock(&m_mutex);
            const bool current = generation == m_generation && !m_quit;
            mutexUnlock(&m_mutex);
            if (current) {
                const uint8_t* bytes = static_cast<const uint8_t*>(data);
                segment.insert(segment.end(), bytes, bytes + size);
            }
            return current;
        }, response);
    http_status = static_cast<int>(response.status);
    if (!ok) {
        // Un 404 no se apunta: en un directo es lo normal mientras el trozo
        // siguiente no existe (se pide cada segundo), y si no, el reproductor
        // ya lo dice al pedir otra URL.
        if (response.error != "cancelado" && response.status != 404) {
            Log("descarga de trozo HLS: %s", response.error.c_str());
        }
        return false;
    }
    mutexLock(&m_mutex);
    if (generation == m_generation && !m_quit) {
        if (m_data.empty()) {
            m_data.swap(segment);  // sin copiar (el trozo puede ser de casi 1 MB)
        } else {
            m_data.insert(m_data.end(), segment.begin(), segment.end());
        }
        ++m_next_offset;
    }
    mutexUnlock(&m_mutex);
    return true;
}

void Downloader::Run() {
    int failures = 0;
    int64_t live_logged_ms = 0;
    for (;;) {
        mutexLock(&m_mutex);
        while (!m_quit && (m_url.empty() || m_error != 0 || m_next_offset >= m_length ||
                           m_data.size() >= m_high_water)) {
            condvarWaitTimeout(&m_wake, &m_mutex, 500'000'000ULL);
        }
        if (m_quit) {
            mutexUnlock(&m_mutex);
            return;
        }
        const uint64_t generation = m_generation;
        const std::string user_agent = m_user_agent;
        const uint64_t from = m_next_offset;
        int status = 0;
        bool ok;
        const bool live = m_playlist && m_playlist->Live();
        if (m_playlist) {
            const HlsPlaylistPtr playlist = m_playlist;
            std::string url;
            if (m_with_init && from == 0) {
                url = playlist->InitUrl();
            } else {
                url = playlist->Url(m_first_segment + from - (m_with_init ? 1 : 0));
            }
            mutexUnlock(&m_mutex);
            ok = FetchSegment(generation, url, user_agent, status);
        } else {
            const std::string url = m_url;
            uint64_t to = from + m_chunk - 1;
            if (to >= m_length) {
                to = m_length - 1;
            }
            mutexUnlock(&m_mutex);
            ok = Fetch(generation, url, user_agent, from, to, status);
        }

        mutexLock(&m_mutex);
        const bool stale = generation != m_generation;
        bool live_wait = false;
        if (!stale && ok) {
            m_live_waits = 0;
        }
        if (!stale && !ok && live && status == 404 && m_live_waits < kMaxLiveWaits) {
            // Directo: el trozo aún no existe (YouTube lo publica cada pocos
            // segundos). Se espera y se vuelve a pedir; si no llega en mucho
            // rato, el directo ha acabado o la dirección caducó.
            ++m_live_waits;
            live_wait = true;
            failures = 0;
        } else if (!stale && !ok) {
            const bool progressed = m_next_offset > from;
            if (status == 403 || status == 404 || status == 410) {
                m_error = status;  // la URL ya no vale: el reproductor pedirá otra
                failures = 0;
            } else if (!progressed && ++failures >= kMaxRetries) {
                m_error = -1;
                failures = 0;
            }
        } else {
            failures = 0;
        }
        mutexUnlock(&m_mutex);

        if (live_wait) {
            const int64_t now = NowMs();
            if (now - live_logged_ms > 60000) {
                live_logged_ms = now;
                Log("directo: esperando el trozo %llu",
                    static_cast<unsigned long long>(m_first_segment + from));
            }
            svcSleepThread(1'000'000'000ULL);
        } else if (!ok && !stale && failures > 0) {
            svcSleepThread(1'000'000'000ULL * failures);
        }
    }
}
