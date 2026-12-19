#include "browse.hpp"

#include "account.hpp"
#include "cJSON.h"
#include "h264.hpp"
#include "thumbnail.hpp"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <cstdio>
#include <cstring>

namespace {
    constexpr std::size_t kThreadStack = 0x10000;
    constexpr int kThreadPriority = 0x2F;  // por debajo del audio y del vídeo
    constexpr std::size_t kMaxResponse = 3 * 1024 * 1024;
    constexpr std::size_t kMaxHistory = 50;

    // El cliente de TV de YouTube da búsquedas y "a continuación" sin sesión y
    // con vídeos normales (no solo Shorts).
    constexpr char kClientName[] = "TVHTML5";
    constexpr char kClientVersion[] = "7.20251210.10.00";
    constexpr char kUserAgent[] = "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version";

    std::string RequestBody(const std::string& kind, const std::string& arg) {
        cJSON* root = cJSON_CreateObject();
        cJSON* context = cJSON_AddObjectToObject(root, "context");
        cJSON* client = cJSON_AddObjectToObject(context, "client");
        cJSON_AddStringToObject(client, "clientName", kClientName);
        cJSON_AddStringToObject(client, "clientVersion", kClientVersion);
        cJSON_AddStringToObject(client, "hl", "es");
        cJSON_AddStringToObject(client, "gl", "ES");
        if (kind == "search") {
            cJSON_AddStringToObject(root, "query", arg.c_str());
            // Filtro "tipo: vídeo": sin él, la búsqueda de TV da casi solo Shorts.
            cJSON_AddStringToObject(root, "params", "EgIQAQ==");
        } else if (kind == "shorts") {
            cJSON_AddStringToObject(root, "query", arg.c_str());
            cJSON_AddStringToObject(root, "params", "EgIQCQ==");  // filtro "tipo: Shorts"
        } else if (kind == "feed") {
            // Con sesión: "Para ti" (inicio) o "Suscripciones".
            cJSON_AddStringToObject(root, "browseId",
                                    arg == "subs" ? "FEsubscriptions" : "FEwhat_to_watch");
        } else {
            cJSON_AddStringToObject(root, "videoId", arg.c_str());
        }
        char* printed = cJSON_PrintUnformatted(root);
        std::string body = printed ? printed : "";
        cJSON_free(printed);
        cJSON_Delete(root);
        return body;
    }

    std::string OneLine(std::string text) {
        for (char& c : text) {
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        }
        return text;
    }

    bool ValidId(const std::string& id) {
        if (id.size() != 11) return false;
        for (char c : id) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '-' || c == '_';
            if (!ok) return false;
        }
        return true;
    }

    // Historial y cola: líneas <id>\t<título>\t<canal>[\t<duración>] (la
    // duración, solo en la cola).
    std::vector<VideoItem> ReadHistory(const char* path = WYLDTUBE_HISTORY_PATH) {
        std::vector<VideoItem> items;
        std::string text;
        if (!ReadWholeFile(path, text, 64 * 1024)) {
            return items;
        }
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) end = text.size();
            const std::string line = text.substr(pos, end - pos);
            pos = end + 1;
            VideoItem item;
            std::size_t a = line.find('\t');
            std::size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
            if (b == std::string::npos) continue;
            item.id = line.substr(0, a);
            item.title = line.substr(a + 1, b - a - 1);
            item.channel = line.substr(b + 1);
            if (!item.channel.empty() && item.channel.back() == '\r') item.channel.pop_back();
            const std::size_t c = item.channel.find('\t');
            if (c != std::string::npos) {
                item.duration = item.channel.substr(c + 1);
                item.channel.resize(c);
            }
            if (ValidId(item.id)) items.push_back(item);
        }
        return items;
    }
}

namespace {
    constexpr int64_t kFirstUpdateCheckMs = 120000;          // 2 min tras arrancar
    constexpr int64_t kUpdateRetryMs = 15 * 60 * 1000;       // sin red: otra vez en 15 min
    constexpr int64_t kUpdateIntervalMs = 24 * 3600 * 1000;  // y luego una vez al día

    // "v1.10.2" -> {1, 10, 2}.
    void ParseVersion(const std::string& text, int out[3]) {
        out[0] = out[1] = out[2] = 0;
        const char* p = text.c_str();
        while (*p && (*p < '0' || *p > '9')) ++p;
        std::sscanf(p, "%d.%d.%d", &out[0], &out[1], &out[2]);
    }

