#include "game_volume.hpp"

#include "util.hpp"

#include <switch.h>

namespace game_volume {
namespace {
    constexpr int64_t kIntervalMs = 100;

    int g_percent = 100;
    bool g_restore = false;   // falta dejar el juego al 100 % una vez
    bool g_pm_open = false;
    bool g_aud_open = false;
    bool g_error_logged = false;
    u64 g_logged_pid = 0;
    int g_logged_percent = -1;
    int64_t g_next_ms = 0;

    bool Open() {
        if (!g_pm_open) {
            const Result rc = pmdmntInitialize();
            if (R_FAILED(rc)) {
                if (!g_error_logged) Log("volumen del juego: pm:dmnt no disponible (0x%x)", rc);
                g_error_logged = true;
                return false;
            }
            g_pm_open = true;
        }
        if (!g_aud_open) {
            if (hosversionBefore(11, 0, 0)) {
                if (!g_error_logged) Log("volumen del juego: necesita el firmware 11.0.0 o más");
                g_error_logged = true;
                return false;
            }
            const Result rc = audaInitialize();
            if (R_FAILED(rc)) {
                // aud:a admite una sola sesión: otro programa (sys-tune) puede tenerla.
                if (!g_error_logged) Log("volumen del juego: aud:a no disponible (0x%x)", rc);
                g_error_logged = true;
                return false;
            }
            g_aud_open = true;
        }
        return true;
    }

    void Close() {
        if (g_aud_open) {
            audaExit();
            g_aud_open = false;
        }
        if (g_pm_open) {
            pmdmntExit();
            g_pm_open = false;
        }
    }

    // Devuelve false si no se pudo (se reintenta en la vuelta siguiente).
    bool Apply(int percent) {
        if (!Open()) return false;
        u64 pid = 0;
        if (R_FAILED(pmdmntGetApplicationProcessId(&pid)) || pid == 0) {
            return true;  // no hay juego abierto: nada que hacer
        }
        const float volume = static_cast<float>(percent) / 100.0f;
        Result rc = audaSetAudioOutputProcessMasterVolume(pid, 0, volume);
        if (R_SUCCEEDED(rc)) {
            // Igual que sys-tune: también la del otro lado, que en algunos
            // firmwares es la que cubre todo el audio del proceso.
            rc = audaSetAudioInputProcessMasterVolume(pid, 0, volume);
        }
        if (R_FAILED(rc)) {
            if (!g_error_logged) Log("volumen del juego: no se pudo cambiar (0x%x)", rc);
            g_error_logged = true;
            return false;
        }
        if (pid != g_logged_pid || percent != g_logged_percent) {
            g_logged_pid = pid;
            g_logged_percent = percent;
            Log("volumen del juego: %d %% (proceso %llu)", percent,
                static_cast<unsigned long long>(pid));
        }
        return true;
    }
}  // namespace

void Set(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (percent == 100 && g_percent != 100) {
        g_restore = true;
    }
    g_percent = percent;
    g_error_logged = false;  // un intento nuevo puede dar otro motivo
    g_next_ms = 0;
}

int Get() {
    return g_percent;
}

void Tick() {
    const int64_t now = NowMs();
    if (now < g_next_ms) return;
    g_next_ms = now + kIntervalMs;
    if (g_percent < 100) {
        Apply(g_percent);
    } else if (g_restore) {
        if (Apply(100)) {
            g_restore = false;
            g_logged_percent = -1;
            Close();  // al 100 % el sistema lo lleva solo; aud:a queda libre
        }
    }
}

void Shutdown() {
    if (g_percent < 100 || g_restore) {
        Apply(100);
    }
    Close();
}

}  // namespace game_volume
