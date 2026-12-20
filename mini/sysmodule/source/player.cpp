#include "player.hpp"

#include "account.hpp"
#include "game_volume.hpp"
#include "hls.hpp"
#include "system_volume.hpp"
#include "app_control.hpp"

#include "thumbnail.hpp"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <opus/opus.h>
#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
    constexpr int64_t kPollIntervalMs = 200;
    constexpr int64_t kCloseAppTimeoutMs = 45000;  // si el Mini no suena antes, no se cierra YouTube
    constexpr int64_t kStateIntervalMs = 1000;
    constexpr int kMaxOpusFrames = 5760;   // 120 ms a 48 kHz
    constexpr int kMaxRecoveries = 4;
    constexpr std::size_t kMaxIndexBytes = 2 * 1024 * 1024;

    const char* StateName(int state) {
        static const char* const kNames[] = {"idle", "loading", "playing", "paused", "ended",
                                             "error"};
        return kNames[state];
    }

    // Valor de "clave=valor" en un texto de líneas.
    std::string FindValue(const std::string& text, const char* key) {
        const std::string prefix = std::string(key) + "=";
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) {
                end = text.size();
            }
            if (text.compare(pos, prefix.size(), prefix) == 0) {
                std::string value = text.substr(pos + prefix.size(), end - pos - prefix.size());
                while (!value.empty() && (value.back() == '\r' || value.back() == ' ')) {
                    value.pop_back();
                }
                return value;
            }
            pos = end + 1;
        }
        return std::string();
    }

    // Sin saltos de línea, para que no rompan state.txt.
    std::string OneLine(const std::string& text) {
        std::string out = text;
        for (char& c : out) {
            if (c == '\n' || c == '\r') {
                c = ' ';
            }
        }
        return out;
    }

    bool ValidVideoId(const std::string& id) {
        if (id.size() != 11) {
            return false;
        }
        for (char c : id) {
            const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_';
            if (!ok) {
                return false;
            }
        }
        return true;
    }

    // ---- Seguir donde lo dejaste (posiciones.txt) ----
    struct SavedPosition {
        std::string id;
        long long ms = 0;
        long long duration = 0;
    };
    constexpr std::size_t kMaxPositions = 200;
    constexpr int64_t kMinResumeMs = 30000;  // antes de esto se empieza desde el principio
    constexpr int64_t kEndMarginMs = 30000;  // en los últimos 30 s ya cuenta como visto
    constexpr int64_t kPositionSaveMs = 15000;
    constexpr std::size_t kHeapFor360 = 16 * 1024 * 1024;  // 360p con listas: unos 16,5 MB

    std::vector<std::string> ReadLinesOf(const char* path, std::size_t max_bytes) {
        std::vector<std::string> lines;
        std::string text;
        if (!ReadWholeFile(path, text, max_bytes)) return lines;
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) lines.push_back(line);
            pos = end + 1;
        }
        return lines;
    }

    void WriteLinesTo(const char* path, const std::vector<std::string>& lines) {
        std::string text;
        for (const std::string& line : lines) text += line + "\n";
        WriteWholeFile(path, text.data(), text.size());
    }

    std::vector<SavedPosition> ReadPositions() {
        std::vector<SavedPosition> list;
        for (const std::string& line : ReadLinesOf(WYLDTUBE_POSITIONS_PATH, 64 * 1024)) {
            SavedPosition item;
            char id[16] = "";
            if (std::sscanf(line.c_str(), "%15s %lld %lld", id, &item.ms, &item.duration) < 2) continue;
            item.id = id;
            if (ValidVideoId(item.id)) list.push_back(item);
        }
        return list;
    }

    void RememberPosition(const std::string& id, int64_t ms, int64_t duration) {
        if (!ValidVideoId(id)) return;
        std::vector<SavedPosition> list = ReadPositions();
        bool changed = false;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (list[i].id == id) {
                list.erase(list.begin() + static_cast<long>(i));
                changed = true;
                break;
            }
        }
        if (ms >= kMinResumeMs && (duration <= 0 || ms < duration - kEndMarginMs)) {
            SavedPosition item;
            item.id = id;
            item.ms = ms;
            item.duration = duration;
            list.insert(list.begin(), item);
            if (list.size() > kMaxPositions) list.resize(kMaxPositions);
            changed = true;
        }
        if (!changed) return;
        std::vector<std::string> lines;
        char line[64];
        for (const SavedPosition& item : list) {
            std::snprintf(line, sizeof(line), "%s\t%lld\t%lld", item.id.c_str(), item.ms, item.duration);
            lines.push_back(line);
        }
        WriteLinesTo(WYLDTUBE_POSITIONS_PATH, lines);
    }

    // Dónde seguir un vídeo (un par de segundos antes de donde se dejó), o 0.
    int64_t ResumePositionMs(const std::string& id) {
        for (const SavedPosition& item : ReadPositions()) {
            if (item.id == id) return item.ms > 2000 ? item.ms - 2000 : 0;
        }
        return 0;
    }

    // ---- Cola (cola.txt: <id>\t<título>\t<canal>) ----
    std::string LineId(const std::string& line) {
        return line.substr(0, line.find('\t'));
    }

    std::vector<std::string> ReadQueue() {
        std::vector<std::string> lines;
        for (const std::string& line : ReadLinesOf(WYLDTUBE_QUEUE_PATH, 32 * 1024)) {
            if (ValidVideoId(LineId(line))) lines.push_back(line);
        }
        return lines;
    }

    // Quita un vídeo de la cola. Devuelve cuántos quedan.
    int QueueRemove(const std::string& id) {
        std::vector<std::string> lines = ReadQueue();
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (LineId(lines[i]) == id) {
                lines.erase(lines.begin() + static_cast<long>(i));
                WriteLinesTo(WYLDTUBE_QUEUE_PATH, lines);
                break;
            }
        }
        return static_cast<int>(lines.size());
    }

    // El primero de la cola (y lo quita), o "".
    std::string QueuePop(int& remaining) {
        std::vector<std::string> lines = ReadQueue();
        remaining = static_cast<int>(lines.size());
        if (lines.empty()) return std::string();
        const std::string id = LineId(lines.front());
        lines.erase(lines.begin());
        WriteLinesTo(WYLDTUBE_QUEUE_PATH, lines);
        remaining = static_cast<int>(lines.size());
        return id;
    }
}