    bool Newer(const std::string& candidate, const std::string& current) {
        int a[3], b[3];
        ParseVersion(candidate, a);
        ParseVersion(current, b);
        for (int i = 0; i < 3; ++i) {
            if (a[i] != b[i]) return a[i] > b[i];
        }
        return false;
    }
}

bool Browser::Start() {
    m_next_update_check_ms = NowMs() + kFirstUpdateCheckMs;
    mutexInit(&m_mutex);
    condvarInit(&m_wake);
    if (!m_http.Init()) {
        return false;
    }
    Result rc = threadCreate(&m_thread, &Browser::ThreadEntry, this, nullptr, kThreadStack,
                             kThreadPriority, -2);
    if (R_FAILED(rc) || R_FAILED(threadStart(&m_thread))) {
        Log("listas: no se pudo crear el hilo: 0x%x", rc);
        return false;
    }
    m_thread_started = true;
    return true;
}

void Browser::Exit() {
    if (m_thread_started) {
        mutexLock(&m_mutex);
        m_quit = true;
        condvarWakeAll(&m_wake);
        mutexUnlock(&m_mutex);
        threadWaitForExit(&m_thread);
        threadClose(&m_thread);
        m_thread_started = false;
    }
    m_http.Exit();
}

void Browser::Request(const std::string& kind, const std::string& arg, int thumb_width) {
    mutexLock(&m_mutex);
    m_kind = kind;
    m_arg = arg;
    m_thumb_width = thumb_width == 192 || thumb_width == 256 ? thumb_width : WYLDTUBE_LIST_THUMB_WIDTH;
    m_pending = true;
    condvarWakeAll(&m_wake);
    mutexUnlock(&m_mutex);
}

bool Browser::NextAfter(const std::string& id, VideoItem& next) {
    mutexLock(&m_mutex);
    const bool found = m_related_id == id && !m_related.empty();
    if (found) {
        next = m_related.front();
    }
    mutexUnlock(&m_mutex);
    return found;
}

void Browser::AddToHistory(const std::string& id, const std::string& title,
                           const std::string& channel) {
    if (!ValidId(id) || title.empty()) {
        return;
    }
    std::vector<VideoItem> items = ReadHistory();
    std::string text = id + "\t" + OneLine(title) + "\t" + OneLine(channel) + "\n";
    std::size_t kept = 1;
    for (const VideoItem& item : items) {
        if (item.id == id || kept >= kMaxHistory) continue;
        text += item.id + "\t" + item.title + "\t" + item.channel + "\n";
        ++kept;
    }
    WriteWholeFile(WYLDTUBE_HISTORY_PATH, text.data(), text.size());
}

void Browser::ThreadEntry(void* self) {
    static_cast<Browser*>(self)->Run();
}

bool Browser::Cancelled() {
    mutexLock(&m_mutex);
    const bool cancelled = m_quit || m_pending;
    mutexUnlock(&m_mutex);
    return cancelled;
}

void Browser::Run() {
    for (;;) {
        mutexLock(&m_mutex);
        while (!m_quit && !m_pending) {
            const int64_t now = NowMs();
            if (now >= m_next_update_check_ms) {
                mutexUnlock(&m_mutex);
                CheckForUpdate();
                mutexLock(&m_mutex);
                continue;
            }
            condvarWaitTimeout(&m_wake, &m_mutex,
                               static_cast<u64>(m_next_update_check_ms - now) * 1'000'000ULL);
        }
        if (m_quit) {
            mutexUnlock(&m_mutex);
            return;
        }
        const std::string kind = m_kind;
        const std::string arg = m_arg;
        const int thumb_width = m_thumb_width;
        m_pending = false;
        mutexUnlock(&m_mutex);
        Serve(kind, arg, thumb_width);
        // Cerrar las conexiones: la Switch da poca memoria de red al Mini y
        // la necesitan el audio y el vídeo.
        m_http.Exit();
        m_http.Init();
    }
}

void Browser::WriteResults(const std::string& kind, const std::string& arg, const char* status,
                           const std::string& error, const std::vector<VideoItem>& items,
                           std::size_t thumbs, int thumb_width) {
    std::string text;
    text += "kind=" + kind + "\n";
    text += "arg=" + OneLine(arg) + "\n";
    text += std::string("status=") + status + "\n";
    text += "error=" + OneLine(error) + "\n";
    text += "count=" + std::to_string(items.size()) + "\n";
    text += "thumbs=" + std::to_string(thumbs) + "\n";
    text += "thumbw=" + std::to_string(thumb_width) + "\n";
    text += "thumbh=" + std::to_string(thumb_width * 9 / 16) + "\n";
    text += "---\n";
    for (const VideoItem& item : items) {
        text += item.id + "\t" + OneLine(item.title) + "\t" + OneLine(item.channel) + "\t" +
                OneLine(item.duration) + "\t" + OneLine(item.info) + "\n";
    }
    WriteWholeFile(WYLDTUBE_RESULTS_PATH, text.data(), text.size());
}

