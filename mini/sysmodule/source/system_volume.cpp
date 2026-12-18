#include "system_volume.hpp"

#include "util.hpp"

#include <switch.h>

namespace system_volume {
namespace {
    constexpr int64_t kIntervalMs = 100;

    bool g_open = false;
    bool g_failed = false;
    s32 g_min = 0;
    s32 g_max = 15;
    AudioTarget g_target = AudioTarget_Speaker;
    s32 g_level = -1;
    int g_percent = -1;
    float g_logged_master = -1.0f;
    s32 g_logged_level = -2;
    int64_t g_next_ms = 0;

    bool Open() {
        if (g_open) return true;
        if (g_failed) return false;
        const Result rc = audctlInitialize();
        if (R_FAILED(rc)) {
            Log("volumen del sistema: audctl no disponible (0x%x)", rc);
            g_failed = true;
            return false;
        }
        s32 value = 0;
        if (R_SUCCEEDED(audctlGetTargetVolumeMin(&value))) g_min = value;
        if (R_SUCCEEDED(audctlGetTargetVolumeMax(&value))) g_max = value;
        if (g_max <= g_min) g_max = g_min + 15;
        g_open = true;
        return true;
    }

    int ToPercent(s32 level) {
        const int range = g_max - g_min;
        const int p = static_cast<int>((level - g_min) * 100 + range / 2) / range;
        return p < 0 ? 0 : p > 100 ? 100 : p;
    }

    void Read() {
        if (!Open()) return;
        AudioTarget target = AudioTarget_Invalid;
        if (R_FAILED(audctlGetActiveOutputTarget(&target)) || target == AudioTarget_Invalid) {
            if (R_FAILED(audctlGetDefaultTarget(&target)) || target == AudioTarget_Invalid) {
                target = AudioTarget_Speaker;
            }
        }
        s32 level = 0;
        if (R_FAILED(audctlGetTargetVolume(&level, target))) {
            return;
        }
        g_target = target;
        g_level = level;
        g_percent = ToPercent(level);
        // En el registro, para saber qué mueven los botones en cada firmware.
        float master = -1.0f;
        audctlGetSystemOutputMasterVolume(&master);
        if (level != g_logged_level || master != g_logged_master) {
            g_logged_level = level;
            g_logged_master = master;
            Log("volumen del sistema: %d %% (nivel %d de %d-%d, salida %d, maestro %.2f)",
                g_percent, static_cast<int>(level), static_cast<int>(g_min),
                static_cast<int>(g_max), static_cast<int>(target), master);
        }
    }
}  // namespace

void Tick() {
    const int64_t now = NowMs();
    if (now < g_next_ms) return;
    g_next_ms = now + kIntervalMs;
    Read();
}

int Percent() {
    return g_percent;
}

int RaiseTo(int percent) {
    if (!Open() || g_level < 0) return g_percent;
    const int range = g_max - g_min;
    s32 level = g_min + static_cast<s32>((percent * range + 99) / 100);
    if (level > g_max) level = g_max;
    if (level <= g_level) return g_percent;
    const Result rc = audctlSetTargetVolume(g_target, level);
    if (R_FAILED(rc)) {
        Log("volumen del sistema: no se pudo subir (0x%x)", rc);
        return g_percent;
    }
    g_level = level;
    g_percent = ToPercent(level);
    return g_percent;
}

}  // namespace system_volume