bool Player::Init() {
    // Cuánta memoria del sistema queda (de ahí sale la del Mini): para saber
    // si cabría un montón mayor (vídeo de 360p con las listas a la vez).
    {
        u64 total = 0, used = 0;
        if (R_SUCCEEDED(svcGetSystemInfo(&total, SystemInfoType_TotalPhysicalMemorySize, INVALID_HANDLE,
                                         PhysicalMemorySystemInfo_System)) &&
            R_SUCCEEDED(svcGetSystemInfo(&used, SystemInfoType_UsedPhysicalMemorySize, INVALID_HANDLE,
                                         PhysicalMemorySystemInfo_System))) {
            Log("memoria: el Mini tiene %u KB; al sistema le quedan %u KB de %u KB",
                static_cast<unsigned>(g_heap_size / 1024),
                static_cast<unsigned>((total - used) / 1024), static_cast<unsigned>(total / 1024));
        }
        Handle limit = INVALID_HANDLE;
        u64 limit_max = 0, limit_now = 0;
        if (R_SUCCEEDED(svcGetInfo(reinterpret_cast<u64*>(&limit), InfoType_ResourceLimit, INVALID_HANDLE, 0)) &&
            limit != INVALID_HANDLE) {
            svcGetResourceLimitLimitValue(reinterpret_cast<s64*>(&limit_max), limit, LimitableResource_Memory);
            svcGetResourceLimitCurrentValue(reinterpret_cast<s64*>(&limit_now), limit, LimitableResource_Memory);
            svcCloseHandle(limit);
        }
        Log("memoria al arrancar: %u KB libres; pedidos %u KB; límite %u KB, en uso %u KB",
            static_cast<unsigned>(g_heap_free_at_start / 1024), static_cast<unsigned>(g_heap_first_try / 1024),
            static_cast<unsigned>(limit_max / 1024), static_cast<unsigned>(limit_now / 1024));
    }
    // La calidad elegida en OverTube (overlay.txt): 360p salvo que se pida
    // 240p, y solo si el montón da para ello.
    {
        std::string config;
        ReadWholeFile(WYLDTUBE_OVERLAY_CONFIG_PATH, config, 1024);
        g_hls_allow_360 = FindValue(config, "calidad") != "240" && g_heap_size >= kHeapFor360;
    }
    m_http.SetReuse(false);  // peticiones sueltas: no guardar conexiones
    if (!m_http.Init()) {
        Log("no se pudo iniciar HTTP");
        return false;
    }
    if (!m_downloader.Start()) {
        Log("no se pudo iniciar la descarga");
        return false;
    }
    if (!m_audio.Init()) {
        Log("no se pudo iniciar el audio");
        return false;
    }
    int error = 0;
    m_opus = opus_decoder_create(AudioOut::kSampleRate, AudioOut::kChannels, &error);
    if (!m_opus) {
        Log("opus_decoder_create falló: %d", error);
        return false;
    }
    m_pcm.resize(static_cast<std::size_t>(kMaxOpusFrames) * AudioOut::kChannels);
    // AAC solo hace falta en modo HLS: sin él, el Mini sigue con Opus.
    m_aac_ready = m_aac.Init();
    if (!m_aac_ready) {
        Log("sin decodificador AAC: el modo HLS no estará disponible");
    }

    // El vídeo de la ventana flotante es opcional: sin él, el Mini sigue.
    if (m_video.Start()) {
        m_ipc.Start(&m_video);
    } else {
        Log("vídeo desactivado");
    }

    // Las listas de la pantalla de YouTube del overlay son opcionales.
    m_browser_ready = m_browser.Start();
    if (!m_browser_ready) {
        Log("listas desactivadas");
    }

    LoadPersistedState();
    m_audio.SetVolume(m_volume);
    m_queue_count = static_cast<int>(ReadQueue().size());

    // Una orden que ya estaba antes de arrancar no se ejecuta.
    std::string text;
    if (ReadWholeFile(WYLDTUBE_CMD_PATH, text, 512)) {
        m_last_sequence = std::strtoull(text.c_str(), nullptr, 10);
    }
    WriteState(true);
    return true;
}

void Player::Exit() {
    account::Shutdown();
    game_volume::Shutdown();
    if (m_browser_ready) {
        m_browser.Exit();
        m_browser_ready = false;
    }
    m_video.Exit();
    m_downloader.Exit();
    m_audio.Exit();
    m_aac.Exit();
    if (m_opus) {
        opus_decoder_destroy(m_opus);
        m_opus = nullptr;
    }
    m_http.Exit();
}

void Player::LoadPersistedState() {
    std::string text;
    if (!ReadWholeFile(WYLDTUBE_STATE_PATH, text, 8192)) {
        return;
    }
    m_autoplay = FindValue(text, "autoplay") != "0";
    const std::string speed = FindValue(text, "speed");
    if (!speed.empty()) {
        m_speed = std::atoi(speed.c_str());
        if (m_speed < 75 || m_speed > 200) m_speed = 100;
    }
    const std::string volume = FindValue(text, "volume");
    if (!volume.empty()) {
        m_volume = std::atoi(volume.c_str());
        if (m_volume < 0 || m_volume > 100) {
            m_volume = 100;
        }
    }
    const std::string game = FindValue(text, "gameVolume");
    if (!game.empty()) {
        game_volume::Set(std::atoi(game.c_str()));
    }
    // Si se apagó la consola en mitad de un vídeo, ese pasa a ser "el último".
    const std::string video = FindValue(text, "videoId");
    if (ValidVideoId(video)) {
        m_last_video_id = video;
        m_last_position_ms = std::atoll(FindValue(text, "positionMs").c_str());
    } else {
        const std::string last = FindValue(text, "lastVideoId");
        if (ValidVideoId(last)) {
            m_last_video_id = last;
            m_last_position_ms = std::atoll(FindValue(text, "lastPositionMs").c_str());
        }
    }
}