bool Browser::Fetch(const std::string& kind, const std::string& arg,
                    std::vector<VideoItem>& items, std::string& error) {
    if (kind == "history" || kind == "cola") {
        items = ReadHistory(kind == "cola" ? WYLDTUBE_QUEUE_PATH : WYLDTUBE_HISTORY_PATH);
        if (items.size() > WYLDTUBE_MAX_RESULTS) items.resize(WYLDTUBE_MAX_RESULTS);
        return true;
    }
    if ((kind == "related" || kind == "inicio") && !ValidId(arg)) {
        error = "vídeo no válido";
        return false;
    }
    if (kind == "related") {
        // Un Short de la última lista de Shorts: le siguen los de detrás.
        mutexLock(&m_mutex);
        for (std::size_t i = 0; i < m_shorts.size(); ++i) {
            if (m_shorts[i].id == arg) {
                items.assign(m_shorts.begin() + static_cast<long>(i) + 1, m_shorts.end());
                break;
            }
        }
        mutexUnlock(&m_mutex);
        if (!items.empty()) return true;
    }
    std::vector<std::string> headers = {"Content-Type: application/json",
                                        std::string("User-Agent: ") + kUserAgent};
    if (kind == "feed") {
        const std::string authorization = account::AuthorizationHeader(m_http, error);
        if (authorization.empty()) {
            return false;
        }
        headers.push_back(authorization);
    }
    const char* endpoint = kind == "search" || kind == "shorts" ? "search" :
                           kind == "feed" ? "browse" : "next";
    const std::string url = std::string("https://www.youtube.com/youtubei/v1/") + endpoint +
                            "?prettyPrint=false";
    const std::string body = RequestBody(kind, arg);
    // La respuesta no puede pasar de lo que cabe en la memoria libre: al
    // crecer, el texto llega a ocupar 3 veces su tamaño un momento, y sin
    // memoria el Mini se cae. Se deja 1 MB para el audio y el vídeo.
    const std::size_t in_use = HeapInUse();
    const std::size_t available = g_heap_size > in_use ? g_heap_size - in_use : 0;
    std::size_t max_response = available > 1024 * 1024 ? (available - 1024 * 1024) / 3 : 0;
    if (max_response > kMaxResponse) max_response = kMaxResponse;
    Http::Response response;
    if (max_response < 128 * 1024) {
        error = "Poca memoria libre para esta lista; cierra el vídeo y reinténtalo";
        return false;
    }
    if (!m_http.Request(url, headers, &body, nullptr, max_response, response) ||
        response.status != 200) {
        error = response.error.empty() ? "YouTube respondió " + std::to_string(response.status) :
                                         response.error;
        return false;
    }
    const std::size_t before_parse = HeapInUse();
    g_parse_probe = &HeapInUse;
    g_parse_peak = 0;
    ParseVideoList(response.body, WYLDTUBE_MAX_RESULTS, items, kind == "shorts");
    Log("listas: respuesta %u KB; memoria %u KB antes de analizar, %u KB con el JSON, %u KB tomada",
        static_cast<unsigned>(response.body.size() / 1024),
        static_cast<unsigned>(before_parse / 1024), static_cast<unsigned>(g_parse_peak / 1024),
        static_cast<unsigned>(HeapArena() / 1024));
    if (kind == "related" || kind == "inicio") {
        // El propio vídeo puede aparecer en su lista.
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i].id == arg) {
                items.erase(items.begin() + static_cast<long>(i));
                break;
            }
        }
    }
    return true;
}

