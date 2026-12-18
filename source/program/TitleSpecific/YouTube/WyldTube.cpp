#include "WyldTube.hpp"

#include "nn/fs.hpp"
#include "wyldtube_js.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nn::fs {
    // Presentes en el SDK, pero no declaradas en las cabeceras de exlaunch.
    Result DeleteFile(char const* path);
}

namespace TitleSpecific::YouTube::WyldTube {
    namespace {
        constexpr char kVersion[] = "1.8.0";

        // Valores de nn::oe (iguales a los de libnx).
        constexpr int kFocusHandlingModeSuspend = 0;
        constexpr int kFocusHandlingModeNoSuspend = 1;
        constexpr int kFocusStateInFocus = 1;
        constexpr int kFocusStateBackground = 3;  // menú HOME o consola en reposo
        constexpr unsigned int kMessageFocusStateChanged = 15;

        constexpr const char* kOeSetFocusHandlingModeSymbol =
            "_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE";
        constexpr const char* kOeGetCurrentFocusStateSymbol =
            "_ZN2nn2oe20GetCurrentFocusStateEv";
        constexpr const char* kOeTryPopNotificationMessageSymbol =
            "_ZN2nn2oe25TryPopNotificationMessageEPj";
        constexpr const char* kOePopNotificationMessageSymbol =
            "_ZN2nn2oe22PopNotificationMessageEv";

        constexpr char kMount[] = "wyldsd";
        constexpr char kConfigDir[] = "wyldsd:/config";
        constexpr char kDataDir[] = "wyldsd:/config/wyldtube";
        constexpr char kCommandPath[] = "wyldsd:/config/wyldtube/cmd.txt";
        constexpr char kStatePath[] = "wyldsd:/config/wyldtube/state.txt";
        constexpr char kLogPath[] = "wyldsd:/config/wyldtube/youtube_log.txt";
        constexpr long kLogMaxBytes = 64 * 1024;
        constexpr char kMiniPath[] =
            "wyldsd:/atmosphere/contents/4200000000005754/exefs.nsp";

        constexpr char kControlSuffix[] = ".wyldtube.invalid";
        constexpr u64 kTickFrequency = 19200000;  // cntpct_el0 en Switch
        constexpr u64 kStatusMaxAgeSeconds = 15;

        EvaluateFn g_evaluate = nullptr;
        void* g_global_environment = nullptr;

        using GetFocusStateFn = int (*)();
        GetFocusStateFn g_get_focus_state = nullptr;

        volatile bool g_handoff_enabled = true;
        volatile bool g_close_on_handoff = true;  // el Mini cierra YouTube al empezar
        bool g_startup_checked = false;
        int g_status_count = 0;
        int g_control_count = 0;
        int g_last_resource_type = -1;
        u32 g_seen_resource_types = 0;     // tipos de recurso por los que llegan órdenes
        u64 g_js_thread = 0;          // hilo de JavaScript (el que crea la ventana)
        char g_last_log[160] = {};    // última línea del registro, para el panel
        volatile int g_app_focus_mode = kFocusHandlingModeSuspend;
        bool g_set_focus_mode_hooked = false;
        int g_hooks_installed = 0;

        bool g_sd_mount_tried = false;
        bool g_sd_mounted = false;

        // Último estado del vídeo que envió wyldtube.js.
        char g_video_id[16] = {};
        volatile long g_video_time = 0;
        volatile bool g_video_playing = false;
        volatile u64 g_status_tick = 0;

        volatile bool g_handed_off = false;
        char g_handed_off_id[16] = {};

        // Mensaje pendiente para wyldtube.js (se entrega con la orden "sy").
        char g_inbox[320] = {};
        volatile bool g_inbox_pending = false;

        // Cerrojo mínimo: los hooks de foco y el de CSP corren en hilos
        // distintos de Cobalt.
        volatile int g_lock = 0;