void Player::Run() {
    for (;;) {
        const int64_t now = NowMs();
        if (now >= m_next_poll_ms) {
            m_next_poll_ms = now + kPollIntervalMs;
            PollCommand();
        }
        if (m_retry_at_ms && now >= m_retry_at_ms) {
            m_retry_at_ms = 0;
            if (m_state == State::Playing) {
                SeekTo(CurrentMs());
            }
        }
        if (m_state == State::Playing) {
            Feed();
            if (now >= m_next_position_save_ms) {
                m_next_position_save_ms = now + kPositionSaveMs;
                RememberCurrent();
            }
        }
        if (!m_autoplay_next.empty()) {
            const std::string next = m_autoplay_next;
            m_autoplay_next.clear();
            Load(next, ResumePositionMs(next), true);
        }
        if (g_low_memory && !m_low_memory_logged) {
            m_low_memory_logged = true;
            Log("memoria: casi agotada; se usó la reserva de emergencia y los "
                "próximos vídeos irán a 240p");
        }
        UpdateVideoClock();
        CheckCloseApp();
        game_volume::Tick();
        system_volume::Tick();
        WriteState(false);
        svcSleepThread(m_state == State::Playing ? 20'000'000ULL : 100'000'000ULL);
    }
}

// YouTube pidió pasar el vídeo "y cerrar": se cierra en cuanto el Mini suena
// de verdad. Si no llega a sonar, YouTube sigue abierto para no perder nada.
void Player::CheckCloseApp() {
    if (!m_close_app_pending) {
        return;
    }
    if (m_state == State::Playing && m_stream_worked) {
        m_close_app_pending = false;
        CloseYouTubeIfRunning();
        return;
    }
    if (m_state == State::Error || m_state == State::Idle || m_state == State::Ended ||
        NowMs() > m_close_app_deadline_ms) {
        m_close_app_pending = false;
        Log("YouTube no se cierra: el Mini no llegó a sonar");
    }
}

void Player::PollCommand() {
    std::string text;
    if (!ReadWholeFile(WYLDTUBE_CMD_PATH, text, 512) || text.empty()) {
        return;
    }
    char* rest = nullptr;
    const unsigned long long sequence = std::strtoull(text.c_str(), &rest, 10);
    if (rest == text.c_str() || sequence == m_last_sequence) {
        return;
    }
    m_last_sequence = sequence;

    char command[16] = "";
    char arg1[32] = "";
    char arg2[32] = "";
    char arg3[16] = "";
    if (std::sscanf(rest, "%15s %31s %31s %15s", command, arg1, arg2, arg3) < 1) {
        return;
    }
    Log("orden %llu: %s %s %s %s", sequence, command, arg1, arg2, arg3);
    // Cualquier otra orden (por ejemplo, "stop" al volver a YouTube) anula
    // un cierre pendiente.
    m_close_app_pending = std::strcmp(command, "play") == 0 && std::strcmp(arg3, "cerrar") == 0;
    m_close_app_deadline_ms = NowMs() + kCloseAppTimeoutMs;
    Execute(command, arg1, arg2, arg3);
    WriteState(true);
}