void Browser::Serve(const std::string& kind, const std::string& arg, int thumb_width) {
    // Cerrar sesión no es una lista (el inicio va en su propio hilo).
    if (kind == "logout") {
        account::Logout(m_http);
        return;
    }
    const int64_t started = NowMs();
    std::vector<VideoItem> items;
    WriteResults(kind, arg, "loading", "", items, 0, thumb_width);
    std::string error;
    if (!Fetch(kind, arg, items, error)) {
        Log("listas: %s «%s»: %s", kind.c_str(), arg.c_str(), error.c_str());
        WriteResults(kind, arg, "error", error, items, 0, thumb_width);
        return;
    }
    Log("listas: %s «%s»: %u vídeos en %lld ms", kind.c_str(), arg.c_str(),
        static_cast<unsigned>(items.size()), static_cast<long long>(NowMs() - started));
    WriteResults(kind, arg, "ok", "", items, 0, thumb_width);
    if (kind == "related") {
        mutexLock(&m_mutex);
        m_related_id = arg;
        m_related = items;
        mutexUnlock(&m_mutex);
    } else if (kind == "shorts" && !items.empty()) {
        mutexLock(&m_mutex);
        m_shorts = items;
        mutexUnlock(&m_mutex);
    }

    // Miniaturas, de una en una: la lista ya se puede ver mientras llegan.
    const int kW = thumb_width;
    const int kH = thumb_width * 9 / 16;
    const std::size_t kSlot = static_cast<std::size_t>(kW) * kH * 2;
    // A trozos: un solo bloque de 1,2 MB (30 miniaturas de 192) no siempre
    // cabe con el vídeo de 360p en marcha, y sin él el Mini se caía (bad_alloc).
    WriteZeroFile(WYLDTUBE_RESULTS_THUMBS_PATH, kSlot * items.size());
    std::vector<uint16_t> pixels;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (Cancelled()) {
            break;
        }
        Http::Response response;
        const std::string url = "https://i.ytimg.com/vi/" + items[i].id + "/mqdefault.jpg";
        if (m_http.Request(url, {"User-Agent: Mozilla/5.0"}, nullptr, nullptr, 256 * 1024,
                           response) && response.status == 200 &&
            DecodeThumbnail4444(response.body, kW, kH, pixels)) {
            FILE* file = std::fopen(WYLDTUBE_RESULTS_THUMBS_PATH, "r+b");
            if (file) {
                std::fseek(file, static_cast<long>(i * kSlot), SEEK_SET);
                std::fwrite(pixels.data(), 1, kSlot, file);
                std::fclose(file);
            }
        }
        // Avisar cada pocas miniaturas (y al final).
        if ((i + 1) % 3 == 0 || i + 1 == items.size()) {
            WriteResults(kind, arg, "ok", "", items, i + 1, thumb_width);
        }
    }
}

// Una vez al día (y a los 2 minutos de arrancar) mira la última versión
// publicada de OverTube en GitHub. Si es más nueva, la deja en
// actualizacion.txt para que el overlay lo diga. Con sin_avisos.txt no mira.
void Browser::CheckForUpdate() {
    const int64_t now = NowMs();
    std::string unused;
    if (ReadWholeFile(WYLDTUBE_NO_UPDATE_CHECK_PATH, unused, 64)) {
        m_next_update_check_ms = now + 3600 * 1000;  // por si se vuelve a activar
        return;
    }
    Http::Response response;
    const bool ok = m_http.Request("https://api.github.com/repos/wyldts/overtube/releases/latest",
                                   {"User-Agent: OverTube/" WYLDTUBE_MINI_VERSION,
                                    "Accept: application/vnd.github+json"},
                                   nullptr, nullptr, 256 * 1024, response);
    m_http.Exit();
    m_http.Init();
    if (ok && response.status == 404) {
        // Aún no hay ninguna versión estable (solo de prueba): nada que avisar.
        m_next_update_check_ms = now + kUpdateIntervalMs;
        WriteWholeFile(WYLDTUBE_UPDATE_PATH, "", 0);
        Log("versiones: no hay ninguna publicada");
        return;
    }
    if (!ok || response.status != 200) {
        Log("versiones: no se pudo mirar (%s)", response.error.empty() ?
            std::to_string(response.status).c_str() : response.error.c_str());
        m_next_update_check_ms = now + kUpdateRetryMs;
        return;
    }
    m_next_update_check_ms = now + kUpdateIntervalMs;
    const std::string key = "\"tag_name\":\"";
    const std::size_t start = response.body.find(key);
    const std::size_t end = start == std::string::npos ? start :
                            response.body.find('"', start + key.size());
    if (end == std::string::npos) {
        Log("versiones: respuesta sin versión");
        return;
    }
    const std::string tag = response.body.substr(start + key.size(), end - start - key.size());
    if (Newer(tag, WYLDTUBE_MINI_VERSION)) {
        int v[3];
        ParseVersion(tag, v);
        char text[48];
        const int size = std::snprintf(text, sizeof(text), "version=%d.%d.%d\n", v[0], v[1], v[2]);
        WriteWholeFile(WYLDTUBE_UPDATE_PATH, text, static_cast<std::size_t>(size));
        Log("versiones: hay una nueva (%s)", tag.c_str());
    } else {
        WriteWholeFile(WYLDTUBE_UPDATE_PATH, "", 0);
        Log("versiones: al día (%s)", tag.c_str());
    }
}