        struct ScopedLock {
            ScopedLock() {
                while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) {
                }
            }
            ~ScopedLock() { __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE); }
        };

        // Identifica el hilo actual (dirección de su TLS, única por hilo).
        u64 CurrentThreadId() {
#if defined(__aarch64__)
            u64 value;
            asm volatile("mrs %0, tpidrro_el0" : "=r"(value));
            return value;
#else
            // Solo para las pruebas en PC.
            static thread_local char marker;
            return reinterpret_cast<u64>(&marker);
#endif
        }

        // Solo se puede evaluar JavaScript desde el hilo de la página.
        bool OnJsThread() {
            return g_js_thread != 0 && CurrentThreadId() == g_js_thread;
        }

        u64 GetTick() {
#if defined(__aarch64__)
            u64 tick;
            asm volatile("mrs %0, cntpct_el0" : "=r"(tick));
            return tick;
#else
            return WyldTubeTestTick();  // solo para las pruebas en PC
#endif
        }

        // ------------------------------------------------------------------
        // Tarjeta SD
        // ------------------------------------------------------------------

        bool EnsureSd() {
            if (g_sd_mounted) {
                return true;
            }
            if (g_sd_mount_tried) {
                return false;
            }
            g_sd_mount_tried = true;
            if (R_FAILED(nn::fs::MountSdCardForDebug(kMount))) {
                Logging.Log(EXL_LOG_PREFIX "WyldTube: no se pudo montar la SD\n");
                return false;
            }
            nn::fs::CreateDirectory(kConfigDir);
            nn::fs::CreateDirectory(kDataDir);
            g_sd_mounted = true;
            return true;
        }

        bool FileExists(const char* path) {
            nn::fs::FileHandle handle{};
            if (R_FAILED(nn::fs::OpenFile(&handle, path, nn::fs::OpenMode_Read))) {
                return false;
            }
            nn::fs::CloseFile(handle);
            return true;
        }

        void WaitMs(u64 milliseconds) {
            const u64 end = GetTick() + kTickFrequency / 1000 * milliseconds;
            while (GetTick() < end) {
            }
        }

        bool WriteTextFile(const char* path, const char* text) {
            if (!EnsureSd()) {
                return false;
            }
            const std::size_t length = std::strlen(text);
            const auto flush = nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush);
            // El Mini o el overlay pueden tener el archivo abierto un instante
            // (lo leen varias veces por segundo) y entonces no se puede borrar:
            // se reintenta durante unos milisegundos.
            for (int attempt = 0; attempt < 10; ++attempt) {
                nn::fs::DeleteFile(path);
                if (R_SUCCEEDED(nn::fs::CreateFile(path, static_cast<s64>(length)))) {
                    nn::fs::FileHandle handle{};
                    if (R_FAILED(nn::fs::OpenFile(&handle, path, nn::fs::OpenMode_Write))) {
                        return false;
                    }
                    const Result rc = nn::fs::WriteFile(handle, 0, text, length, flush);
                    nn::fs::CloseFile(handle);
                    return R_SUCCEEDED(rc);
                }
                WaitMs(3);
            }
            // Último recurso: sobrescribir en su sitio, rellenando con espacios
            // si el contenido anterior era más largo.
            nn::fs::FileHandle handle{};
            if (R_FAILED(nn::fs::OpenFile(&handle, path,
                                          nn::fs::OpenMode_Write | nn::fs::OpenMode_Append))) {
                return false;
            }
            long old_size = 0;
            nn::fs::GetFileSize(&old_size, handle);
            char padded[256];
            std::size_t total = length;
            if (length < sizeof(padded)) {
                std::memcpy(padded, text, length);
                while (total < static_cast<std::size_t>(old_size) && total < sizeof(padded)) {
                    padded[total++] = ' ';
                }
            }
            const Result rc = length < sizeof(padded) ?
                nn::fs::WriteFile(handle, 0, padded, total, flush) :
                nn::fs::WriteFile(handle, 0, text, length, flush);
            nn::fs::CloseFile(handle);
            return R_SUCCEEDED(rc);
        }

        // Lee un archivo de texto entero (truncado a size - 1).
        bool ReadTextFile(const char* path, char* buffer, std::size_t size) {
            buffer[0] = '\0';
            if (!EnsureSd()) {
                return false;
            }
            nn::fs::FileHandle handle{};
            if (R_FAILED(nn::fs::OpenFile(&handle, path, nn::fs::OpenMode_Read))) {
                return false;
            }
            long file_size = 0;
            bool ok = R_SUCCEEDED(nn::fs::GetFileSize(&file_size, handle));
            if (ok) {
                ulong to_read = static_cast<ulong>(file_size);
                if (to_read > size - 1) {
                    to_read = size - 1;
                }
                ok = R_SUCCEEDED(nn::fs::ReadFile(handle, 0, buffer, to_read));
                buffer[ok ? to_read : 0] = '\0';
            }
            nn::fs::CloseFile(handle);
            return ok;
        }

        // Registro en la SD (config/wyldtube/youtube_log.txt) para saber en
        // qué paso falla el relevo cuando no se puede depurar en la consola.
        void AppendLog(const char* format, ...) {
            if (!EnsureSd()) {
                return;
            }
            char line[256];
            const unsigned long long seconds = GetTick() / kTickFrequency;
            const int prefix = std::snprintf(line, sizeof(line), "[%llu] ", seconds);
            if (prefix < 0) {
                return;
            }
            std::va_list args;
            va_start(args, format);
            std::vsnprintf(line + prefix, sizeof(line) - prefix - 1, format, args);
            va_end(args);
            std::size_t length = std::strlen(line);
            {
                // Copia para el panel, sin comillas ni barras (va dentro de JS).
                std::size_t i = 0;
                for (const char* c = line + prefix; *c && i + 1 < sizeof(g_last_log); ++c) {
                    g_last_log[i++] = (*c == '"' || *c == '\\' || *c == '\n') ? '\'' : *c;
                }
                g_last_log[i] = '\0';
            }
            line[length++] = '\n';

            const auto flush = nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush);
            const int mode = nn::fs::OpenMode_Write | nn::fs::OpenMode_Append;
            nn::fs::FileHandle handle{};
            if (R_FAILED(nn::fs::OpenFile(&handle, kLogPath, mode))) {
                nn::fs::CreateFile(kLogPath, 0);
                if (R_FAILED(nn::fs::OpenFile(&handle, kLogPath, mode))) {
                    return;
                }
            }
            long size = 0;
            nn::fs::GetFileSize(&size, handle);
            if (size > kLogMaxBytes) {
                nn::fs::CloseFile(handle);
                nn::fs::DeleteFile(kLogPath);
                nn::fs::CreateFile(kLogPath, 0);
                if (R_FAILED(nn::fs::OpenFile(&handle, kLogPath, mode))) {
                    return;
                }
                size = 0;
            }
            nn::fs::WriteFile(handle, size, line, length, flush);
            nn::fs::CloseFile(handle);
        }

        // Busca "clave=valor" en un texto de líneas. Copia el valor.
        bool FindValue(const char* text, const char* key, char* out,
                       std::size_t out_size) {
            const std::size_t key_length = std::strlen(key);
            const char* line = text;
            while (line && *line) {
                if (std::strncmp(line, key, key_length) == 0 &&
                    line[key_length] == '=') {
                    const char* value = line + key_length + 1;
                    std::size_t i = 0;
                    while (value[i] && value[i] != '\n' && value[i] != '\r' &&
                           i + 1 < out_size) {
                        out[i] = value[i];
                        ++i;
                    }
                    out[i] = '\0';
                    return true;
                }
                line = std::strchr(line, '\n');
                if (line) {
                    ++line;
                }
            }
            return false;
        }

        bool SendCommand(const char* command) {
            char text[96];
            std::snprintf(text, sizeof(text), "%llu %s\n",
                          static_cast<unsigned long long>(GetTick()), command);
            return WriteTextFile(kCommandPath, text);
        }

        // ------------------------------------------------------------------
        // Relevo al pulsar HOME y al volver
        // ------------------------------------------------------------------

        long EstimatedVideoTime() {
            long time = g_video_time;
            if (g_video_playing && g_status_tick) {
                time += static_cast<long>((GetTick() - g_status_tick) / kTickFrequency);
            }
            return time;
        }

        bool VideoRecentlyPlaying() {
            if (!g_video_playing || !g_status_tick || !g_video_id[0]) {
                return false;
            }
            return (GetTick() - g_status_tick) / kTickFrequency < kStatusMaxAgeSeconds;
        }

        // Pasa un vídeo al Mini. Con "cerrar", el Mini cierra YouTube en
        // cuanto empieza a sonar (si no llega a sonar, YouTube sigue abierto).
        bool SendHandOff(const char* video_id, long seconds, bool close_app,
                         const char* origin) {
            char command[80];
            std::snprintf(command, sizeof(command), "play %s %ld%s", video_id, seconds,
                          close_app ? " cerrar" : "");
            if (!SendCommand(command)) {
                AppendLog("relevo (%s): no se pudo escribir cmd.txt", origin);
                return false;
            }
            {
                ScopedLock lock;
                std::memcpy(g_handed_off_id, video_id, sizeof(g_handed_off_id));
                g_handed_off_id[sizeof(g_handed_off_id) - 1] = '\0';
            }
            g_handed_off = true;
            AppendLog("relevo (%s): %s", origin, command);
            Logging.Log(EXL_LOG_PREFIX "WyldTube: relevo al Mini (%s)\n", command);
            return true;
        }

        void HandOffToMini() {
            char video_id[16];
            long seconds = 0;
            {
                ScopedLock lock;
                if (!g_handoff_enabled || g_handed_off || !VideoRecentlyPlaying()) {
                    AppendLog("HOME sin relevo: activado=%d ya=%d sonando=%d estados=%d",
                              g_handoff_enabled ? 1 : 0, g_handed_off ? 1 : 0,
                              VideoRecentlyPlaying() ? 1 : 0, g_status_count);
                    return;
                }
                std::memcpy(video_id, g_video_id, sizeof(video_id));
                seconds = EstimatedVideoTime();
            }
            SendHandOff(video_id, seconds, g_close_on_handoff, "foco");
        }

        void TakeBackFromMini() {
            if (!g_handed_off) {
                return;
            }
            g_handed_off = false;

            // Leer primero el estado y después parar el Mini.
            char state[1024];
            char position[24] = "";
            char video_id[16] = "";
            char playback[16] = "";
            // Si el Mini lo está reescribiendo justo ahora, puede faltar un
            // instante: se reintenta.
            for (int attempt = 0; attempt < 10; ++attempt) {
                if (ReadTextFile(kStatePath, state, sizeof(state)) &&
                    FindValue(state, "position", position, sizeof(position))) {
                    break;
                }
                WaitMs(5);
            }
            FindValue(state, "position", position, sizeof(position));
            FindValue(state, "videoId", video_id, sizeof(video_id));
            FindValue(state, "state", playback, sizeof(playback));
            SendCommand("stop");
            AppendLog("vuelta a YouTube: Mini en %s %s s (%s)", video_id, position, playback);

            // Solo si el Mini sigue con el mismo vídeo que se le pasó.
            if (!position[0] || std::strcmp(video_id, g_handed_off_id) != 0) {
                return;
            }
            // "loading" cuenta como reproduciendo; "paused", "ended" y "error", no.
            const bool playing = std::strcmp(playback, "playing") == 0 ||
                std::strcmp(playback, "loading") == 0;
            ScopedLock lock;
            std::snprintf(g_inbox, sizeof(g_inbox),
                          "window.__wyldtubeInbox={resume:{id:\"%s\",t:%ld,"
                          "playing:%s,at:Date.now()}};",
                          g_handed_off_id, std::strtol(position, nullptr, 10),
                          playing ? "true" : "false");
            g_inbox_pending = true;
        }

        // YouTube se abrió de nuevo (por ejemplo, después de que el Mini lo
        // cerrara): si el Mini tiene un vídeo, YouTube lo abre y sigue con él.
        void ResumeFromMiniAtStartup() {
            if (g_startup_checked) {
                return;
            }
            g_startup_checked = true;
            char state[1024];
            if (!ReadTextFile(kStatePath, state, sizeof(state))) {
                return;
            }
            char position[24] = "";
            char video_id[16] = "";
            char playback[16] = "";
            FindValue(state, "position", position, sizeof(position));
            FindValue(state, "videoId", video_id, sizeof(video_id));
            FindValue(state, "state", playback, sizeof(playback));
            const bool playing = std::strcmp(playback, "playing") == 0 ||
                std::strcmp(playback, "loading") == 0;
            if (std::strlen(video_id) != 11 || !position[0] ||
                (!playing && std::strcmp(playback, "paused") != 0)) {
                return;
            }
            SendCommand("stop");
            AppendLog("arranque: el Mini tenía %s en %s s (%s); YouTube sigue con él",
                      video_id, position, playback);
            ScopedLock lock;
            std::snprintf(g_inbox, sizeof(g_inbox),
                          "window.__wyldtubeInbox={resume:{id:\"%s\",t:%ld,"
                          "playing:%s,open:true,at:Date.now()}};",
                          video_id, std::strtol(position, nullptr, 10),
                          playing ? "true" : "false");
            g_inbox_pending = true;
        }

        void OnNotificationMessage(unsigned int message) {
            if (message != kMessageFocusStateChanged || !g_get_focus_state) {
                return;
            }
            const int state = g_get_focus_state();
            AppendLog("foco: estado %d", state);
            if (state == kFocusStateBackground) {
                HandOffToMini();
            } else if (state == kFocusStateInFocus) {
                TakeBackFromMini();
            }
        }
    }

    // ----------------------------------------------------------------------
    // Hooks de nn::oe
    // ----------------------------------------------------------------------

    HOOK_DEFINE_TRAMPOLINE(OeSetFocusHandlingMode) {
        static void Callback(int mode) {
            g_app_focus_mode = mode;
            // Sin suspender, la app recibe el aviso de HOME a tiempo para
            // hacer el relevo (si se suspendiera, lo recibiría al volver).
            Orig(g_handoff_enabled ? kFocusHandlingModeNoSuspend : mode);
        }
    };

    HOOK_DEFINE_TRAMPOLINE(OeTryPopNotificationMessage) {
        static bool Callback(unsigned int* message) {
            const bool popped = Orig(message);
            if (popped) {
                OnNotificationMessage(*message);
            }
            return popped;
        }
    };

    HOOK_DEFINE_TRAMPOLINE(OePopNotificationMessage) {
        static unsigned int Callback() {
            const unsigned int message = Orig();
            OnNotificationMessage(message);
            return message;
        }
    };

    namespace {
        void ApplyFocusHandlingMode() {
            if (g_set_focus_mode_hooked) {
                OeSetFocusHandlingMode::Orig(g_handoff_enabled ?
                    kFocusHandlingModeNoSuspend : g_app_focus_mode);
            }
        }

        int HexValue(char c) {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }

        // "<xx>-<id en hex>-<segundo>-<letra>": id, segundo y la letra final.
        bool ParseVideoCommand(const char* text, std::size_t length, char* id,
                               long* seconds, char* flag) {
            const char* end = text + length;
            const char* hex = text + 3;
            const char* dash = static_cast<const char*>(
                std::memchr(hex, '-', end - hex));
            if (!dash || dash == hex || (dash - hex) % 2 != 0 || (dash - hex) / 2 >= 16) {
                return false;
            }
            std::memset(id, 0, 16);
            for (int i = 0; hex + i * 2 < dash; ++i) {
                const int high = HexValue(hex[i * 2]);
                const int low = HexValue(hex[i * 2 + 1]);
                if (high < 0 || low < 0) {
                    return false;
                }
                id[i] = static_cast<char>(high * 16 + low);
            }
            *seconds = 0;
            const char* cursor = dash + 1;
            while (cursor < end && *cursor >= '0' && *cursor <= '9') {
                *seconds = *seconds * 10 + (*cursor - '0');
                ++cursor;
            }
            if (cursor + 1 >= end || *cursor != '-') {
                return false;
            }
            *flag = cursor[1];
            return true;
        }

        // "st-<id en hex>-<segundo>-<0|1>"
        void HandleStatus(const char* text, std::size_t length) {
            char id[16];
            long seconds = 0;
            char flag = 0;
            if (!ParseVideoCommand(text, length, id, &seconds, &flag)) {
                return;
            }
            if (g_status_count++ == 0) {
                AppendLog("primer estado de wyldtube.js: %s %ld s %c", id, seconds, flag);
            }
            ScopedLock lock;
            std::memcpy(g_video_id, id, sizeof(g_video_id));
            g_video_time = seconds;
            g_video_playing = flag == '1';
            g_status_tick = GetTick();
        }

        // "mp-<id en hex>-<segundo>-<c|k>": pasar ya al Mini; "c" = cerrar YouTube.
        void HandleHandOffRequest(const char* text, std::size_t length) {
            char id[16];
            long seconds = 0;
            char flag = 0;
            if (!ParseVideoCommand(text, length, id, &seconds, &flag)) {
                AppendLog("orden mp ilegible");
                return;
            }
            if (g_handed_off && std::strcmp(id, g_handed_off_id) == 0) {
                // Ya lo pasó el aviso de foco: no se repite (el Mini lo
                // volvería a cargar).
                AppendLog("mp: ya estaba pasado al Mini");
                return;
            }
            SendHandOff(id, seconds, flag == 'c', "wyldtube.js");
        }

        void DeliverInbox() {
            if (!OnJsThread()) {
                return;  // queda pendiente para la próxima "sy" por XHR
            }
            char script[sizeof(g_inbox)];
            {
                ScopedLock lock;
                if (!g_inbox_pending) {
                    return;
                }
                std::memcpy(script, g_inbox, sizeof(script));
                g_inbox_pending = false;
            }
            if (g_evaluate && g_global_environment) {
                g_evaluate(g_global_environment,
                           reinterpret_cast<const unsigned char*>(script),
                           std::strlen(script), "wyldtube_inbox.js");
            }
        }
    }

    namespace {
        long g_last_js_log_seq = 0;

        // «<n>-<hex>»: una línea de wyldtube.js para youtube_log.txt. El
        // número descarta la copia (la orden llega por XHR y por imagen).
        void HandleJsLog(const char* text, std::size_t length) {
            std::size_t pos = 0;
            long seq = 0;
            while (pos < length && pos < 9 && text[pos] >= '0' && text[pos] <= '9') {
                seq = seq * 10 + (text[pos] - '0');
                ++pos;
            }
            if (pos == 0 || pos >= length || text[pos] != '-' || seq <= g_last_js_log_seq) {
                return;
            }
            g_last_js_log_seq = seq;
            ++pos;
            char line[48];
            std::size_t out = 0;
            while (pos + 1 < length && out < sizeof(line) - 1) {
                const int high = HexValue(text[pos]);
                const int low = HexValue(text[pos + 1]);
                if (high < 0 || low < 0) {
                    break;
                }
                const char c = static_cast<char>(high * 16 + low);
                line[out++] = (c >= 0x20 && c <= 0x7e) ? c : '?';
                pos += 2;
            }
            line[out] = '\0';
            if (out > 0) {
                AppendLog("js: %s", line);
            }
        }
    }

    bool HandleControlHost(const char* host, std::size_t length, int resource_type) {
        const std::size_t suffix_length = sizeof(kControlSuffix) - 1;
        if (!host || length <= suffix_length ||
            std::memcmp(host + length - suffix_length, kControlSuffix,
                        suffix_length) != 0) {
            return false;
        }
        const std::size_t command_length = length - suffix_length;

        ++g_control_count;
        const u32 type_bit = resource_type >= 0 && resource_type < 32 ?
            (1u << resource_type) : 0x80000000u;
        if (!(g_seen_resource_types & type_bit)) {
            g_seen_resource_types |= type_bit;
            AppendLog("orden de wyldtube.js recibida (tipo de recurso %d, hilo JS %s): %.*s",
                      resource_type, OnJsThread() ? "sí" : "no",
                      static_cast<int>(command_length < 40 ? command_length : 40), host);
        }
        g_last_resource_type = resource_type;

        if (command_length > 3 && std::memcmp(host, "lg-", 3) == 0) {
            HandleJsLog(host + 3, command_length - 3);
        } else if (command_length > 3 && std::memcmp(host, "pg-", 3) == 0) {
            // Comprobación del canal desde el panel: se contesta con datos.
            if (OnJsThread() && g_evaluate && g_global_environment) {
                char script[400];
                const int written = std::snprintf(
                    script, sizeof(script),
                    "window.__wyldtubePong={n:\"%.*s\",ordenes:%d,estados:%d,tipo:%d,"
                    "relevo:%s,cerrar:%s,ultimo:\"%s\"};",
                    static_cast<int>(command_length - 3 < 12 ? command_length - 3 : 12),
                    host + 3, g_control_count, g_status_count, resource_type,
                    g_handed_off ? "true" : "false", g_close_on_handoff ? "true" : "false",
                    g_last_log);
                if (written > 0 && written < static_cast<int>(sizeof(script))) {
                    g_evaluate(g_global_environment,
                               reinterpret_cast<const unsigned char*>(script),
                               static_cast<unsigned long>(written), "wyldtube_pong.js");
                }
            }
        } else if (command_length == 4 && std::memcmp(host, "ho-1", 4) == 0) {
            g_handoff_enabled = true;
            ApplyFocusHandlingMode();
            AppendLog("wyldtube.js: relevo al pulsar HOME activado");
        } else if (command_length == 4 && std::memcmp(host, "ho-0", 4) == 0) {
            g_handoff_enabled = false;
            ApplyFocusHandlingMode();
            AppendLog("wyldtube.js: relevo al pulsar HOME desactivado");
        } else if (command_length == 4 && std::memcmp(host, "cy-1", 4) == 0) {
            g_close_on_handoff = true;
        } else if (command_length == 4 && std::memcmp(host, "cy-0", 4) == 0) {
            g_close_on_handoff = false;
        } else if (command_length > 3 && std::memcmp(host, "st-", 3) == 0) {
            HandleStatus(host, command_length);
        } else if (command_length > 3 && std::memcmp(host, "mp-", 3) == 0) {
            HandleHandOffRequest(host, command_length);
        } else if (command_length == 2 && std::memcmp(host, "tb", 2) == 0) {
            TakeBackFromMini();
        } else if (command_length == 2 && std::memcmp(host, "rs", 2) == 0) {
            ResumeFromMiniAtStartup();
        } else if (command_length == 2 && std::memcmp(host, "sy", 2) == 0) {
            DeliverInbox();
        }
        return true;
    }

    void Install(EvaluateFn evaluate) {
        g_evaluate = evaluate;

        uintptr_t get_focus_state = 0;
        nn::ro::LookupSymbol(&get_focus_state, kOeGetCurrentFocusStateSymbol);
        g_get_focus_state = reinterpret_cast<GetFocusStateFn>(get_focus_state);

        g_hooks_installed = g_get_focus_state ? 1 : 0;
        g_set_focus_mode_hooked =
            OeSetFocusHandlingMode::InstallAtSymbol(kOeSetFocusHandlingModeSymbol);
        if (g_set_focus_mode_hooked) {
            ++g_hooks_installed;
        }
        if (OeTryPopNotificationMessage::InstallAtSymbol(
                kOeTryPopNotificationMessageSymbol)) {
            ++g_hooks_installed;
        }
        if (OePopNotificationMessage::InstallAtSymbol(
                kOePopNotificationMessageSymbol)) {
            ++g_hooks_installed;
        }
        Logging.Log(EXL_LOG_PREFIX "WyldTube hooks: %d/4\n", g_hooks_installed);
    }

    void OnWindowCreated(void* global_environment) {
        if (!g_evaluate) {
            return;
        }
        g_global_environment = global_environment;
        g_js_thread = CurrentThreadId();
        // Página nueva: wyldtube.js vuelve a numerar sus líneas desde 1.
        g_last_js_log_seq = 0;
        ApplyFocusHandlingMode();

        const bool sd = EnsureSd();
        const bool mini = sd && FileExists(kMiniPath);

        char status[224];
        const int length = std::snprintf(
            status, sizeof(status),
            "window.__wyldtubeNative={version:\"%s\",hooks:%d,handoff:%s,"
            "sd:%s,mini:%s};",
            kVersion, g_hooks_installed, g_handoff_enabled ? "true" : "false",
            sd ? "true" : "false", mini ? "true" : "false");
        if (length > 0 && length < static_cast<int>(sizeof(status))) {
            g_evaluate(global_environment,
                       reinterpret_cast<const unsigned char*>(status),
                       static_cast<unsigned long>(length),
                       "wyldtube_native_status.js");
        }
        AppendLog("WyldTube %s: hooks %d/4, Mini %s", kVersion, g_hooks_installed,
                  mini ? "instalado" : "no instalado");
        g_evaluate(global_environment, wyldtube_js, wyldtube_js_size,
                   "wyldtube.js");
    }
}