void Player::Execute(const std::string& command, const std::string& arg1,
                     const std::string& arg2, const std::string& arg3) {
    if (command == "play") {
        if (!ValidVideoId(arg1)) {
            Log("id de vídeo no válido: %s", arg1.c_str());
            return;
        }
        // Sin segundo (el overlay): donde se dejó; con él (YouTube), ese.
        Load(arg1, arg2.empty() ? ResumePositionMs(arg1) : std::atoll(arg2.c_str()) * 1000, true);
    } else if (command == "pause") {
        Pause();
    } else if (command == "resume") {
        Resume();
    } else if (command == "toggle") {
        if (m_state == State::Playing) {
            Pause();
        } else if (m_state == State::Paused) {
            Resume();
        } else if (m_state != State::Loading && !m_last_video_id.empty()) {
            Load(m_last_video_id, m_state == State::Ended ? 0 : m_last_position_ms, true);
        }
    } else if (command == "stop") {
        Stop();
    } else if (command == "seek") {
        const int64_t delta = std::atoll(arg1.c_str()) * 1000;
        const int64_t target = CurrentMs() + delta;
        if (m_stream.live && delta > 0 && m_state == State::Playing &&
            CurrentMs() >= LiveEdgeMs() - 3000) {
            return;  // ya va por lo último emitido: no hay más adelante
        }
        if (m_state == State::Playing) {
            SeekTo(target);
        } else if (m_state == State::Paused) {
            m_paused_ms = target < 0 ? 0 : target;
            if (m_stream.live) {
                m_paused_ms = ClampLive(target);
            }
            if (m_stream.duration_ms > 0 && m_paused_ms > m_stream.duration_ms - 1000) {
                m_paused_ms = m_stream.duration_ms - 1000;
            }
        }
    } else if (command == "volume") {
        m_volume = std::atoi(arg1.c_str());
        if (m_volume < 0) m_volume = 0;
        if (m_volume > 100) m_volume = 100;
        m_audio.SetVolume(m_volume);
    } else if (command == "game-volume") {
        game_volume::Set(std::atoi(arg1.c_str()));
    } else if (command == "mix") {
        // "mix overtube|game <0-100>": lo que se quiere oír, contando el
        // volumen del sistema (las barras de OverTube enseñan eso). Si pide
        // más de lo que deja el sistema, se sube el del sistema y se baja la
        // parte propia del otro para que el otro no cambie.
        const bool game = arg1 == "game";
        int target = std::atoi(arg2.c_str());
        target = target < 0 ? 0 : target > 100 ? 100 : target;
        const int sys = system_volume::Percent();
        const auto set_own = [this](bool is_game, int value) {
            value = value < 0 ? 0 : value > 100 ? 100 : value;
            if (is_game) {
                game_volume::Set(value);
            } else {
                m_volume = value;
                m_audio.SetVolume(m_volume);
            }
        };
        if (sys < 0) {
            set_own(game, target);  // sin volumen del sistema: como antes
        } else {
            const int new_sys = target > sys ? system_volume::RaiseTo(target) : sys;
            if (new_sys != sys && sys > 0) {
                const int other = game ? m_volume : game_volume::Get();
                set_own(!game, (other * sys + new_sys / 2) / new_sys);
            }
            set_own(game, new_sys > 0 ? (target * 100 + new_sys / 2) / new_sys : target);
        }
    } else if (command == "replay") {
        if (m_state == State::Loading) {
            return;
        }
        const std::string id = m_video_id.empty() ? m_last_video_id : m_video_id;
        if (id.empty()) {
            return;
        }
        int64_t start = m_video_id.empty() ? m_last_position_ms : CurrentMs();
        if (m_state == State::Ended) {
            start = 0;
        }
        Load(id, start, true);
    } else if (command == "next") {
        // El primero de los relacionados del vídeo actual (los que usa la
        // reproducción automática), para el botón "siguiente" de la tarjeta.
        const std::string queued = QueuePop(m_queue_count);
        if (!queued.empty()) {
            Log("siguiente (cola): %s", queued.c_str());
            Load(queued, ResumePositionMs(queued), true);
            return;
        }
        const std::string id = m_video_id.empty() ? m_last_video_id : m_video_id;
        VideoItem next;
        if (!id.empty() && m_browser_ready && m_browser.NextAfter(id, next)) {
            Log("siguiente: %s", next.id.c_str());
            Load(next.id, ResumePositionMs(next.id), true);
        } else {
            Log("siguiente: aún no hay vídeos relacionados");
        }
    } else if (command == "calidad") {
        // Tamaño de los siguientes vídeos: 240 (por defecto) o 360. Si la
        // memoria ya se agotó una vez, se queda en 240p hasta reiniciar.
        const bool want_360 = std::atoi(arg1.c_str()) >= 360;
        g_hls_allow_360 = want_360 && !g_low_memory && g_heap_size >= kHeapFor360;
        Log("calidad del vídeo: hasta %dp%s", g_hls_allow_360 ? 360 : 240,
            want_360 && g_low_memory ? " (la memoria se agotó antes)" :
            want_360 && !g_hls_allow_360 ? " (el sistema no dejó memoria para 360p)" : "");
    } else if (command == "autoplay") {
        m_autoplay = arg1 != "0";
    } else if (command == "speed") {
        int speed = std::atoi(arg1.c_str());
        speed = speed < 75 ? 75 : speed > 200 ? 200 : speed;
        m_speed = speed;
        ApplySpeed();
        Log("velocidad: %d %%%s", m_speed, m_speed_now != m_speed ? " (en directo, 100 %)" : "");
    } else if (command == "cola-add" || command == "cola-first") {
        // El vídeo (id, título y canal) llega en query.txt.
        std::string line;
        ReadWholeFile(WYLDTUBE_QUERY_PATH, line, 512);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        const std::string id = LineId(line);
        if (!ValidVideoId(id)) {
            Log("cola: vídeo no válido");
            return;
        }
        std::vector<std::string> lines = ReadQueue();
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (LineId(lines[i]) == id) {
                lines.erase(lines.begin() + static_cast<long>(i));
                break;
            }
        }
        if (command == "cola-first") lines.insert(lines.begin(), line);
        else lines.push_back(line);
        if (lines.size() > WYLDTUBE_MAX_QUEUE) lines.resize(WYLDTUBE_MAX_QUEUE);
        WriteLinesTo(WYLDTUBE_QUEUE_PATH, lines);
        m_queue_count = static_cast<int>(lines.size());
    } else if (command == "cola-del") {
        m_queue_count = QueueRemove(arg1);
    } else if (command == "cola-clear") {
        WriteLinesTo(WYLDTUBE_QUEUE_PATH, {});
        m_queue_count = 0;
    } else if (command == "restart-ovl") {
        // Para las pruebas: si un overlay se cuelga con el foco puesto, cierra
        // nx-ovlloader y lo vuelve a lanzar (sin reiniciar la consola).
        constexpr u64 kOvlLoaderId = 0x420000000007E51AULL;
        Result rc = pmshellInitialize();
        Result rc_term = 0, rc_launch = 0;
        if (R_SUCCEEDED(rc)) {
            rc_term = pmshellTerminateProgram(kOvlLoaderId);
            svcSleepThread(800'000'000ULL);
            NcmProgramLocation location = {};
            location.program_id = kOvlLoaderId;
            location.storageID = NcmStorageId_None;
            u64 pid = 0;
            rc_launch = pmshellLaunchProgram(0, &location, &pid);
            pmshellExit();
        }
        Log("restart-ovl: pmshell=0x%x cerrar=0x%x lanzar=0x%x", rc, rc_term, rc_launch);
    } else if (command == "login") {
        account::StartLogin();  // cuenta de YouTube (ver account.hpp)
    } else if (command == "login-cancel") {
        account::CancelLogin();
    } else if (command == "logout") {
        account::CancelLogin();
        if (m_browser_ready) {
            m_browser.Request("logout", "", m_list_thumb_width);
        }
    } else if (command == "mas") {
        // Más vídeos de la lista que se ve ("mas <los que tiene> [tamaño]").
        if (!m_browser_ready) {
            return;
        }
        const int wanted = std::atoi(arg2.c_str());
        m_list_thumb_width = wanted == 192 || wanted == 256 ? wanted : WYLDTUBE_LIST_THUMB_WIDTH;
        m_browser.Request("", "", m_list_thumb_width, Browser::Mode::More, std::atoi(arg1.c_str()));
    } else if (command == "search" || command == "shorts" || command == "related" ||
               command == "inicio" || command == "history" || command == "feed" ||
               command == "cola") {
        if (!m_browser_ready) {
            return;
        }
        // Tamaño de las miniaturas: último argumento ("search 192",
        // "related <id> 192", "history 192", "feed subs 192"). Detrás puede
        // ir "k<n>": volver a la lista de antes si el Mini la guarda, con las
        // miniaturas desde el vídeo n.
        const bool two_args = command == "related" || command == "inicio" || command == "feed";
        const std::string& size = two_args ? arg2 : arg1;
        const std::string& keep = two_args ? arg3 : arg2;
        {
            const int wanted = std::atoi(size.c_str());  // 192: pantalla completa; 256: versiones anteriores
            m_list_thumb_width = wanted == 192 || wanted == 256 ? wanted : WYLDTUBE_LIST_THUMB_WIDTH;
        }
        const bool kept = keep.size() > 1 && keep[0] == 'k';
        const Browser::Mode mode = kept ? Browser::Mode::Keep : Browser::Mode::Fresh;
        const int focus = kept ? std::atoi(keep.c_str() + 1) : 0;
        std::string arg = command == "history" || command == "cola" ? std::string() : arg1;
        if (command == "search" || command == "shorts") {
            // La búsqueda puede llevar espacios y acentos: va en su archivo.
            arg.clear();
            ReadWholeFile(WYLDTUBE_QUERY_PATH, arg, 512);
            while (!arg.empty() && (arg.back() == '\n' || arg.back() == '\r')) arg.pop_back();
            if (arg.empty()) {
                return;
            }
        }
        m_browser.Request(command, arg, m_list_thumb_width, mode, focus);
    } else {
        Log("orden desconocida: %s", command.c_str());
    }
}

