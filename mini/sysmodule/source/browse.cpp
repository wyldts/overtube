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
    constexpr std::size_t kMaxHistory = 200;
    // Cada "más" añade una página; una lista no pasa de kMaxItems (el overlay
    // tiene poca memoria). De una respuesta se leen hasta kParseMax vídeos:
    // los que no caben en la página quedan para el siguiente "más".
    constexpr std::size_t kPage = WYLDTUBE_MAX_RESULTS;
    constexpr std::size_t kMaxItems = 200;
    constexpr std::size_t kParseMax = 120;
    constexpr std::size_t kMaxLists = 4;

    // El cliente de TV de YouTube da búsquedas y "a continuación" sin sesión y
    // con vídeos normales (no solo Shorts).
    constexpr char kClientName[] = "TVHTML5";
    constexpr char kClientVersion[] = "7.20251210.10.00";
    constexpr char kUserAgent[] = "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version";

    std::string RequestBody(const std::string& kind, const std::string& arg,
                            const std::string& continuation) {
        cJSON* root = cJSON_CreateObject();
        cJSON* context = cJSON_AddObjectToObject(root, "context");
        cJSON* client = cJSON_AddObjectToObject(context, "client");
        cJSON_AddStringToObject(client, "clientName", kClientName);
        cJSON_AddStringToObject(client, "clientVersion", kClientVersion);
        cJSON_AddStringToObject(client, "hl", "es");
        cJSON_AddStringToObject(client, "gl", "ES");
        if (!continuation.empty()) {
            // Página siguiente: basta el token (lleva dentro la búsqueda o la lista).
            cJSON_AddStringToObject(root, "continuation", continuation.c_str());
        } else if (kind == "search") {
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

    // Token de la página siguiente: el último "nextContinuationData" de la
    // respuesta (el de la lista entera; los de antes son de filas sueltas). Los
    // "reloadContinuationData" no sirven: vuelven a dar lo mismo.
    std::string NextContinuation(const std::string& json) {
        static const char kNext[] = "\"nextContinuationData\":{\"continuation\":\"";
        static const char kCommand[] = "\"continuationCommand\":{\"token\":\"";
        std::size_t at = json.rfind(kNext);
        std::size_t key = sizeof(kNext) - 1;
        if (at == std::string::npos) {
            at = json.rfind(kCommand);
            key = sizeof(kCommand) - 1;
        }
        if (at == std::string::npos) return std::string();
        const std::size_t start = at + key;
        const std::size_t end = json.find('"', start);
        if (end == std::string::npos || end - start > 4096) return std::string();
        return json.substr(start, end - start);
    }

    // Alarga results.rgba con ceros (miniaturas por bajar) sin tocar lo que hay.
    bool ExtendZeroFile(const char* path, std::size_t size) {
        FILE* file = std::fopen(path, "r+b");
        if (!file) return WriteZeroFile(path, size);
        std::fseek(file, 0, SEEK_END);
        const long current = std::ftell(file);
        static const char kZeros[4096] = {};
        bool ok = current >= 0;
        for (std::size_t done = ok ? static_cast<std::size_t>(current) : size; ok && done < size;) {
            const std::size_t chunk = size - done < sizeof(kZeros) ? size - done : sizeof(kZeros);
            ok = std::fwrite(kZeros, 1, chunk, file) == chunk;
            done += chunk;
        }
        std::fclose(file);
        return ok;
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

void Browser::Request(const std::string& kind, const std::string& arg, int thumb_width,
                      Mode mode, int focus) {
    mutexLock(&m_mutex);
    if (mode == Mode::More && m_pending && m_mode != Mode::More) {
        mutexUnlock(&m_mutex);  // ya viene otra lista: el "más" sería de la de antes
        return;
    }
    m_kind = kind;
    m_arg = arg;
    m_thumb_width = thumb_width == 192 || thumb_width == 256 ? thumb_width : WYLDTUBE_LIST_THUMB_WIDTH;
    m_mode = mode;
    m_focus = focus < 0 ? 0 : focus;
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
        const Mode mode = m_mode;
        const int focus = m_focus;
        m_pending = false;
        mutexUnlock(&m_mutex);
        Serve(kind, arg, thumb_width, mode, focus);
        // Cerrar las conexiones: la Switch da poca memoria de red al Mini y
        // la necesitan el audio y el vídeo.
        m_http.Exit();
        m_http.Init();
    }
}

void Browser::WriteResults(const std::string& kind, const std::string& arg, const char* status,
                           const std::string& error, const std::vector<VideoItem>& items,
                           std::size_t thumbs, int thumb_width, const char* more) {
    std::string text;
    text.reserve(256 + items.size() * 200);
    text += "kind=" + kind + "\n";
    text += "arg=" + OneLine(arg) + "\n";
    text += std::string("status=") + status + "\n";
    text += "error=" + OneLine(error) + "\n";
    text += "count=" + std::to_string(items.size()) + "\n";
    // Miniaturas ya bajadas (no tienen por qué ser las primeras: se empieza
    // por las que se ven; una por bajar está a ceros en results.rgba).
    text += "thumbs=" + std::to_string(thumbs) + "\n";
    text += "thumbw=" + std::to_string(thumb_width) + "\n";
    text += "thumbh=" + std::to_string(thumb_width * 9 / 16) + "\n";
    // ¿Hay más vídeos? 1 sí, 0 no, loading (pidiéndolos) o error.
    text += std::string("more=") + more + "\n";
    text += "---\n";
    for (const VideoItem& item : items) {
        text += item.id + "\t" + OneLine(item.title) + "\t" + OneLine(item.channel) + "\t" +
                OneLine(item.duration) + "\t" + OneLine(item.info) + "\n";
    }
    WriteWholeFile(WYLDTUBE_RESULTS_PATH, text.data(), text.size());
}

bool Browser::Fetch(const std::string& kind, const std::string& arg,
                    const std::string& continuation, std::vector<VideoItem>& items,
                    std::string& next, std::string& error) {
    items.clear();
    next.clear();
    if (kind == "history" || kind == "cola") {
        // Entera (el "más" saca de lo que sobra).
        items = ReadHistory(kind == "cola" ? WYLDTUBE_QUEUE_PATH : WYLDTUBE_HISTORY_PATH);
        return true;
    }
    if ((kind == "related" || kind == "inicio") && !ValidId(arg)) {
        error = "vídeo no válido";
        return false;
    }
    if (kind == "related" && continuation.empty()) {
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
    const std::string body = RequestBody(kind, arg, continuation);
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
    ParseVideoList(response.body, kParseMax, items, kind == "shorts");
    next = NextContinuation(response.body);
    Log("listas: respuesta %u KB%s; memoria %u KB antes de analizar, %u KB con el JSON, %u KB tomada",
        static_cast<unsigned>(response.body.size() / 1024), continuation.empty() ? "" : " (más)",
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

Browser::List* Browser::Find(const std::string& kind, const std::string& arg) {
    for (List& list : m_lists) {
        if (list.kind == kind && list.arg == arg) return &list;
    }
    return nullptr;
}

// Sitio para una lista nueva: la misma si ya estaba, o la que lleva más
// tiempo sin usarse.
Browser::List& Browser::Store(const std::string& kind, const std::string& arg) {
    List* slot = Find(kind, arg);
    if (!slot && m_lists.size() < kMaxLists) {
        m_lists.emplace_back();
        slot = &m_lists.back();
    }
    if (!slot) {
        slot = &m_lists.front();
        for (List& list : m_lists) {
            if (list.used_ms < slot->used_ms) slot = &list;
        }
    }
    *slot = List();
    slot->kind = kind;
    slot->arg = arg;
    slot->used_ms = NowMs();
    return *slot;
}

const char* Browser::MoreState(const List& list) {
    if (list.items.size() >= kMaxItems) return "0";
    return !list.spare.empty() || !list.continuation.empty() ? "1" : "0";
}

void Browser::Serve(const std::string& kind, const std::string& arg, int thumb_width, Mode mode,
                    int focus) {
    // Cerrar sesión no es una lista (el inicio va en su propio hilo).
    if (kind == "logout") {
        account::Logout(m_http);
        return;
    }
    if (mode == Mode::More) {
        ServeMore(thumb_width);
        return;
    }
    if (mode == Mode::Keep) {
        if (List* kept = Find(kind, arg)) {
            kept->used_ms = NowMs();
            Log("listas: %s «%s»: la de antes (%u vídeos)", kind.c_str(), arg.c_str(),
                static_cast<unsigned>(kept->items.size()));
            Show(*kept, thumb_width, focus);
            return;
        }
    }
    const int64_t started = NowMs();
    WriteResults(kind, arg, "loading", "", {}, 0, thumb_width);
    m_shown_kind = kind;
    m_shown_arg = arg;
    std::vector<VideoItem> items;
    std::string next;
    std::string error;
    if (!Fetch(kind, arg, std::string(), items, next, error)) {
        Log("listas: %s «%s»: %s", kind.c_str(), arg.c_str(), error.c_str());
        WriteResults(kind, arg, "error", error, {}, 0, thumb_width);
        return;
    }
    Log("listas: %s «%s»: %u vídeos en %lld ms%s", kind.c_str(), arg.c_str(),
        static_cast<unsigned>(items.size()), static_cast<long long>(NowMs() - started),
        next.empty() ? "" : " (hay más)");
    List& list = Store(kind, arg);
    if (items.size() > kPage) {
        list.spare.assign(items.begin() + static_cast<long>(kPage), items.end());
        items.resize(kPage);
    }
    list.items = std::move(items);
    list.continuation = next;
    if (kind == "related") {
        mutexLock(&m_mutex);
        m_related_id = arg;
        m_related = list.items;
        mutexUnlock(&m_mutex);
    }
    m_file_kind.clear();  // otra lista (aunque se llame igual): miniaturas de cero
    Show(list, thumb_width, 0);
}

// Más vídeos de la lista que se ve: lo que sobró de la última página y, si no
// llega, las páginas siguientes de YouTube.
void Browser::ServeMore(int thumb_width) {
    List* list = Find(m_shown_kind, m_shown_arg);
    if (!list) {
        return;
    }
    list->used_ms = NowMs();
    const std::size_t had = list->items.size();
    std::size_t has = 0;
    for (bool done : m_file_has) has += done ? 1 : 0;
    if (had >= kMaxItems || (list->spare.empty() && list->continuation.empty())) {
        WriteResults(list->kind, list->arg, "ok", "", list->items, has, thumb_width, MoreState(*list));
        return;
    }
    WriteResults(list->kind, list->arg, "ok", "", list->items, has, thumb_width, "loading");
    std::vector<VideoItem> added;
    const auto known = [&](const std::string& id) {
        for (const VideoItem& item : list->items) {
            if (item.id == id) return true;
        }
        for (const VideoItem& item : added) {
            if (item.id == id) return true;
        }
        return false;
    };
    const auto take = [&](std::vector<VideoItem>& from) {
        std::size_t used = 0;
        while (used < from.size() && added.size() < kPage && had + added.size() < kMaxItems) {
            if (!known(from[used].id)) added.push_back(from[used]);
            ++used;
        }
        from.erase(from.begin(), from.begin() + static_cast<long>(used));
    };
    take(list->spare);
    std::string error;
    // Unas pocas páginas como mucho: alguna viene casi entera repetida.
    for (int pages = 0; added.size() < kPage && list->spare.empty() &&
                        !list->continuation.empty() && pages < 3; ++pages) {
        std::vector<VideoItem> page;
        std::string next;
        if (!Fetch(list->kind, list->arg, list->continuation, page, next, error)) {
            break;
        }
        list->continuation = next;
        take(page);
        // Lo que no cupo, para la próxima vez.
        for (VideoItem& item : page) {
            if (!known(item.id) && list->spare.size() < kParseMax) list->spare.push_back(item);
        }
        if (page.empty() && next.empty()) break;
    }
    if (added.empty() && !error.empty()) {
        Log("listas: más de %s «%s»: %s", list->kind.c_str(), list->arg.c_str(), error.c_str());
        WriteResults(list->kind, list->arg, "ok", error, list->items, has, thumb_width, "error");
        return;
    }
    list->items.insert(list->items.end(), added.begin(), added.end());
    Log("listas: más de %s «%s»: +%u (ya son %u)%s", list->kind.c_str(), list->arg.c_str(),
        static_cast<unsigned>(added.size()), static_cast<unsigned>(list->items.size()),
        MoreState(*list)[0] == '1' ? "" : "; no hay más");
    Show(*list, thumb_width, static_cast<int>(had));
}

void Browser::Show(List& list, int thumb_width, int focus) {
    m_shown_kind = list.kind;
    m_shown_arg = list.arg;
    if (list.kind == "shorts") {
        mutexLock(&m_mutex);
        m_shorts = list.items;  // al abrir uno, le siguen los de detrás
        mutexUnlock(&m_mutex);
    }
    const int kW = thumb_width;
    const int kH = thumb_width * 9 / 16;
    const std::size_t kSlot = static_cast<std::size_t>(kW) * kH * 2;
    const std::size_t count = list.items.size();
    // results.rgba: una miniatura detrás de otra. Si ya es de esta lista (y
    // del mismo tamaño), se queda lo bajado y solo se alarga.
    const bool same = m_file_kind == list.kind && m_file_arg == list.arg &&
                      m_file_width == thumb_width && m_file_has.size() <= count;
    if (same) {
        if (m_file_has.size() < count) {
            ExtendZeroFile(WYLDTUBE_RESULTS_THUMBS_PATH, kSlot * count);
            m_file_has.resize(count, false);
        }
    } else {
        // A trozos: un solo bloque de 1,2 MB (30 miniaturas de 192) no siempre
        // cabe con el vídeo de 360p en marcha, y sin él el Mini se caía (bad_alloc).
        WriteZeroFile(WYLDTUBE_RESULTS_THUMBS_PATH, kSlot * count);
        m_file_kind = list.kind;
        m_file_arg = list.arg;
        m_file_width = thumb_width;
        m_file_has.assign(count, false);
    }
    std::size_t has = 0;
    for (bool done : m_file_has) has += done ? 1 : 0;
    WriteResults(list.kind, list.arg, "ok", "", list.items, has, thumb_width, MoreState(list));

    // Miniaturas, de una en una: la lista ya se puede ver mientras llegan.
    // Primero las de alrededor de focus (lo que se ve), luego el resto.
    const std::size_t start = focus > 4 && static_cast<std::size_t>(focus) - 4 < count ?
                              static_cast<std::size_t>(focus) - 4 : 0;
    std::vector<uint16_t> pixels;
    std::size_t since_report = 0;
    for (std::size_t step = 0; step < count; ++step) {
        const std::size_t i = (start + step) % count;
        if (m_file_has[i]) continue;
        if (Cancelled()) {
            break;
        }
        Http::Response response;
        const std::string url = "https://i.ytimg.com/vi/" + list.items[i].id + "/mqdefault.jpg";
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
        // Aunque falle, cuenta como hecha: si no, se pediría una y otra vez.
        m_file_has[i] = true;
        ++has;
        // Avisar cada pocas miniaturas (y al final).
        if (++since_report >= 4 || has == count) {
            since_report = 0;
            WriteResults(list.kind, list.arg, "ok", "", list.items, has, thumb_width, MoreState(list));
        }
    }
    if (since_report > 0) {
        WriteResults(list.kind, list.arg, "ok", "", list.items, has, thumb_width, MoreState(list));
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