void Player::Load(const std::string& video_id, int64_t start_ms, bool play) {
    if (!m_video_id.empty() && m_video_id != video_id) {
        m_last_video_id = m_video_id;
        m_last_position_ms = CurrentMs();
        RememberCurrent();
    }
    // Si estaba en la cola, ya no hace falta que vuelva a sonar.
    if (m_queue_count > 0) m_queue_count = QueueRemove(video_id);
    m_downloader.Close();
    m_video.ClearStream();
    m_audio.Flush(start_ms);
    m_video_id = video_id;
    m_stream = StreamInfo();
    m_stream_worked = false;
    m_cues.clear();
    m_cues_loaded = false;
    m_error.clear();
    m_recoveries = 0;
    m_retry_at_ms = 0;
    m_live_clock = LiveClock();
    m_live_check = false;
    m_video.SetLiveClock(m_live_clock);
    m_state = State::Loading;
    m_paused_ms = start_ms;
    WriteState(true);

    // "A continuación" de este vídeo, ya mientras se carga (en otro hilo):
    // para la pantalla del overlay y para la reproducción automática.
    if (m_browser_ready) {
        m_browser.Request("related", video_id, m_list_thumb_width);
    }

    std::string error;
    if (!ResolveStream(m_http, video_id, m_stream, error)) {
        Fail(error);
        return;
    }
    if (m_stream.hls && !m_aac_ready) {
        Fail("este vídeo solo llega por HLS y no hay decodificador AAC");
        return;
    }
    if (m_thumb_id != video_id && SaveThumbnail(m_http, video_id)) {
        m_thumb_id = video_id;
    }
    m_last_video_id = video_id;
    Browser::AddToHistory(video_id, m_stream.title, m_stream.author);
    m_video.SetStream(m_stream);
    if (m_stream.live) {
        // Un directo empieza donde va ahora, salvo si se vuelve a él poco
        // después (pausa, vuelta desde YouTube) y lo pedido aún se puede ver.
        const int64_t window = LiveWindowStartMs();
        start_ms = start_ms >= window ? ClampLive(start_ms) : LiveEdgeMs();
        m_paused_ms = start_ms;
        m_audio.Flush(start_ms);
        Log("reproduciendo %s en directo (trozo %llu; vídeo %s %dx%d)", video_id.c_str(),
            static_cast<unsigned long long>(m_stream.hls_audio->SegmentAt(start_ms)),
            m_stream.video_url.empty() ? "no" : m_stream.video_codec == "avc" ? "H.264" : "VP9",
            m_stream.video_width, m_stream.video_height);
    } else if (m_stream.hls) {
        Log("reproduciendo %s desde %lld ms (HLS: audio AAC, vídeo %s %dx%d)", video_id.c_str(),
            static_cast<long long>(start_ms), m_stream.video_url.empty() ? "no" :
            m_stream.video_codec == "avc" ? "H.264" : "VP9",
            m_stream.video_width, m_stream.video_height);
    } else {
        Log("reproduciendo %s desde %lld ms (audio itag %d, vídeo itag %d %dx%d)",
            video_id.c_str(), static_cast<long long>(start_ms), m_stream.itag,
            m_stream.video_itag, m_stream.video_width, m_stream.video_height);
    }

    ApplySpeed();  // aún cargando: no salta
    m_next_position_save_ms = NowMs() + kPositionSaveMs;
    if (!play) {
        m_state = State::Paused;
        return;
    }
    m_state = State::Playing;
    SeekTo(start_ms);
}

void Player::StartStream(uint64_t offset, bool from_start, int64_t skip_until_ms) {
    m_input.Clear();
    m_skip_until_ms = skip_until_ms;
    m_input_finished = false;
    ++m_seek_epoch;
    m_audio.Flush(skip_until_ms);
    m_stretch.Reset();
    m_stretch_started = false;
    if (m_stream.hls) {
        m_adts.Reset();
        m_aac.Reset();
        if (m_stream.live) {
            m_live_expect_ms = m_stream.hls_audio->StartMs(static_cast<std::size_t>(offset));
            m_live_check = true;
        }
        m_downloader.OpenSegments(m_stream.hls_audio, m_stream.user_agent,
                                  static_cast<std::size_t>(offset));
        return;
    }
    m_demuxer.Reset(from_start);
    opus_decoder_ctl(m_opus, OPUS_RESET_STATE);
    m_downloader.Open(m_stream.url, m_stream.user_agent, m_stream.content_length, offset);
}

void Player::EnsureCues() {
    if (m_cues_loaded) {
        return;
    }
    m_cues_loaded = true;
    if (!m_stream.index_end || m_stream.index_end >= kMaxIndexBytes) {
        return;
    }
    char range[48];
    std::snprintf(range, sizeof(range), "%crange=0-%llu",
                  m_stream.url.find('?') == std::string::npos ? '?' : '&',
                  static_cast<unsigned long long>(m_stream.index_end));
    Http::Response response;
    if (!m_http.Request(m_stream.url + range, {"User-Agent: " + m_stream.user_agent}, nullptr,
                        nullptr, kMaxIndexBytes, response)) {
        Log("índice: %s", response.error.c_str());
        return;
    }
    if (!ParseWebmIndex(reinterpret_cast<const uint8_t*>(response.body.data()),
                        response.body.size(), m_cues)) {
        Log("índice: no se pudo leer");
        m_cues.clear();
    }
}

void Player::SeekTo(int64_t target_ms) {
    if (m_stream.live) {
        // Directo: ni antes de lo que YouTube guarda ni por delante de lo emitido.
        target_ms = ClampLive(target_ms);
        StartStream(m_stream.hls_audio->SegmentAt(target_ms), false, target_ms);
        return;
    }
    if (target_ms < 0) {
        target_ms = 0;
    }
    if (m_stream.duration_ms > 0 && target_ms > m_stream.duration_ms - 1000) {
        target_ms = m_stream.duration_ms > 1000 ? m_stream.duration_ms - 1000 : 0;
    }
    if (target_ms < 500) {
        StartStream(0, true, 0);
        return;
    }
    if (m_stream.hls) {
        // El trozo que contiene el instante; lo anterior a él se descarta.
        const std::size_t segment = m_stream.hls_audio->SegmentAt(target_ms);
        StartStream(segment, segment == 0, target_ms);
        return;
    }
    EnsureCues();
    const CuePoint* best = nullptr;
    for (const CuePoint& cue : m_cues) {
        if (cue.time_ms <= target_ms) {
            best = &cue;
        } else {
            break;
        }
    }
    if (best) {
        StartStream(best->offset, false, target_ms);
        return;
    }
    // Sin índice: se estima el byte y se empieza 15 s antes (más que la
    // distancia entre Clusters), descartando el audio hasta el punto pedido.
    uint64_t offset = 0;
    if (m_stream.duration_ms > 0) {
        const int64_t from_ms = target_ms > 15000 ? target_ms - 15000 : 0;
        offset = static_cast<uint64_t>(static_cast<double>(m_stream.content_length) *
                                       from_ms / m_stream.duration_ms);
    }
    StartStream(offset, offset == 0, target_ms);
}

void Player::Pause() {
    if (m_state != State::Playing) {
        return;
    }
    m_paused_ms = CurrentMs();
    RememberCurrent();
    m_downloader.Close();
    m_audio.Flush(m_paused_ms);
    m_retry_at_ms = 0;
    m_state = State::Paused;
}

void Player::Resume() {
    if (m_state != State::Paused) {
        return;
    }
    m_state = State::Playing;
    SeekTo(m_paused_ms);
}

void Player::Stop() {
    if (!m_video_id.empty()) {
        m_last_video_id = m_video_id;
        m_last_position_ms = m_state == State::Ended ? 0 : CurrentMs();
        RememberCurrent();
    }
    m_downloader.Close();
    m_video.ClearStream();
    m_audio.Flush(0);
    m_video_id.clear();
    m_error.clear();
    m_retry_at_ms = 0;
    m_state = State::Idle;
}

void Player::Fail(const std::string& message) {
    Log("error: %s", message.c_str());
    if (!m_video_id.empty()) {
        m_last_video_id = m_video_id;
        m_last_position_ms = CurrentMs();
    }
    m_downloader.Close();
    m_video.ClearStream();
    m_audio.Flush(0);
    m_error = message;
    m_state = State::Error;
}

void Player::Recover(int error) {
    const int64_t position = CurrentMs();
    if (++m_recoveries > kMaxRecoveries) {
        Fail(error > 0 ? "YouTube rechaza la descarga (HTTP " + std::to_string(error) + ")" :
             "sin conexión a internet");
        return;
    }
    if (error < 0) {
        // Red: se reintenta en un momento desde donde iba.
        Log("fallo de red; reintento %d", m_recoveries);
        m_downloader.Close();
        m_retry_at_ms = NowMs() + 2000 * m_recoveries;
        return;
    }
    // La URL ya no vale. Si nunca dio datos, ese cliente no sirve: probar el
    // siguiente; si funcionaba, ha caducado: pedirla otra vez.
    const int first = m_stream_worked ? 0 : m_stream.client_index + 1;
    Log("HTTP %d en el audio; pido otra URL (desde el cliente %d)", error, first);
    StreamInfo info;
    std::string message;
    if (!ResolveStream(m_http, m_video_id, info, message, first)) {
        Fail(message);
        return;
    }
    if (m_stream.live && !info.live) {
        // Un directo que ya no lo es ha terminado.
        Log("el directo ha terminado");
        m_stream = info;
        m_last_video_id = m_video_id;
        m_last_position_ms = 0;
        m_downloader.Close();
        m_video.ClearStream();
        m_audio.Flush(0);
        m_state = State::Ended;
        return;
    }
    m_stream = info;
    m_stream_worked = false;
    if (m_cues.empty()) {
        m_cues_loaded = false;  // quizá falló con la URL anterior
    }
    m_video.SetStream(m_stream);
    SeekTo(position);
}

int Player::DecodeNext(int64_t& timestamp_ms) {
    OpusPacket packet;
    if (m_stream.hls) {
        const AdtsDemuxer::Result result = m_adts.Next(m_input, packet);
        if (result == AdtsDemuxer::Result::NeedData) {
            return -1;
        }
        if (result != AdtsDemuxer::Result::Packet) {
            return 0;
        }
        timestamp_ms = m_stream.live ? MapLiveTimestamp(packet.timestamp_ms) :
                                       packet.timestamp_ms;
        const int frames = m_aac.Decode(packet.data, packet.size, m_pcm.data(), kMaxOpusFrames);
        // Lo decodificado es de la trama anterior (ver AacDecoder::DelayMs).
        timestamp_ms -= m_aac.DelayMs();
        return frames > 0 ? frames : 0;
    }
    const WebmDemuxer::Result result = m_demuxer.Next(m_input, packet);
    if (result == WebmDemuxer::Result::NeedData) {
        return -1;
    }
    if (result != WebmDemuxer::Result::Packet) {
        return 0;
    }
    timestamp_ms = packet.timestamp_ms;
    const int frames = opus_decode(m_opus, packet.data, static_cast<opus_int32>(packet.size),
                                   m_pcm.data(), kMaxOpusFrames, 0);
    return frames > 0 ? frames : 0;
}

void Player::Feed() {
    m_audio.Pump();
    for (int guard = 0; guard < 64 && m_audio.NeedsData() && !m_input_finished; ++guard) {
        int64_t timestamp_ms = 0;
        const int frames = DecodeNext(timestamp_ms);
        if (frames >= 0) {
            if (frames == 0) {
                continue;
            }
            int64_t start = timestamp_ms;
            int first = 0;
            if (start < m_skip_until_ms) {
                // Recortar lo anterior al punto de salto.
                const int64_t drop = (m_skip_until_ms - start) * AudioOut::kSampleRate / 1000;
                if (drop >= frames) {
                    continue;
                }
                first = static_cast<int>(drop);
                start = m_skip_until_ms;
            }
            PushAudio(m_pcm.data() + first * AudioOut::kChannels,
                      static_cast<std::size_t>(frames - first), start);
            continue;
        }
        // Faltan datos.
        if (m_downloader.Read(m_input) > 0) {
            m_stream_worked = true;
            m_recoveries = 0;
            continue;
        }
        const int error = m_downloader.Error();
        if (error != 0) {
            Recover(error);
            return;
        }
        if (m_downloader.Finished()) {
            m_input_finished = true;
        }
        break;
    }
    m_audio.Pump();

    if (m_input_finished) {
        if (m_stretch_started) {
            // Lo que quedaba en el estirador.
            m_stretched.clear();
            const std::size_t rest = m_stretch.Flush(m_stretched);
            if (rest) PushStretched(rest);
            m_stretch_started = false;
        }
        m_audio.Drain();
        if (m_audio.QueuedBlocks() == 0 && m_audio.PendingEmpty()) {
            Log("fin del vídeo");
            m_last_video_id = m_video_id;
            m_last_position_ms = 0;
            RememberPosition(m_video_id, 0, m_stream.duration_ms);  // visto: se borra
            m_downloader.Close();
            m_state = State::Ended;
            VideoItem next;
            // Primero la cola (aunque la reproducción automática esté quitada).
            const std::string queued = QueuePop(m_queue_count);
            if (!queued.empty()) {
                Log("cola: %s", queued.c_str());
                m_autoplay_next = queued;
            } else if (m_autoplay && m_browser_ready && m_browser.NextAfter(m_video_id, next)) {
                Log("reproducción automática: %s", next.id.c_str());
                m_autoplay_next = next.id;
            }
        }
    }
}

int64_t Player::LiveEdgeMs() const {
    const HlsPlaylist& list = *m_stream.hls_audio;
    const int64_t elapsed = NowMs() - m_stream.live_loaded_ms;
    // Lo último publicado al leer la lista, más lo que ha pasado desde entonces,
    // y dos trozos de margen (como hace YouTube, para no quedarse esperando).
    const int64_t newest = static_cast<int64_t>(list.LastSequence()) +
                           (elapsed > 0 ? elapsed / list.SegmentMs() : 0);
    return (newest - 2) * list.SegmentMs();
}

int64_t Player::LiveWindowStartMs() const {
    const HlsPlaylist& list = *m_stream.hls_audio;
    const int64_t elapsed = NowMs() - m_stream.live_loaded_ms;
    // Lo más antiguo de la lista, que avanza con el directo; un trozo de margen.
    const int64_t oldest = static_cast<int64_t>(list.FirstSequence()) +
                           (elapsed > 0 ? elapsed / list.SegmentMs() : 0) + 1;
    return oldest * list.SegmentMs();
}

int64_t Player::ClampLive(int64_t target_ms) const {
    const int64_t edge = LiveEdgeMs();
    const int64_t window = LiveWindowStartMs();
    if (target_ms > edge) {
        return edge;
    }
    return target_ms < window ? (window < edge ? window : edge) : target_ms;
}

// El primer paquete tras un salto fija la referencia del reloj del directo (si
// no la había o si no cuadra: el directo se reinició por su lado).
int64_t Player::MapLiveTimestamp(int64_t raw_ms) {
    if (m_live_check) {
        m_live_check = false;
        const int64_t mapped = m_live_clock.Map(raw_ms);
        const int64_t gap = mapped - m_live_expect_ms;
        if (!m_live_clock.valid || gap > 20000 || gap < -20000) {
            if (m_live_clock.valid) {
                Log("directo: el reloj de los trozos salta %lld ms; se vuelve a fijar",
                    static_cast<long long>(gap));
            }
            m_live_clock.valid = true;
            m_live_clock.ref_raw_ms = raw_ms;
            m_live_clock.ref_pos_ms = m_live_expect_ms;
            m_video.SetLiveClock(m_live_clock);
        }
    }
    return m_live_clock.Map(raw_ms);
}

int64_t Player::CurrentMs() const {
    switch (m_state) {
    case State::Playing:
        return m_audio.PositionMs();
    case State::Paused:
    case State::Loading:
        return m_paused_ms;
    case State::Ended:
        return m_stream.duration_ms;
    default:
        return 0;
    }
}

void Player::UpdateVideoClock() {
    const bool playing = m_state == State::Playing;
    const int64_t position = playing ? m_audio.SmoothPositionMs() : CurrentMs();
    m_video.SetClock(position, m_stream.live ? 0 : m_stream.duration_ms, playing,
                     playing || m_state == State::Paused, m_state == State::Loading,
                     m_seek_epoch);
}

void Player::WriteState(bool force) {
    const int64_t now = NowMs();
    const int64_t position = CurrentMs();
    // Todo menos la posición: si cambia, se escribe ya.
    char key[128];
    std::snprintf(key, sizeof(key), "%d|%s|%d|%d|%d|%s|%d|%d|%s", static_cast<int>(m_state),
                  m_video_id.c_str(), m_volume, game_volume::Get(), system_volume::Percent(),
                  m_thumb_id.c_str(), m_speed, m_queue_count, m_error.c_str());
    const bool changed = m_last_state_key != key;
    const bool moving = m_state == State::Playing;
    if (!force && !changed && !(moving && now >= m_next_state_ms)) {
        return;
    }
    m_next_state_ms = now + kStateIntervalMs;

    // Los campos que lee YouTube van primero.
    char head[512];
    std::snprintf(head, sizeof(head),
                  "state=%s\nvideoId=%s\nposition=%lld\npositionMs=%lld\nduration=%lld\n"
                  "volume=%d\nseq=%llu\nthumb=%s\nlastVideoId=%s\nlastPosition=%lld\n"
                  "lastPositionMs=%lld\nversion=%s\nautoplay=%d\n",
                  StateName(static_cast<int>(m_state)), m_video_id.c_str(),
                  // En directo, YouTube no debe saltar a un instante (vuelve
                  // a lo que se emite); positionMs sí lleva la cuenta interna.
                  static_cast<long long>(m_stream.live ? 0 : position / 1000),
                  static_cast<long long>(position),
                  static_cast<long long>(m_stream.duration_ms / 1000), m_volume,
                  m_last_sequence, m_thumb_id.c_str(), m_last_video_id.c_str(),
                  static_cast<long long>(m_last_position_ms / 1000),
                  static_cast<long long>(m_last_position_ms), WYLDTUBE_MINI_VERSION,
                  m_autoplay ? 1 : 0);
    std::string text = head;
    text += m_stream.live && !m_video_id.empty() ? "live=1\n" : "live=0\n";
    text += "gameVolume=" + std::to_string(game_volume::Get()) + "\n";
    text += "systemVolume=" + std::to_string(system_volume::Percent()) + "\n";
    text += "speed=" + std::to_string(m_speed) + "\n";
    text += "queue=" + std::to_string(m_queue_count) + "\n";
    text += "error=" + OneLine(m_error) + "\n";
    text += "title=" + OneLine(m_stream.title) + "\n";
    text += "author=" + OneLine(m_stream.author) + "\n";
    // Si no se pudo escribir, se repite en la siguiente vuelta.
    if (WriteWholeFile(WYLDTUBE_STATE_PATH, text.data(), text.size())) {
        m_last_state_key = key;
    } else {
        m_last_state_key.clear();
    }
}

void Player::PushAudio(const int16_t* pcm, std::size_t frames, int64_t start_ms) {
    if (m_speed_now == 100) {
        m_audio.Push(pcm, frames, start_ms);
        return;
    }
    if (!m_stretch_started) {
        m_stretch_started = true;
        m_stretch_base_ms = start_ms;
        m_stretch_out_frames = 0;
    }
    m_stretch.Push(pcm, frames);
    m_stretched.clear();
    const std::size_t out = m_stretch.Pull(m_stretched);
    if (out) PushStretched(out);
}

// Lo estirado, con su instante del vídeo: cada fotograma que suena avanza
// el vídeo según la velocidad.
void Player::PushStretched(std::size_t frames) {
    const int64_t start = m_stretch_base_ms +
        m_stretch_out_frames * 1000 * m_speed_now / (100LL * AudioOut::kSampleRate);
    m_audio.Push(m_stretched.data(), frames, start);
    m_stretch_out_frames += static_cast<int64_t>(frames);
}

void Player::ApplySpeed() {
    const int want = m_stream.live ? 100 : m_speed;
    if (want == m_speed_now) {
        return;
    }
    const int64_t position = CurrentMs();  // con la cuenta de antes
    m_speed_now = want;
    m_audio.SetSpeed(want);
    m_stretch.SetSpeed(want);
    if (m_state == State::Playing) {
        SeekTo(position);  // vacía lo que ya estaba en cola con la velocidad anterior
    }
}

void Player::RememberCurrent() {
    if (m_video_id.empty() || m_stream.live || m_state == State::Loading ||
        m_state == State::Error) {
        return;
    }
    RememberPosition(m_video_id, CurrentMs(), m_stream.duration_ms);
}
