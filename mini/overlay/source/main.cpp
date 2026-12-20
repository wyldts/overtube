// Overlay de Tesla/Ultrahand para WyldTube Mini:
// - Menú: miniatura, título, progreso, controles y volumen.
// - Ventana de vídeo (PiP): el vídeo encima del juego, que sigue recibiendo
//   los botones; se maneja con el táctil como la de YouTube en Android (ver
//   PipGui). El combo de Tesla vuelve al menú.

#define TESLA_INIT_IMPL
#include <tesla.hpp>

#include "migracion.hpp"
#include "wyldtube_mini.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Memoria: el overlay tiene ~6 MB de heap y se compila sin excepciones, así
// que quedarse sin memoria abortaría el overlay y, con él, el cargador de
// overlays (error del sistema). Antes de rendirse, operator new suelta una
// reserva de emergencia y las miniaturas (que se vuelven a pedir luego).
// ---------------------------------------------------------------------------
namespace wyld_memory {
    void (*g_low_memory_hook)() = nullptr;
    void* g_emergency = nullptr;
    constexpr std::size_t kEmergencyBytes = 384 * 1024;
    bool g_squeezed = false;  // se usó el plan B (para volver a reservar)

    void* Allocate(std::size_t size) {
        if (size == 0) size = 1;
        void* p = std::malloc(size);
        if (p) return p;
        g_squeezed = true;
        if (g_emergency) {
            std::free(g_emergency);
            g_emergency = nullptr;
        }
        if (g_low_memory_hook) g_low_memory_hook();
        p = std::malloc(size);
        if (!p) std::abort();
        return p;
    }

    // Vuelve a apartar la reserva cuando sobra memoria.
    void Replenish() {
        if (!g_emergency && tsl::hlp::heapFreeBytes() > 2 * 1024 * 1024) {
            g_emergency = std::malloc(kEmergencyBytes);
        }
    }
}

void* operator new(std::size_t size) { return wyld_memory::Allocate(size); }
void* operator new[](std::size_t size) { return wyld_memory::Allocate(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace yt {
    std::string FontSafe(const std::string& text);  // en youtube.hpp
}

namespace {
    constexpr int kThumbWidth = 192;   // miniatura del menú
    constexpr int kThumbHeight = 108;
    constexpr u64 kStatePollNs = 500'000'000ULL;

    // ---------------------------------------------------------------------
    // Estado del Mini (state.txt)
    // ---------------------------------------------------------------------

    struct MiniState {
        std::string state = "idle";
        std::string video_id;
        std::string title;
        std::string author;
        std::string error;
        std::string thumb;
        long long position_ms = 0;
        long long duration_s = 0;
        int volume = 100;
        int game_volume = 100;  // el del juego (aud:a, lo aplica el Mini)
        int system_volume = -1;  // el de los botones de la consola (-1: no se sabe)
        // Lo que de verdad se oye: la parte propia por el volumen del sistema.
        int Heard(int own) const {
            return system_volume < 0 ? own : (own * system_volume + 50) / 100;
        }
        bool live = false;  // directo: sin duración
        int speed = 100;    // velocidad elegida (por ciento)
        int queue = 0;      // vídeos en la cola
    };

    // Velocidades que se pueden elegir, en orden (la siguiente al pulsar).
    constexpr int kSpeeds[] = {100, 125, 150, 175, 200, 75};
    int NextSpeed(int speed) {
        const int count = static_cast<int>(sizeof(kSpeeds) / sizeof(kSpeeds[0]));
        for (int i = 0; i < count; ++i) {
            if (kSpeeds[i] == speed) return kSpeeds[(i + 1) % count];
        }
        return 100;
    }
    // "1x", "1,25x", "0,75x"...
    std::string SpeedName(int speed) {
        char text[16];
        if (speed % 100 == 0) std::snprintf(text, sizeof(text), "%dx", speed / 100);
        else if (speed % 10 == 0) std::snprintf(text, sizeof(text), "%d,%dx", speed / 100, speed / 10 % 10);
        else std::snprintf(text, sizeof(text), "%d,%02dx", speed / 100, speed % 100);
        return text;
    }

    std::string FindValue(const std::string& text, const char* key) {
        const std::string prefix = std::string(key) + "=";
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) {
                end = text.size();
            }
            if (text.compare(pos, prefix.size(), prefix) == 0) {
                return text.substr(pos + prefix.size(), end - pos - prefix.size());
            }
            pos = end + 1;
        }
        return std::string();
    }

    bool ReadFile(const char* path, std::string& out, std::size_t max_size) {
        out.clear();
        FILE* file = std::fopen(path, "rb");
        if (!file) {
            return false;
        }
        char chunk[1024];
        std::size_t read;
        while ((read = std::fread(chunk, 1, sizeof(chunk), file)) > 0 &&
               out.size() + read <= max_size) {
            out.append(chunk, read);
        }
        std::fclose(file);
        return true;
    }

    bool WriteFileAtomic(const char* path, const std::string& text) {
        const std::string temporary = std::string(path) + ".tmp";
        FILE* file = std::fopen(temporary.c_str(), "wb");
        if (!file) {
            return false;
        }
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
        std::remove(path);
        return std::rename(temporary.c_str(), path) == 0;
    }

    MiniState ReadState() {
        MiniState state;
        std::string text;
        // El Mini lo reescribe a menudo: si justo falta o está a medias, reintentar.
        for (int attempt = 0; attempt < 5; ++attempt) {
            if (ReadFile(WYLDTUBE_STATE_PATH, text, 8192) && text.find("\nauthor=") != std::string::npos) {
                break;
            }
            text.clear();
            svcSleepThread(4'000'000ULL);
        }
        if (text.empty()) {
            return state;
        }
        state.state = FindValue(text, "state");
        state.video_id = FindValue(text, "videoId");
        // Sin caracteres que la fuente no tiene (salían como cuadros en los
        // ajustes y en la ventana): ver yt::FontSafe en youtube.hpp.
        state.title = yt::FontSafe(FindValue(text, "title"));
        state.author = yt::FontSafe(FindValue(text, "author"));
        state.error = FindValue(text, "error");
        state.thumb = FindValue(text, "thumb");
        state.position_ms = std::atoll(FindValue(text, "positionMs").c_str());
        state.duration_s = std::atoll(FindValue(text, "duration").c_str());
        state.live = FindValue(text, "live") == "1";
        const std::string speed = FindValue(text, "speed");
        state.speed = speed.empty() ? 100 : std::atoi(speed.c_str());
        state.queue = std::atoi(FindValue(text, "queue").c_str());
        const std::string volume = FindValue(text, "volume");
        state.volume = volume.empty() ? 100 : std::atoi(volume.c_str());
        const std::string game_volume = FindValue(text, "gameVolume");
        state.game_volume = game_volume.empty() ? 100 : std::atoi(game_volume.c_str());
        const std::string system_volume = FindValue(text, "systemVolume");
        state.system_volume = system_volume.empty() ? -1 : std::atoi(system_volume.c_str());
        return state;
    }

    void SendCommand(const char* command) {
        char text[96];
        std::snprintf(text, sizeof(text), "%llu %s\n",
                      static_cast<unsigned long long>(armGetSystemTick()), command);
        WriteFileAtomic(WYLDTUBE_CMD_PATH, text);
    }

    // Los botones de un combo con sus símbolos ("R+DDOWN" -> R + flecha abajo).
    std::string ComboGlyphs(u64 keys) {
        if (keys == 0) return "(ninguno)";
        std::string text;
        for (const auto& info : tsl::impl::KEYS_INFO) {
            if (!(keys & info.key)) continue;
            if (!text.empty()) text += "+";
            text += info.glyph;
        }
        return text;
    }

    // ¿Hay sesión de YouTube guardada? (la clave la guarda el Mini)
    bool SignedIn() {
        FILE* file = std::fopen(WYLDTUBE_ACCOUNT_PATH, "rb");
        if (!file) return false;
        std::fclose(file);
        return true;
    }

    bool MiniRunning() {
        u64 pid = 0;
        return R_SUCCEEDED(pmdmntGetProcessId(&pid, WYLDTUBE_MINI_PROGRAM_ID)) && pid != 0;
    }

    bool LaunchMini() {
        bool ok = false;
        tsl::hlp::doWithSmSession([&ok] {
            if (R_FAILED(pmshellInitialize())) {
                return;
            }
            const NcmProgramLocation location = {
                .program_id = WYLDTUBE_MINI_PROGRAM_ID,
                .storageID = NcmStorageId_None,
            };
            u64 pid = 0;
            ok = R_SUCCEEDED(pmshellLaunchProgram(0, &location, &pid));
            pmshellExit();
        });
        return ok;
    }

    std::string FormatTime(long long seconds) {
        if (seconds < 0) {
            seconds = 0;
        }
        char text[24];
        if (seconds >= 3600) {
            std::snprintf(text, sizeof(text), "%lld:%02lld:%02lld", seconds / 3600,
                          (seconds / 60) % 60, seconds % 60);
        } else {
            std::snprintf(text, sizeof(text), "%lld:%02lld", seconds / 60, seconds % 60);
        }
        return text;
    }

    // Recorta un texto UTF-8 a max_chars caracteres, añadiendo "...".
    std::string Shorten(const std::string& text, std::size_t max_chars) {
        std::size_t chars = 0;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
                if (chars == max_chars) {
                    return text.substr(0, i) + "...";
                }
                ++chars;
            }
        }
        return text;
    }

    const char* StateLabel(const std::string& state, bool has_video = false) {
        if (state == "playing") return "Reproduciendo";
        if (state == "paused") return "En pausa";
        if (state == "loading") return "Cargando...";
        if (state == "ended") return "Terminado";
        if (state == "error") return "Error";
        return has_video ? "Detenido" : "Sin vídeo";
    }

    // Miniatura de thumb.rgba (320x180 RGBA8888) reducida a width x height en
    // RGBA4444 (orden de bits de tsl::Color).
    bool LoadThumbnail(int width, int height, std::vector<u16>& out) {
        out.clear();
        // Se lee fila a fila (solo las que hacen falta): copiar el archivo entero
        // (230 KB) en un bloque seguido era de lo que más apretaba la memoria.
        const std::size_t pixels = static_cast<std::size_t>(width) * height;
        if (tsl::hlp::heapFreeBytes() < pixels * 2 + 600 * 1024) {
            return false;
        }
        FILE* file = std::fopen(WYLDTUBE_THUMB_PATH, "rb");
        if (!file) return false;
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        if (size != static_cast<long>(WYLDTUBE_THUMB_WIDTH) * WYLDTUBE_THUMB_HEIGHT * 4) {
            std::fclose(file);
            return false;
        }
        out.resize(pixels);
        // Cada píxel es la media de su zona (antes, uno solo: dientes de
        // sierra) y el paso a 4 bits lleva un tramado 4x4 (sin él, bandas).
        static constexpr u8 kDither[4][4] = {
            {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        u8 row[WYLDTUBE_THUMB_WIDTH * 4];
        static u32 sums[WYLDTUBE_THUMB_WIDTH][3];
        static u16 counts[WYLDTUBE_THUMB_WIDTH];
        const int out_w = std::min(width, WYLDTUBE_THUMB_WIDTH);
        bool ok = true;
        for (int y = 0; y < height && ok; ++y) {
            const int y0 = y * WYLDTUBE_THUMB_HEIGHT / height;
            const int y1 = std::max(y0 + 1, (y + 1) * WYLDTUBE_THUMB_HEIGHT / height);
            std::memset(sums, 0, sizeof(sums));
            std::memset(counts, 0, sizeof(counts));
            std::fseek(file, static_cast<long>(y0) * WYLDTUBE_THUMB_WIDTH * 4, SEEK_SET);
            for (int sy = y0; sy < y1 && ok; ++sy) {
                ok = std::fread(row, 1, sizeof(row), file) == sizeof(row);
                for (int x = 0; x < out_w && ok; ++x) {
                    const int x0 = x * WYLDTUBE_THUMB_WIDTH / width;
                    const int x1 = std::max(x0 + 1, (x + 1) * WYLDTUBE_THUMB_WIDTH / width);
                    for (int sx = x0; sx < x1; ++sx) {
                        const u8* p = &row[sx * 4];
                        sums[x][0] += p[0];
                        sums[x][1] += p[1];
                        sums[x][2] += p[2];
                        ++counts[x];
                    }
                }
            }
            for (int x = 0; x < width && ok; ++x) {
                const int sx = std::min(x, out_w - 1);
                const u32 count = counts[sx] ? counts[sx] : 1;
                const u32 threshold = kDither[y & 3][x & 3];
                u32 channel[3];
                for (int c = 0; c < 3; ++c) {
                    const u32 value = (sums[sx][c] / count) * 15 * 16 / 255 + threshold;
                    channel[c] = std::min<u32>(15, value / 16);
                }
                out[static_cast<std::size_t>(y) * width + x] =
                    static_cast<u16>(channel[0] | channel[1] << 4 | channel[2] << 8 | 0xF << 12);
            }
        }
        std::fclose(file);
        if (!ok) out.clear();
        return ok;
    }

    // Copia una imagen RGBA4444 (src_w x src_h) escalada al rectángulo dado.
    void BlitScaled(tsl::gfx::Renderer* renderer, const u16* pixels, int src_w, int src_h,
                    s32 x, s32 y, s32 w, s32 h) {
        if (!pixels || src_w <= 0 || src_h <= 0 || w <= 0 || h <= 0) {
            return;
        }
        constexpr s32 kMaxWidth = 1280;
        static int column[kMaxWidth];
        const s32 width = w > kMaxWidth ? kMaxWidth : w;
        for (s32 i = 0; i < width; ++i) {
            column[i] = i * src_w / width;
        }
        for (s32 row = 0; row < h; ++row) {
            const s32 screen_y = y + row;
            if (screen_y < 0 || screen_y >= tsl::cfg::FramebufferHeight) {
                continue;
            }
            const u16* source = pixels + static_cast<std::size_t>(row * src_h / h) * src_w;
            for (s32 i = 0; i < width; ++i) {
                const s32 screen_x = x + i;
                if (screen_x >= 0 && screen_x < tsl::cfg::FramebufferWidth) {
                    renderer->setPixelRaw(screen_x, screen_y, source[column[i]]);
                }
            }
        }
    }

    // Como BlitScaled, pero con interpolación bilineal y tramado (dither) al
    // volver a 4 bits por canal: el vídeo se amplía o reduce sin escalones ni
    // bandas. Solo para el vídeo (las miniaturas no lo necesitan y cuesta más).
    void BlitSmooth(tsl::gfx::Renderer* renderer, const u16* pixels, int src_w, int src_h,
                    s32 x, s32 y, s32 w, s32 h) {
        if (!pixels || src_w <= 1 || src_h <= 1 || w <= 0 || h <= 0 || (w == src_w && h == src_h)) {
            BlitScaled(renderer, pixels, src_w, src_h, x, y, w, h);
            return;
        }
        static constexpr u8 kDither[4][4] = {
            {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        constexpr s32 kMaxWidth = 1280;
        static u16 col0[kMaxWidth];
        static u8 colf[kMaxWidth];
        const s32 width = w > kMaxWidth ? kMaxWidth : w;
        // Posición de cada columna en la fuente, en dieciseisavos de píxel.
        auto source_pos = [](s32 i, s32 dst, int src, int& index, int& frac) {
            int pos = static_cast<int>(((2LL * i + 1) * src * 16) / (2LL * dst)) - 8;
            if (pos < 0) pos = 0;
            index = pos >> 4;
            frac = pos & 15;
            if (index >= src - 1) {
                index = src - 2;
                frac = 16;
            }
        };
        for (s32 i = 0; i < width; ++i) {
            int index, frac;
            source_pos(i, width, src_w, index, frac);
            col0[i] = static_cast<u16>(index);
            colf[i] = static_cast<u8>(frac);
        }
        const s32 fb_w = tsl::cfg::FramebufferWidth;
        const s32 fb_h = tsl::cfg::FramebufferHeight;
        for (s32 row = 0; row < h; ++row) {
            const s32 screen_y = y + row;
            if (screen_y < 0 || screen_y >= fb_h) {
                continue;
            }
            int row0, fy;
            source_pos(row, h, src_h, row0, fy);
            const u16* top = pixels + static_cast<std::size_t>(row0) * src_w;
            const u16* bottom = top + src_w;
            const u8* dither = kDither[screen_y & 3];
            for (s32 i = 0; i < width; ++i) {
                const s32 screen_x = x + i;
                if (screen_x < 0 || screen_x >= fb_w) {
                    continue;
                }
                const int x0 = col0[i];
                const int fx = colf[i];
                const u32 a = top[x0], b = top[x0 + 1], c = bottom[x0], d = bottom[x0 + 1];
                const int threshold = dither[screen_x & 3] * 16;
                u16 out = 0xF000;
                for (int shift = 0; shift <= 8; shift += 4) {
                    const int up = static_cast<int>((a >> shift) & 0xF) * (16 - fx) +
                                   static_cast<int>((b >> shift) & 0xF) * fx;
                    const int down = static_cast<int>((c >> shift) & 0xF) * (16 - fx) +
                                     static_cast<int>((d >> shift) & 0xF) * fx;
                    const int value = up * (16 - fy) + down * fy;  // 0..3840
                    int level = (value + threshold) >> 8;
                    if (level > 15) level = 15;
                    out |= static_cast<u16>(level << shift);
                }
                renderer->setPixelRaw(screen_x, screen_y, out);
            }
        }
    }

    // ---------------------------------------------------------------------
    // Ajustes de la ventana de vídeo (overlay.txt)
    // ---------------------------------------------------------------------

    // Coordenadas de pantalla de 1280x720: las del táctil, que coinciden píxel
    // a píxel con la capa de Tesla (448x720, ampliada x1,5 a 672x1080).
    constexpr int kScreenW = 1280;
    constexpr int kScreenH = 720;
    constexpr int kLayerW = 448;
    constexpr int kPipMinWidth = 200;
    constexpr int kPipMaxWidth = 440;  // cabe en la capa con la sombra
    constexpr int kPipMargin = 16;

    struct PipSettings {
        int corner = 1;  // esquina elegida en el menú: 0 arriba izq., 1 arriba dcha., 2 abajo izq., 3 abajo dcha.
        int size = 1;    // tamaño elegido en el menú: 0 pequeña, 1 mediana, 2 grande
        int x = -1;      // posición libre (esquina superior izquierda); -1 = la de la esquina
        int y = -1;
        int width = 320;
        int stash = 0;   // 0 a la vista, -1 escondida a la izquierda, 1 a la derecha
    };

    const char* const kCornerNames[] = {"Arriba a la izquierda", "Arriba a la derecha",
                                        "Abajo a la izquierda", "Abajo a la derecha"};
    const char* const kSizeNames[] = {"Pequeña", "Mediana", "Grande"};
    constexpr int kPipWidths[] = {224, 320, 440};

    PipSettings g_pip_settings;
    bool g_fullscreen = false;    // lienzo a toda la pantalla (como la app de YouTube) en vez de la franja
    bool g_quality360 = true;     // vídeo de 360p (el Mini baja solo a 240p si le falta memoria)
    bool g_pip_wanted = false;
    bool g_open_settings = false;  // la rueda de la ventana: abrir los ajustes al salir de ella
    bool g_to_youtube = false;  // el botón de ampliar de la ventana: volver a YouTube
    bool g_hide_overlay = false;  // la ventana se cerró con su X: ocultar también el menú
    int g_layer_x = -1;           // posición de la capa ya aplicada (-1 = volver a aplicarla)

    int PipHeight(int width) { return width * 9 / 16; }
    // Proporción del último vídeo de la ventana (la ventana toma su forma).
    int g_pip_frame_w = 16;
    int g_pip_frame_h = 9;

    int Clamp(int value, int low, int high) {
        return value < low ? low : value > high ? high : value;
    }

    // Lleva la ventana a la esquina elegida en el menú.
    void PlaceAtCorner() {
        const int w = g_pip_settings.width;
        const int h = PipHeight(w);
        const bool right = g_pip_settings.corner == 1 || g_pip_settings.corner == 3;
        const bool bottom = g_pip_settings.corner >= 2;
        g_pip_settings.x = right ? kScreenW - w - kPipMargin : kPipMargin;
        g_pip_settings.y = bottom ? kScreenH - h - kPipMargin : kPipMargin;
        g_pip_settings.stash = 0;
    }

    // Que la ventana quede dentro de la pantalla.
    void ClampPipPosition() {
        const int w = g_pip_settings.width;
        const int h = PipHeight(w);
        g_pip_settings.x = Clamp(g_pip_settings.x, kPipMargin, kScreenW - w - kPipMargin);
        g_pip_settings.y = Clamp(g_pip_settings.y, kPipMargin, kScreenH - h - kPipMargin);
    }

    void LoadPipSettings() {
        std::string text;
        ReadFile(WYLDTUBE_OVERLAY_CONFIG_PATH, text, 1024);
        const std::string corner = FindValue(text, "corner");
        const std::string size = FindValue(text, "size");
        if (!corner.empty()) g_pip_settings.corner = std::atoi(corner.c_str()) & 3;
        if (!size.empty()) {
            const int value = std::atoi(size.c_str());
            g_pip_settings.size = value < 0 || value > 2 ? 1 : value;
        }
        g_fullscreen = FindValue(text, "fullscreen") == "1";
        g_quality360 = FindValue(text, "calidad") != "240";
        const std::string width = FindValue(text, "width");
        g_pip_settings.width = width.empty() ? kPipWidths[g_pip_settings.size] :
            Clamp(std::atoi(width.c_str()), kPipMinWidth, kPipMaxWidth);
        const std::string x = FindValue(text, "x");
        const std::string y = FindValue(text, "y");
        const std::string stash = FindValue(text, "stash");
        if (x.empty() || y.empty()) {
            PlaceAtCorner();  // ajustes de antes de la 1.5.0
        } else {
            g_pip_settings.x = std::atoi(x.c_str());
            g_pip_settings.y = std::atoi(y.c_str());
            const int side = std::atoi(stash.c_str());
            g_pip_settings.stash = side < 0 ? -1 : side > 0 ? 1 : 0;
            ClampPipPosition();
        }
    }

    void SavePipSettings() {
        char text[192];
        std::snprintf(text, sizeof(text),
                      "corner=%d\nsize=%d\nx=%d\ny=%d\nwidth=%d\nstash=%d\nfullscreen=%d\ncalidad=%d\n",
                      g_pip_settings.corner, g_pip_settings.size, g_pip_settings.x,
                      g_pip_settings.y, g_pip_settings.width, g_pip_settings.stash,
                      g_fullscreen ? 1 : 0, g_quality360 ? 360 : 240);
        WriteFileAtomic(WYLDTUBE_OVERLAY_CONFIG_PATH, text);
    }

    // Cambiar entre la franja y la pantalla completa. La capa cambia de tamaño
    // antes del siguiente fotograma, sin cerrar el overlay (volver a abrirlo
    // con envSetNextLoad tumbaba nx-ovlloader).
    void (*g_before_resize)() = nullptr;  // la pantalla de YouTube suelta sus imágenes

    constexpr u16 kFullCanvasW = 960;   // se amplía a toda la pantalla (x2 en 1080p)
    constexpr u16 kFullCanvasH = 540;

    // El lienzo grande solo se usa con la pantalla de YouTube delante; la
    // ventana flotante y los menús de ajustes van en la capa estrecha.
    void UpdateCanvas(bool youtube_on_top) {
        if (tsl::cfg::PendingFramebufferWidth != 0) return;
        const bool want_full = g_fullscreen && youtube_on_top;
        const u16 w = want_full ? kFullCanvasW : 448;
        const u16 h = want_full ? kFullCanvasH : 720;
        if (tsl::cfg::FramebufferWidth == w && tsl::cfg::FramebufferHeight == h) return;
        if (want_full && tsl::cfg::LastResizeFailed) {
            g_fullscreen = false;  // no hubo memoria: se queda en la franja
            SavePipSettings();
            return;
        }
        if (g_before_resize) g_before_resize();
        tsl::gfx::Renderer::setLayerPos(0, 0);
        g_layer_x = -1;
        tsl::cfg::PendingFramebufferWidth = w;
        tsl::cfg::PendingFramebufferHeight = h;
    }

    void SetFullscreen(bool full) {
        g_fullscreen = full;
        tsl::cfg::LastResizeFailed = false;
        SavePipSettings();
    }

    // ---------------------------------------------------------------------
    // Cliente del servicio de vídeo del Mini
    // ---------------------------------------------------------------------

    class FrameClient {
    public:
        ~FrameClient() { Disconnect(); std::free(m_pixels); }

        // Pide el fotograma más reciente. false si el Mini no responde.
        // want_video = false: solo el estado (posición, en pausa...); el Mini
        // no decodifica vídeo por esta petición (ventana escondida: batería).
        bool Update(bool want_video = true) {
            if (!m_pixels) {
                // aligned_alloc pide un tamaño múltiplo de la alineación.
                constexpr std::size_t kAlloc = (WYLDTUBE_MAX_FRAME_BYTES + 0xFFF) & ~std::size_t(0xFFF);
                m_pixels = static_cast<u16*>(std::aligned_alloc(0x1000, kAlloc));
                if (!m_pixels) {
                    return false;
                }
            }
            if (!m_connected) {
                const u64 now = armTicksToNs(armGetSystemTick());
                if (now < m_retry_at) {
                    return false;
                }
                m_retry_at = now + 1'000'000'000ULL;
                // Sin el Mini en marcha, sm no contesta a smGetService hasta que
                // el servicio vuelva a existir: el overlay se quedaría colgado.
                if (!MiniRunning()) {
                    return false;
                }
                Result rc = 0;
                tsl::hlp::doWithSmSession([this, &rc] {
                    rc = smGetService(&m_service, WYLDTUBE_SERVICE_NAME);
                });
                if (R_FAILED(rc)) {
                    return false;
                }
                m_connected = true;
            }
            WyldTubeFrameInfo info;
            const u64 last = want_video ? m_seq : (m_seq | WYLDTUBE_FRAME_INFO_ONLY);
            const Result rc = serviceDispatchInOut(&m_service, WYLDTUBE_IPC_GET_FRAME, last, info,
                .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                .buffers = {{m_pixels, WYLDTUBE_MAX_FRAME_BYTES}});
            if (R_FAILED(rc)) {
                Disconnect();
                return false;
            }
            m_info = info;
            if ((info.flags & WYLDTUBE_FRAME_FLAG_NEW) &&
                static_cast<u64>(info.width) * info.height * 2 > WYLDTUBE_MAX_FRAME_BYTES) {
                info.flags &= ~WYLDTUBE_FRAME_FLAG_NEW;  // no cabe: no puede ser (Mini de otra versión)
                m_info = info;
            }
            if (info.flags & WYLDTUBE_FRAME_FLAG_NEW) {
                m_seq = info.seq;
                m_width = static_cast<int>(info.width);
                m_height = static_cast<int>(info.height);
            } else if (info.seq == 0) {
                m_seq = 0;
                m_width = m_height = 0;  // otro vídeo: aún sin imagen
            }
            return true;
        }

        void Disconnect() {
            if (m_connected) {
                serviceClose(&m_service);
                m_connected = false;
            }
        }

        const WyldTubeFrameInfo& Info() const { return m_info; }
        // Suelta el búfer del fotograma (se vuelve a pedir en el siguiente Update).
        void ReleaseBuffer() {
            std::free(m_pixels);
            m_pixels = nullptr;
            m_width = 0;
            m_height = 0;
            m_seq = 0;  // que el Mini vuelva a mandar el fotograma (en pausa no llega otro)
        }
        bool HasFrame() const { return m_pixels != nullptr && m_width > 0 && m_height > 0; }
        const u16* Pixels() const { return m_pixels; }
        int Width() const { return m_width; }
        int Height() const { return m_height; }

    private:
        Service m_service = {};
        bool m_connected = false;
        u64 m_retry_at = 0;
        u16* m_pixels = nullptr;
        u64 m_seq = 0;
        int m_width = 0;
        int m_height = 0;
        WyldTubeFrameInfo m_info = {};
    };

    // Un solo cliente para todo el overlay: el búfer del fotograma (452 KB)
    // se pide una vez y lo comparten la pantalla de YouTube y
    // la ventana flotante, que están abiertas a la vez.
    FrameClient& SharedFrames() {
        static FrameClient frames;
        return frames;
    }
}

// -------------------------------------------------------------------------
// Ventana de vídeo (PiP), como la de YouTube en Android:
// - Toca la ventana: salen los controles (pausa, -10 s, +10 s, ampliar y
//   cerrar), que se ocultan solos a los 3 s.
// - Arrástrala: se mueve y se queda donde la sueltas.
//   Llévala a la X de abajo para cerrarla, o fuera de la pantalla por un lado
//   para esconderla (queda una pestaña; tócala para sacarla).
// - Tócala dos veces o pellízcala: cambia de tamaño.
// En este modo los botones son del juego (el táctil le llega también a él).
// -------------------------------------------------------------------------

namespace {
    constexpr u64 kMsNs = 1'000'000ULL;
    constexpr u64 kControlsTimeoutNs = 3000 * kMsNs;
    constexpr u64 kDoubleTapNs = 320 * kMsNs;
    constexpr u64 kAnimationNs = 220 * kMsNs;
    constexpr u64 kHintNs = 5000 * kMsNs;
    constexpr int kDragSlop = 10;
    constexpr int kCornerRadius = 12;
    constexpr int kStashVisible = 28;
    constexpr int kDismissX = kScreenW / 2;
    constexpr int kDismissY = kScreenH - 64;
    constexpr int kDismissRadius = 30;
    constexpr int kDismissReach = 90;

    const tsl::Color kWhite(0xF, 0xF, 0xF, 0xF);

    u64 NowNs() { return armTicksToNs(armGetSystemTick()); }

    // --- Dibujo (coordenadas de la capa) -------------------------------------

    // Cuánto se mete el borde de un rectángulo redondeado en la fila dy
    // (0 = la primera fila) por la curva de la esquina.
    int CornerInset(int dy, int h, int radius) {
        int from_edge = dy < radius ? radius - dy : dy >= h - radius ? dy - (h - radius - 1) : 0;
        if (from_edge <= 0) {
            return 0;
        }
        const float inside = std::sqrt(static_cast<float>(radius * radius -
                                                          (from_edge - 0.5f) * (from_edge - 0.5f)));
        return radius - static_cast<int>(inside + 0.5f);
    }

    void FillRoundRect(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h, int radius,
                       tsl::Color color) {
        for (s32 dy = 0; dy < h; ++dy) {
            const int inset = CornerInset(dy, h, radius);
            r->drawRect(x + inset, y + dy, w - 2 * inset, 1, color);
        }
    }

    // Tras pintar el vídeo encima: deja las esquinas con el color de la sombra.
    void MaskCorners(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h, int radius, u16 outside) {
        for (s32 dy = 0; dy < h; ++dy) {
            const int inset = CornerInset(dy, h, radius);
            for (int i = 0; i < inset; ++i) {
                const s32 py = y + dy;
                const s32 left = x + i;
                const s32 right = x + w - 1 - i;
                if (py < 0 || py >= tsl::cfg::FramebufferHeight) continue;
                if (left >= 0 && left < tsl::cfg::FramebufferWidth) r->setPixelRaw(left, py, outside);
                if (right >= 0 && right < tsl::cfg::FramebufferWidth) r->setPixelRaw(right, py, outside);
            }
        }
    }

    // Sombra suave alrededor de la ventana: un anillo de 5 píxeles por fuera.
    void DrawShadow(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
        constexpr int kSpread = 5;
        const tsl::Color color = r->a(tsl::Color(0, 0, 0, 0x4));
        const s32 ox = x - kSpread;
        const s32 oy = y - kSpread + 2;
        const s32 ow = w + 2 * kSpread;
        const s32 oh = h + 2 * kSpread;
        for (s32 dy = 0; dy < oh; ++dy) {
            const int inset = CornerInset(dy, oh, kCornerRadius + kSpread);
            const s32 row = oy + dy;
            if (row < y || row >= y + h) {
                r->drawRect(ox + inset, row, ow - 2 * inset, 1, color);
            } else {
                r->drawRect(ox + inset, row, x - (ox + inset), 1, color);
                r->drawRect(x + w, row, ox + ow - inset - (x + w), 1, color);
            }
        }
    }

    void FillCircle(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 radius, tsl::Color color) {
        for (s32 dy = -radius; dy <= radius; ++dy) {
            const s32 half = static_cast<s32>(std::sqrt(static_cast<float>(radius * radius - dy * dy)));
            r->drawRect(cx - half, cy + dy, 2 * half + 1, 1, color);
        }
    }

    // Triángulo de ancho size que apunta a la derecha (dir 1) o a la izquierda (-1).
    void FillTriangle(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, int dir, tsl::Color color) {
        const s32 half_h = size * 58 / 100;
        if (half_h <= 0) return;
        for (s32 dy = -half_h; dy <= half_h; ++dy) {
            const s32 length = size * (half_h - std::abs(dy)) / half_h;
            if (dir > 0) {
                r->drawRect(cx - size / 2, cy + dy, length, 1, color);
            } else {
                r->drawRect(cx + size / 2 - length, cy + dy, length, 1, color);
            }
        }
    }

    void DrawThickLine(tsl::gfx::Renderer* r, s32 x0, s32 y0, s32 x1, s32 y1, s32 thickness,
                       tsl::Color color) {
        const s32 dx = x1 - x0;
        const s32 dy = y1 - y0;
        const s32 steps = std::max(std::abs(dx), std::abs(dy));
        for (s32 i = 0; i <= steps; ++i) {
            const s32 px = x0 + (steps ? dx * i / steps : 0);
            const s32 py = y0 + (steps ? dy * i / steps : 0);
            r->drawRect(px - thickness / 2, py - thickness / 2, thickness, thickness, color);
        }
    }

    void DrawPlayIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, tsl::Color color) {
        FillTriangle(r, cx + size / 10, cy, size, 1, color);
    }

    void DrawPauseIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, tsl::Color color) {
        const s32 bar = std::max<s32>(3, size / 3);
        r->drawRect(cx - bar - bar / 3, cy - size / 2, bar, size, color);
        r->drawRect(cx + bar / 3, cy - size / 2, bar, size, color);
    }

    // Doble triángulo (retroceder o avanzar) con el "10" debajo.
    void DrawSkipIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, int dir, tsl::Color color,
                      const char* label = "10") {
        const s32 half = size / 2;
        FillTriangle(r, cx - half / 2, cy - size / 6, half, dir, color);
        FillTriangle(r, cx + half / 2, cy - size / 6, half, dir, color);
        const u32 font = static_cast<u32>(std::max<s32>(11, size * 2 / 5));
        r->drawString(label, false, cx - static_cast<s32>(font) / 2 - 1, cy + size / 2 + 2, font,
                      color);
    }

    void DrawCloseIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, tsl::Color color) {
        const s32 half = size / 2;
        DrawThickLine(r, cx - half, cy - half, cx + half, cy + half, 3, color);
        DrawThickLine(r, cx - half, cy + half, cx + half, cy - half, 3, color);
    }

    // Cuatro esquinas, como el icono de pantalla completa.
    void DrawExpandIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 size, tsl::Color color) {
        const s32 half = size / 2;
        const s32 arm = size * 2 / 5;
        const s32 t = 3;
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                const s32 corner_x = cx + sx * half;
                const s32 corner_y = cy + sy * half;
                r->drawRect(sx < 0 ? corner_x : corner_x - arm, sy < 0 ? corner_y : corner_y - t + 1,
                            arm, t, color);
                r->drawRect(sx < 0 ? corner_x : corner_x - t + 1, sy < 0 ? corner_y : corner_y - arm,
                            t, arm, color);
            }
        }
    }

    // Rueda dentada (ajustes), como la de la cabecera de YouTube.
    void DrawSettingsIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color, tsl::Color hole) {
        for (int i = 0; i < 8; ++i) {
            const float angle = i * 0.785398f;
            const s32 px = cx + static_cast<s32>(std::cos(angle) * 9.5f);
            const s32 py = cy + static_cast<s32>(std::sin(angle) * 9.5f);
            r->drawRect(px - 2, py - 2, 5, 5, color);
        }
        FillCircle(r, cx, cy, 8, color);
        FillCircle(r, cx, cy, 3, hole);
    }

    // Ocho puntos en círculo, con uno brillante que gira.
    void DrawSpinner(tsl::gfx::Renderer* r, s32 cx, s32 cy, s32 radius) {
        const int phase = static_cast<int>((NowNs() / (90 * kMsNs)) % 8);
        for (int i = 0; i < 8; ++i) {
            const float angle = i * 0.785398f;
            const s32 px = cx + static_cast<s32>(std::cos(angle) * radius);
            const s32 py = cy + static_cast<s32>(std::sin(angle) * radius);
            const int age = (phase - i + 8) % 8;
            const u8 alpha = static_cast<u8>(age == 0 ? 0xF : age < 3 ? 0xA - age * 2 : 0x4);
            FillCircle(r, px, py, std::max<s32>(2, radius / 5), tsl::Color(0xF, 0xF, 0xF, alpha));
        }
    }
}

// Que los toques sobre la ventana flotante no lleguen al juego: mientras la
// ventana está a la vista, el táctil del juego se corta (hid:sys
// EnableAppletToGetTouchScreen, FW 14.0.0+). Escondida en el borde o cerrada,
// el juego lo recupera. No se puede cortar solo encima de la ventana: el
// sistema descarta un toque que empezó con el táctil cortado aunque se
// devuelva a mitad (probado en la consola). Los botones nunca se tocan.
namespace touch_shield {
    // Táctil del juego: cortado mientras OverTube está a la vista (sus
    // pantallas, los ajustes, la tarjeta y la ventana flotante sin esconder),
    // para que tocar el overlay no toque también el juego de debajo.
    bool g_blocked = false;     // táctil del juego cortado ahora
    u64 g_pid = 0;              // juego al que se le cortó
    u64 g_next_check = 0;
    bool g_pip_in_view = true;  // la ventana flotante no está escondida (lo pone ella)

    void SetGameTouch(u64 pid, bool enable) {
        if (pid == 0) return;
        const struct {
            u8 permit_input;
            u64 applet_resource_user_id;
        } in = {static_cast<u8>(enable ? 1 : 0), pid};
        serviceDispatchIn(hidsysGetServiceSession(), 507, in);
    }

    u64 GamePid() {
        u64 pid = 0;
        if (R_FAILED(pmdmntGetApplicationProcessId(&pid))) return 0;
        return pid;
    }

    void Restore() {
        if (g_blocked) SetGameTouch(g_pid, true);
        g_blocked = false;
        g_pid = 0;
    }

    // Cortar o devolver. Si el juego cambia (otro pid), se vuelve a aplicar.
    void Apply(bool block, u64 now_ns) {
        if (hosversionBefore(14, 0, 0)) return;  // EnableAppletToGetTouchScreen es del 14.0.0
        if (!block) {
            Restore();
            return;
        }
        if (g_blocked && now_ns < g_next_check) return;
        g_next_check = now_ns + 1'000'000'000ULL;
        const u64 pid = GamePid();
        if (g_blocked && pid == g_pid) return;
        Restore();
        if (pid == 0) return;
        SetGameTouch(pid, false);
        g_pid = pid;
        g_blocked = true;
    }

    // Cada fotograma con el overlay a la vista (tsl::cfg::FrameHook). Al
    // ocultarse o cerrarse, Restore (onHide / exitServices).
    void Frame() {
        Apply(tsl::cfg::Passthrough ? g_pip_in_view : true, NowNs());
    }
}

class PipGui;

class PipElement : public tsl::elm::Element {
public:
    explicit PipElement(PipGui* gui) : m_gui(gui) {}
    void draw(tsl::gfx::Renderer* renderer) override;
    void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
        this->setBoundaries(parentX, parentY, parentWidth, parentHeight);
    }

private:
    PipGui* m_gui;
};

class PipGui : public tsl::Gui {
public:
    PipGui() {
        m_shown_at = NowNs();
        m_w = g_pip_settings.width;
        m_x = static_cast<float>(StashedX(g_pip_settings.stash));
        m_y = static_cast<float>(g_pip_settings.y);
    }

    ~PipGui() override {
        tsl::cfg::Passthrough = false;
        tsl::gfx::Renderer::setLayerPos(0, 0);
        g_layer_x = -1;
    }

    tsl::elm::Element* createUI() override {
        EnterPassthrough();
        return new PipElement(this);
    }

    // Al volver a mostrarse (p. ej. tras el modo reposo), soltar otra vez los
    // botones y recolocar la capa.
    static void EnterPassthrough() {
        tsl::cfg::TouchEdgeCount = 0;  // los toques de antes eran del menú
        tsl::cfg::Passthrough = true;
        tsl::cfg::PassthroughExit = false;
        tsl::hlp::requestForeground(false);
        g_layer_x = -1;
        touch_shield::g_pip_in_view = g_pip_settings.stash == 0;
    }

    void update() override {
        UpdateCanvas(false);
        // Escondida en un borde no se ve el vídeo: solo el estado (ahorra batería).
        m_frames.Update(g_pip_settings.stash == 0 || m_dragging);
        const u64 now = NowNs();
        if (now >= m_next_state) {
            m_next_state = now + 1'000'000'000ULL;
            const MiniState state = ReadState();
            m_state_name = state.state;
            m_error = state.error;
            m_state_position_ms = state.position_ms;
            m_state_read_at = now;
            if (state.thumb != m_thumb_id) {
                m_thumb_id = state.thumb;
                if (m_thumb_id.empty() || !LoadThumbnail(160, 90, m_thumb)) {
                    m_thumb.clear();
                }
            }
        }
        if (!m_touching) FollowVideoShape();
        HandleTouch(now);
        Animate(now);
        if (m_controls && now > m_controls_until && !m_touching) {
            m_controls = false;
        }
        PlaceLayer();
        // Táctil del juego: cortado con la ventana a la vista, suyo si está escondida.
        touch_shield::g_pip_in_view = g_pip_settings.stash == 0;
    }

    bool handleInput(u64, u64, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        return true;  // en este modo los botones son del juego
    }

    void Draw(tsl::gfx::Renderer* renderer);

private:
    // Forma de la ventana: la del vídeo. m_w es el tamaño elegido (el ancho
    // en los vídeos horizontales, el alto en los verticales, como los Shorts),
    // así que un Short sale en una ventana alta y estrecha, sin franjas.
    static bool Portrait() { return g_pip_frame_h > g_pip_frame_w; }
    // Más estrecho que 16:9 (p. ej. 4:3): mismo alto que la ventana 16:9 y menos
    // ancho, para que no salgan franjas a los lados. Más ancho (21:9): mismo
    // ancho y menos alto.
    static bool Narrower() { return g_pip_frame_w * 9 < g_pip_frame_h * 16; }
    static int WFor(int size) {
        if (Portrait()) return std::max(48, size * g_pip_frame_w / g_pip_frame_h);
        if (Narrower()) return std::max(48, PipHeight(size) * g_pip_frame_w / g_pip_frame_h);
        return size;
    }
    static int HFor(int size) {
        if (Portrait()) return std::min(size, kScreenH - 2 * kPipMargin);
        if (Narrower()) return PipHeight(size);
        return std::max(27, size * g_pip_frame_h / g_pip_frame_w);
    }
    int W() const { return WFor(m_w); }
    int H() const { return HFor(m_w); }

    // Cambia la forma si el vídeo es de otra proporción, sin moverla del centro.
    // Sin nada sonando vuelve a 16:9 (la miniatura es 16:9; si no, saldría estirada).
    void FollowVideoShape() {
        const uint32_t flags = m_frames.Info().flags;
        int fw = 16;
        int fh = 9;
        if (flags & WYLDTUBE_FRAME_FLAG_ACTIVE) {
            if (!m_frames.HasFrame() || m_frames.Width() <= 0 || m_frames.Height() <= 0) return;
            fw = m_frames.Width();
            fh = m_frames.Height();
        } else if (flags & WYLDTUBE_FRAME_FLAG_LOADING) {
            return;  // el siguiente vídeo aún no tiene imagen: se queda como está
        }
        // Casi 16:9 (426x240 no es exacto): se deja en 16:9.
        const int diff = fw * 9 - fh * 16;
        if (diff <= fh * 16 * 3 / 100 && -diff <= fh * 16 * 3 / 100) {
            fw = 16;
            fh = 9;
        }
        if (fw * g_pip_frame_h == fh * g_pip_frame_w) return;
        const float cx = m_x + W() / 2.0f;
        const float cy = m_y + H() / 2.0f;
        g_pip_frame_w = fw;
        g_pip_frame_h = fh;
        if (g_pip_settings.stash != 0) {
            m_x = static_cast<float>(StashedX(g_pip_settings.stash));
        } else {
            m_x = static_cast<float>(Clamp(static_cast<int>(cx - W() / 2.0f), kPipMargin,
                                           kScreenW - W() - kPipMargin));
            g_pip_settings.x = static_cast<int>(m_x);
        }
        m_y = static_cast<float>(Clamp(static_cast<int>(cy - H() / 2.0f), kPipMargin,
                                       kScreenH - H() - kPipMargin));
        g_pip_settings.y = static_cast<int>(m_y);
        m_anim = false;
    }

    // Posición x de la ventana según esté a la vista o escondida.
    int StashedX(int stash) const {
        if (stash < 0) return -W() + kStashVisible;
        if (stash > 0) return kScreenW - kStashVisible;
        return g_pip_settings.x;
    }

    // La capa (448 de ancho) sigue a la ventana; solo se mueve en horizontal.
    void PlaceLayer() {
        if (tsl::cfg::FramebufferWidth == kFullCanvasW) {
            // La capa cubre toda la pantalla (un instante, al cambiar de tamaño):
            // la ventana se dibuja donde esté. Antes se miraba g_fullscreen, que
            // es el ajuste de la pantalla de YouTube: con él puesto, la capa de la
            // ventana (448 de ancho) se quedaba quieta y la ventana se cortaba.
            if (g_layer_x != 0) {
                g_layer_x = 0;
                tsl::gfx::Renderer::setLayerPos(0, 0);
            }
            return;
        }
        const int layer_x = Clamp(static_cast<int>(m_x) + W() / 2 - kLayerW / 2, 0,
                                  kScreenW - kLayerW);
        if (layer_x != g_layer_x) {
            g_layer_x = layer_x;
            tsl::gfx::Renderer::setLayerPos(static_cast<u16>(layer_x * 3 / 2), 0);
        }
    }

    bool Contains(int tx, int ty) const {
        const int x = static_cast<int>(m_x);
        const int y = static_cast<int>(m_y);
        int left = x;
        int right = x + W();
        if (g_pip_settings.stash < 0) left = 0;
        if (g_pip_settings.stash > 0) right = kScreenW;
        return tx >= left - 6 && tx < right + 6 && ty >= y - 6 && ty < y + H() + 6;
    }

    void StartAnimation(float to_x, float to_y, int to_w) {
        m_anim = true;
        m_anim_start = NowNs();
        m_from_x = m_x;
        m_from_y = m_y;
        m_from_w = m_w;
        m_to_x = to_x;
        m_to_y = to_y;
        m_to_w = to_w;
    }

    void Animate(u64 now) {
        if (!m_anim) return;
        float t = static_cast<float>(now - m_anim_start) / static_cast<float>(kAnimationNs);
        if (t >= 1.0f) {
            t = 1.0f;
            m_anim = false;
        }
        const float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        m_x = m_from_x + (m_to_x - m_from_x) * ease;
        m_y = m_from_y + (m_to_y - m_from_y) * ease;
        m_w = m_from_w + static_cast<int>((m_to_w - m_from_w) * ease);
    }

    bool NearDismiss() const {
        const float cx = m_x + W() / 2.0f;
        const float cy = m_y + H() / 2.0f;
        const float dx = cx - kDismissX;
        const float dy = cy - kDismissY;
        return dx * dx + dy * dy < static_cast<float>(kDismissReach * kDismissReach);
    }

    // Un dedo nuevo sobre la ventana: empieza un gesto.
    void BeginTouch(int tx, int ty) {
        if (!Contains(tx, ty)) {
            return;  // el toque es para el juego
        }
        m_touching = true;
        m_dragging = false;
        m_pinching = false;
        m_anim = false;
        m_start_tx = tx;
        m_start_ty = ty;
        m_start_x = m_x;
        m_start_y = m_y;
    }

    void EndTouch(u64 now) {
        if (!m_touching) {
            return;
        }
        m_touching = false;
        if (m_dragging) {
            EndDrag();
        } else {
            Tap(m_start_tx, m_start_ty, now);
        }
        m_pinching = false;
        m_dragging = false;
    }

    void HandleTouch(u64 now) {
        // Primero los toques que empezaron o acabaron desde la última vuelta
        // (también los muy cortos, que no llegan a verse en el estado).
        for (std::size_t i = 0; i < tsl::cfg::TouchEdgeCount; ++i) {
            const tsl::cfg::TouchEdge& edge = tsl::cfg::TouchEdges[i];
            if (edge.down) {
                BeginTouch(edge.x, edge.y);
            } else {
                EndTouch(now);
            }
        }
        tsl::cfg::TouchEdgeCount = 0;

        const HidTouchScreenState& touch = tsl::cfg::PassthroughTouch;
        if (!m_touching || touch.count <= 0) {
            return;
        }
        const int tx = static_cast<int>(touch.touches[0].x);
        const int ty = static_cast<int>(touch.touches[0].y);
        if (touch.count >= 2) {
            const float dx = static_cast<float>(touch.touches[1].x) - tx;
            const float dy = static_cast<float>(touch.touches[1].y) - ty;
            const float distance = std::sqrt(dx * dx + dy * dy);
            if (!m_pinching) {
                m_pinching = true;
                m_dragging = true;  // ya no es un toque
                m_controls = false;
                m_pinch_start = distance > 1.0f ? distance : 1.0f;
                m_pinch_w = m_w;
                m_pinch_cx = m_x + W() / 2.0f;
                m_pinch_cy = m_y + H() / 2.0f;
            } else {
                m_w = Clamp(static_cast<int>(m_pinch_w * distance / m_pinch_start),
                            kPipMinWidth, kPipMaxWidth);
                m_x = m_pinch_cx - W() / 2.0f;
                m_y = m_pinch_cy - H() / 2.0f;
            }
        } else if (!m_pinching) {
            const int dx = tx - m_start_tx;
            const int dy = ty - m_start_ty;
            if (!m_dragging && (std::abs(dx) > kDragSlop || std::abs(dy) > kDragSlop)) {
                m_dragging = true;
                m_controls = false;
                g_pip_settings.stash = 0;  // al arrastrarla deja de estar escondida
            }
            if (m_dragging) {
                m_x = m_start_x + dx;
                m_y = static_cast<float>(Clamp(static_cast<int>(m_start_y) + dy, -H() / 2,
                                               kScreenH - H() / 2));
            }
        }
    }

    void EndDrag() {
        if (!m_pinching && NearDismiss()) {
            Close();
            return;
        }
        const int h = H();
        const float cx = m_x + W() / 2.0f;
        int target_x;
        if (!m_pinching && cx < 40) {
            g_pip_settings.stash = -1;
            g_pip_settings.x = kPipMargin;
            target_x = -W() + kStashVisible;
        } else if (!m_pinching && cx > kScreenW - 40) {
            g_pip_settings.stash = 1;
            g_pip_settings.x = kScreenW - W() - kPipMargin;
            target_x = kScreenW - kStashVisible;
        } else {
            // Se queda donde se suelta (dentro de la pantalla), sin imán.
            g_pip_settings.stash = 0;
            target_x = Clamp(static_cast<int>(m_x), kPipMargin, kScreenW - W() - kPipMargin);
            g_pip_settings.x = target_x;
        }
        const int target_y = Clamp(static_cast<int>(m_y), kPipMargin, kScreenH - h - kPipMargin);
        g_pip_settings.y = target_y;
        g_pip_settings.width = m_w;
        SavePipSettings();
        StartAnimation(static_cast<float>(target_x), static_cast<float>(target_y), m_w);
    }

    void Tap(int tx, int ty, u64 now) {
        if (g_pip_settings.stash != 0) {
            // Sacarla de su escondite.
            g_pip_settings.stash = 0;
            SavePipSettings();
            StartAnimation(static_cast<float>(g_pip_settings.x), m_y, m_w);
            m_last_tap = 0;
            return;
        }
        const bool double_tap = m_last_tap != 0 && now - m_last_tap < kDoubleTapNs &&
                                std::abs(tx - m_last_tap_x) < 40 && std::abs(ty - m_last_tap_y) < 40;
        if (double_tap) {
            ToggleSize();
            m_last_tap = 0;
            m_controls = false;
            return;
        }
        m_last_tap = now;
        m_last_tap_x = tx;
        m_last_tap_y = ty;
        if (m_controls && PressButton(tx - static_cast<int>(m_x), ty - static_cast<int>(m_y))) {
            m_controls_until = now + kControlsTimeoutNs;
            m_last_tap = 0;  // un botón no cuenta para el doble toque
            return;
        }
        m_controls = !m_controls;
        m_controls_until = now + kControlsTimeoutNs;
    }

    // Doble toque: de pequeña a grande y al revés, sin moverse de su sitio.
    void ToggleSize() {
        const int to_w = m_w < (kPipMinWidth + kPipMaxWidth) / 2 ? kPipMaxWidth : 260;
        const int to_h = HFor(to_w);
        const int to_width = WFor(to_w);
        // Crece o encoge desde su centro, sin irse a un lado.
        const int to_x = Clamp(static_cast<int>(m_x + W() / 2.0f) - to_width / 2, kPipMargin,
                               kScreenW - to_width - kPipMargin);
        const int to_y = Clamp(static_cast<int>(m_y + H() / 2.0f) - to_h / 2, kPipMargin,
                               kScreenH - to_h - kPipMargin);
        g_pip_settings.width = to_w;
        g_pip_settings.x = to_x;
        g_pip_settings.y = to_y;
        SavePipSettings();
        StartAnimation(static_cast<float>(to_x), static_cast<float>(to_y), to_w);
    }

    // Botones de los controles (coordenadas dentro de la ventana).
    struct Button {
        int cx;
        int cy;
        int radius;
    };
    // En una ventana vertical los botones se reparten según el lado corto.
    int Short() const { return std::min(W(), H()); }
    Button PlayButton() const { return {W() / 2, H() / 2, Short() / 4}; }
    Button BackButton() const { return {W() / 5, H() / 2, Short() / 5}; }
    Button ForwardButton() const { return {W() * 4 / 5, H() / 2, Short() / 5}; }
    Button CloseButton() const { return {W() - 22, 22, 20}; }
    Button ExpandButton() const { return {22, 22, 20}; }
    // Junto a la X; si la ventana es muy estrecha (un Short pequeño), debajo.
    Button SettingsButton() const {
        return W() >= 150 ? Button{W() - 66, 22, 18} : Button{W() - 22, 64, 18};
    }

    static bool Hit(const Button& button, int x, int y) {
        const int dx = x - button.cx;
        const int dy = y - button.cy;
        const int reach = button.radius + 8;
        return dx * dx + dy * dy <= reach * reach;
    }

    bool PressButton(int x, int y) {
        if (Hit(CloseButton(), x, y)) {
            Close();
        } else if (Hit(ExpandButton(), x, y)) {
            // A la pantalla de YouTube (los ajustes ya tienen su rueda).
            g_to_youtube = true;
            tsl::cfg::PassthroughExit = true;
        } else if (Hit(SettingsButton(), x, y)) {
            // Sale de la ventana y abre los ajustes (lo hace el menú de debajo).
            g_open_settings = true;
            tsl::cfg::PassthroughExit = true;
        } else if (!(m_frames.Info().flags & WYLDTUBE_FRAME_FLAG_ACTIVE)) {
            return false;  // sin vídeo esos botones no se ven
        } else if (Hit(PlayButton(), x, y)) {
            SendCommand("toggle");
            m_state_name = m_state_name == "playing" ? "paused" : "playing";
        } else if (Hit(BackButton(), x, y)) {
            SendCommand("seek -10");
        } else if (Hit(ForwardButton(), x, y)) {
            SendCommand("seek 10");
        } else {
            return false;
        }
        return true;
    }

    // Como la X del PiP de Android: para el vídeo y quita la ventana.
    void Close() {
        SendCommand("stop");
        g_pip_wanted = false;
        g_hide_overlay = true;
        tsl::cfg::PassthroughExit = true;
    }

    void DrawHint(tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w);

    FrameClient& m_frames = SharedFrames();
    u64 m_shown_at = 0;
    u64 m_next_state = 0;
    std::string m_state_name;
    std::string m_error;
    long long m_state_position_ms = 0;
    u64 m_state_read_at = 0;
    std::string m_thumb_id;
    std::vector<u16> m_thumb;

    // Geometría (pantalla de 1280x720).
    float m_x = 0;
    float m_y = 0;
    int m_w = 320;
    bool m_anim = false;
    u64 m_anim_start = 0;
    float m_from_x = 0, m_from_y = 0, m_to_x = 0, m_to_y = 0;
    int m_from_w = 0, m_to_w = 0;

    // Táctil.
    bool m_touching = false;
    bool m_dragging = false;
    bool m_pinching = false;
    int m_start_tx = 0, m_start_ty = 0;
    float m_start_x = 0, m_start_y = 0;
    float m_pinch_start = 1, m_pinch_cx = 0, m_pinch_cy = 0;
    int m_pinch_w = 0;
    u64 m_last_tap = 0;
    int m_last_tap_x = 0, m_last_tap_y = 0;

    bool m_controls = false;
    u64 m_controls_until = 0;
};

void PipGui::Draw(tsl::gfx::Renderer* renderer) {
    renderer->fillScreen(tsl::Color(0, 0, 0, 0));
    const s32 layer_x = g_layer_x < 0 ? 0 : g_layer_x;
    const s32 x = static_cast<s32>(m_x) - layer_x;  // en la capa
    const s32 y = static_cast<s32>(m_y);
    const s32 w = W();
    const s32 h = H();

    const WyldTubeFrameInfo& info = m_frames.Info();
    const bool connected = info.flags != 0 || m_frames.HasFrame() || info.duration_ms > 0;
    const bool active = info.flags & WYLDTUBE_FRAME_FLAG_ACTIVE;
    const bool loading = info.flags & WYLDTUBE_FRAME_FLAG_LOADING;
    const bool playing = info.flags & WYLDTUBE_FRAME_FLAG_PLAYING;

    // Mientras se arrastra: la X de abajo para cerrarla.
    if (m_dragging && !m_pinching) {
        const bool near = NearDismiss();
        const s32 radius = near ? kDismissRadius + 6 : kDismissRadius;
        FillCircle(renderer, kDismissX - layer_x, kDismissY, radius,
                   renderer->a(tsl::Color(0, 0, 0, near ? 0xD : 0x9)));
        DrawCloseIcon(renderer, kDismissX - layer_x, kDismissY, radius - 12, renderer->a(kWhite));
    }

    // Sombra (solo por fuera: dentro va el vídeo) y fondo.
    DrawShadow(renderer, x, y, w, h);
    const bool video_fills = m_frames.HasFrame() && active &&
                             m_frames.Height() * w / m_frames.Width() >= h - 1;
    if (!video_fills) {
        FillRoundRect(renderer, x, y, w, h, kCornerRadius, renderer->a(tsl::Color(0, 0, 0, 0xF)));
    }

    if (!active && !loading) {
        // Nada sonando.
        if (!m_thumb.empty()) {
            BlitSmooth(renderer, m_thumb.data(), 160, 90, x, y, w, h);
            renderer->drawRect(x, y, w, h, renderer->a(tsl::Color(0, 0, 0, 0x9)));
        }
        std::string label = connected || MiniRunning() ? "Nada sonando" : "OverTube Mini no responde";
        if (m_state_name == "error" && !m_error.empty()) {
            label = Shorten(m_error, w / 9);
        }
        renderer->drawString(label.c_str(), false, x + 14, y + h / 2 + 6, 16, renderer->a(kWhite));
    } else if (m_frames.HasFrame()) {
        // Ajustar conservando la proporción (los Shorts son verticales).
        int vw = w;
        int vh = m_frames.Height() * w / m_frames.Width();
        if (vh > h) {
            vh = h;
            vw = m_frames.Width() * h / m_frames.Height();
        }
        BlitSmooth(renderer, m_frames.Pixels(), m_frames.Width(), m_frames.Height(),
                   x + (w - vw) / 2, y + (h - vh) / 2, vw, vh);
    } else {
        if (!m_thumb.empty()) {
            BlitSmooth(renderer, m_thumb.data(), 160, 90, x, y, w, h);
        }
        if (loading || (info.flags & WYLDTUBE_FRAME_FLAG_HAS_VIDEO)) {
            FillCircle(renderer, x + w / 2, y + h / 2, h / 6 + 8,
                       renderer->a(tsl::Color(0, 0, 0, 0x8)));
            DrawSpinner(renderer, x + w / 2, y + h / 2, h / 6);
        } else {
            FillRoundRect(renderer, x + 8, y + h - 30, 92, 22, 8,
                          renderer->a(tsl::Color(0, 0, 0, 0xB)));
            renderer->drawString("Solo audio", false, x + 16, y + h - 14, 14, renderer->a(kWhite));
        }
    }

    // Progreso: una línea roja fina abajo, como en YouTube (entera en directo).
    if (active && (info.flags & WYLDTUBE_FRAME_FLAG_LIVE)) {
        renderer->drawRect(x, y + h - 3, w, 3, renderer->a(tsl::Color(0xF, 0x0, 0x0, 0xF)));
    } else if (active && info.duration_ms > 0) {
        long long filled = static_cast<long long>(w) * info.position_ms / info.duration_ms;
        filled = filled < 0 ? 0 : filled > w ? w : filled;
        renderer->drawRect(x, y + h - 3, w, 3, renderer->a(tsl::Color(0xF, 0xF, 0xF, 0x5)));
        renderer->drawRect(x, y + h - 3, static_cast<s32>(filled), 3,
                           renderer->a(tsl::Color(0xF, 0x0, 0x0, 0xF)));
    }

    if (m_controls && active) {
        renderer->drawRect(x, y, w, h, renderer->a(tsl::Color(0, 0, 0, 0x8)));
        const Button play = PlayButton();
        const Button back = BackButton();
        const Button forward = ForwardButton();
        const Button close = CloseButton();
        const Button expand = ExpandButton();
        const s32 icon = std::max<s32>(16, std::min(w, h) / 5);
        if (m_state_name == "playing" || (playing && m_state_name != "paused")) {
            DrawPauseIcon(renderer, x + play.cx, y + play.cy, icon + 6, renderer->a(kWhite));
        } else {
            DrawPlayIcon(renderer, x + play.cx, y + play.cy, icon + 6, renderer->a(kWhite));
        }
        DrawSkipIcon(renderer, x + back.cx, y + back.cy, icon, -1, renderer->a(kWhite));
        DrawSkipIcon(renderer, x + forward.cx, y + forward.cy, icon, 1, renderer->a(kWhite));
        DrawCloseIcon(renderer, x + close.cx, y + close.cy, 12, renderer->a(kWhite));
        DrawExpandIcon(renderer, x + expand.cx, y + expand.cy, 16, renderer->a(kWhite));
        const Button settings = SettingsButton();
        DrawSettingsIcon(renderer, x + settings.cx, y + settings.cy, renderer->a(kWhite),
                         renderer->a(tsl::Color(0, 0, 0, 0xF)));
        if ((info.flags & WYLDTUBE_FRAME_FLAG_LIVE) && w >= 200) {
            FillCircle(renderer, x + 17, y + h - 16, 4, renderer->a(tsl::Color(0xF, 0x0, 0x0, 0xF)));
            renderer->drawString("EN DIRECTO", false, x + 26, y + h - 12, 13,
                                 renderer->a(tsl::Color(0xE, 0xE, 0xE, 0xF)));
        } else if (info.duration_ms > 0 && w >= 260) {
            const std::string times = FormatTime(info.position_ms / 1000) + " / " +
                                      FormatTime(info.duration_ms / 1000);
            renderer->drawString(times.c_str(), false, x + 12, y + h - 12, 13,
                                 renderer->a(tsl::Color(0xE, 0xE, 0xE, 0xF)));
        }
    } else if (m_controls) {
        // Sin vídeo: solo cerrar, ampliar y los ajustes (no hay nada que pausar).
        renderer->drawRect(x, y, w, h, renderer->a(tsl::Color(0, 0, 0, 0x8)));
        const Button close = CloseButton();
        const Button expand = ExpandButton();
        const Button settings = SettingsButton();
        DrawCloseIcon(renderer, x + close.cx, y + close.cy, 12, renderer->a(kWhite));
        DrawExpandIcon(renderer, x + expand.cx, y + expand.cy, 16, renderer->a(kWhite));
        DrawSettingsIcon(renderer, x + settings.cx, y + settings.cy, renderer->a(kWhite),
                         renderer->a(tsl::Color(0, 0, 0, 0xF)));
    } else if (active && !playing && !loading && g_pip_settings.stash == 0) {
        // En pausa: un botón de reproducir pequeño en el centro.
        FillCircle(renderer, x + w / 2, y + h / 2, h / 7 + 6, renderer->a(tsl::Color(0, 0, 0, 0x9)));
        DrawPlayIcon(renderer, x + w / 2, y + h / 2, h / 7, renderer->a(kWhite));
    }

    // Escondida: la parte que asoma, oscurecida, con una flecha hacia dentro.
    if (g_pip_settings.stash != 0 && !m_dragging) {
        const s32 strip_x = g_pip_settings.stash < 0 ? x + w - kStashVisible : x;
        renderer->drawRect(strip_x, y, kStashVisible, h, renderer->a(tsl::Color(0, 0, 0, 0xA)));
        const s32 cx = strip_x + kStashVisible / 2;
        const s32 cy = y + h / 2;
        const int dir = g_pip_settings.stash < 0 ? 1 : -1;
        DrawThickLine(renderer, cx - dir * 4, cy - 9, cx + dir * 4, cy, 3, renderer->a(kWhite));
        DrawThickLine(renderer, cx + dir * 4, cy, cx - dir * 4, cy + 9, 3, renderer->a(kWhite));
    }

    // Esquinas redondeadas (con el color de la sombra que queda debajo).
    MaskCorners(renderer, x, y, w, h, kCornerRadius, 0x4000);

    DrawHint(renderer, x, y + h + 10 + 24 > kScreenH ? y - 34 : y + h + 10, w);
}

// Los primeros segundos, cómo se usa.
void PipGui::DrawHint(tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w) {
    if (NowNs() - m_shown_at > kHintNs || g_pip_settings.stash != 0) {
        return;
    }
    FillRoundRect(renderer, x, y, w, 24, 8, renderer->a(tsl::Color(0, 0, 0, 0xB)));
    renderer->drawString(w >= 300 ? "Toca la ventana: controles. Arrástrala para moverla." :
                                    "Toca: controles. Arrastra: mover.",
                         false, x + 8, y + 17, 13, renderer->a(tsl::Color(0xD, 0xD, 0xD, 0xF)));
}

void PipElement::draw(tsl::gfx::Renderer* renderer) {
    m_gui->Draw(renderer);
}

// -------------------------------------------------------------------------
// Menú
// -------------------------------------------------------------------------

// Inicio de sesión en YouTube con código (el Mini lo pide y espera; ver
// account.hpp del Mini): se escribe en youtube.com/activate desde el móvil.
// Aviso de beta y licencias (los textos completos van en
// /config/overtube/licencias). B vuelve a los ajustes.
class LicensesGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Aviso y licencias", "OverTube v" WYLDTUBE_MINI_VERSION);
        auto* list = new tsl::elm::List();
        list->addItem(new tsl::elm::CustomDrawer(
            [](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
                static const char* const kLines[] = {
                    "Beta no oficial: no tiene relación con",
                    "YouTube, Google ni Nintendo. Usa APIs",
                    "internas de YouTube que pueden cambiar",
                    "o dejar de funcionar.",
                    "",
                    "Si inicias sesión, mejor con una cuenta",
                    "secundaria: la sesión se guarda sin",
                    "cifrar en la SD.",
                    "",
                    "OverTube: AGPL-3.0, basado en NxTube",
                    "y TagNX. Usa libtesla (GPL-2.0+),",
                    "FFmpeg (GPL), FAAD2 (GPL-2.0+), libvpx,",
                    "opus, curl, mbedTLS, cJSON y stb.",
                    "",
                    "Code from FAAD2 is copyright (c)",
                    "Nero AG, www.nero.com",
                    "",
                    "Textos completos en la SD:",
                    "/config/overtube/licencias",
                };
                const auto color = r->a(tsl::style::color::ColorText);
                s32 line_y = y + 24;
                for (const char* line : kLines) {
                    if (*line) r->drawString(line, false, x + 4, line_y, 16, color);
                    line_y += *line ? 22 : 12;
                }
            }), 440);
        frame->setContent(list);
        return frame;
    }
};

class LoginGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Cuenta de YouTube", "Iniciar sesión");
        auto* list = new tsl::elm::List();
        list->addItem(new tsl::elm::CustomDrawer(
            [this](tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) { Draw(r, x, y, w); }), 420);
        frame->setContent(list);
        m_opened_at = armTicksToNs(armGetSystemTick());
        return frame;
    }

    void update() override {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now < m_next_poll) return;
        m_next_poll = now + 400'000'000ULL;
        std::string text;
        // Lo que quede de una vez anterior no vale: el Mini lo reescribe al empezar.
        if (ReadFile(WYLDTUBE_LOGIN_PATH, text, 1024) && now - m_opened_at > 700'000'000ULL) {
            m_login_state = FindValue(text, "state");
            m_code = FindValue(text, "code");
            m_url = FindValue(text, "url");
            m_error = yt::FontSafe(FindValue(text, "error"));
            const int expires = std::atoi(FindValue(text, "expires").c_str());
            if (m_login_state == "code" && m_code != m_shown_code) {
                m_shown_code = m_code;
                m_code_until = now + static_cast<u64>(expires) * 1'000'000'000ULL;
            }
        }
        if (m_login_state == "ok") {
            if (m_ok_at == 0) m_ok_at = now;
            if (now - m_ok_at > 2'500'000'000ULL) tsl::goBack();
        }
        if (!MiniRunning() && now - m_opened_at > 2'000'000'000ULL) {
            m_login_state = "error";
            m_error = "OverTube Mini no está en marcha";
        }
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        if (keysDown & HidNpadButton_B) {
            // Sin cancelar: el Mini sigue esperando el código hasta que
            // caduque, así que vale escribirlo después de salir de aquí.
            tsl::goBack();
            return true;
        }
        if ((keysDown & HidNpadButton_A) && m_login_state == "error") {
            SendCommand("login");  // otro código
            m_login_state.clear();
            m_opened_at = armTicksToNs(armGetSystemTick());
            return true;
        }
        return false;
    }

private:
    void Draw(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w) {
        const tsl::Color text = tsl::style::color::ColorText;
        const tsl::Color faint = tsl::style::color::ColorDescription;
        const tsl::Color accent = tsl::style::color::ColorHighlight;
        s32 line = y + 30;
        if (m_login_state == "ok") {
            r->drawString("¡Sesión iniciada!", false, x + 4, line, 24, r->a(accent));
            r->drawString("Ya tienes «Para ti» y «Suscripciones»", false, x + 4, line + 36, 16, r->a(text));
            r->drawString("en la pantalla de YouTube.", false, x + 4, line + 58, 16, r->a(text));
            return;
        }
        if (m_login_state == "error") {
            r->drawString("No se pudo iniciar sesión", false, x + 4, line, 20, r->a(text));
            r->drawString(Shorten(m_error, 40).c_str(), false, x + 4, line + 32, 15,
                          r->a(tsl::Color(0xF, 0x6, 0x6, 0xF)));
            r->drawString("A: pedir otro código    B: volver", false, x + 4, line + 70, 15, r->a(faint));
            return;
        }
        if (m_login_state != "code" || m_code.empty()) {
            r->drawString("Pidiendo un código a YouTube...", false, x + 4, line, 18, r->a(text));
            return;
        }
        r->drawString("1. En el móvil o el PC, abre:", false, x + 4, line, 16, r->a(text));
        r->drawString(m_url.c_str(), false, x + 20, line + 32, 22, r->a(accent));
        r->drawString("2. Inicia sesión y escribe este código:", false, x + 4, line + 76, 16, r->a(text));
        r->drawString(m_code.c_str(), false, x + 20, line + 126, 36, r->a(text));
        const u64 now = armTicksToNs(armGetSystemTick());
        const long long left = m_code_until > now ? static_cast<long long>((m_code_until - now) / 1'000'000'000ULL) : 0;
        char expires[48];
        std::snprintf(expires, sizeof(expires), "Caduca en %lld:%02lld", left / 60, left % 60);
        r->drawString(expires, false, x + 4, line + 172, 15, r->a(faint));
        r->drawString("Esta pantalla avanza sola al aceptar.", false, x + 4, line + 204, 15, r->a(faint));
        r->drawString("La sesión solo se usa para tus listas;", false, x + 4, line + 236, 14, r->a(faint));
        r->drawString("se guarda en la SD (config/overtube).", false, x + 4, line + 256, 14, r->a(faint));
        r->drawString("B: volver (el código sigue valiendo)", false, x + 4, line + 292, 15, r->a(faint));
        (void)w;
    }

    std::string m_login_state;
    std::string m_code;
    std::string m_shown_code;
    std::string m_url;
    std::string m_error;
    u64 m_code_until = 0;
    u64 m_next_poll = 0;
    u64 m_opened_at = 0;
    u64 m_ok_at = 0;
};

// ---------------------------------------------------------------------
// Ajustes rápidos: lo mismo que el menú de acceso rápido de la consola
// (mantener HOME), pero dentro de OverTube, que va fluido aunque el vídeo
// esté sonando. Reloj, batería, brillo, brillo automático, modo avión y
// apagar la pantalla. Sin "modo de espera": simular el botón de encendido
// con OverTube a la vista hizo fallar el menú HOME (qlaunch) y reiniciar la
// consola; para eso ya está el botón de encendido.
// ---------------------------------------------------------------------
namespace quick {
    bool g_lbl = false;
    bool g_psm = false;
    bool g_nifm = false;
    bool g_time = false;
    bool g_backlight_off = false;  // pantalla apagada desde aquí

    // Tesla cierra la sesión de sm al arrancar: sin abrirla, los servicios no se abren.
    void Open() {
        tsl::hlp::doWithSmSession([] {
            if (!g_lbl) g_lbl = R_SUCCEEDED(lblInitialize());
            if (!g_psm) g_psm = R_SUCCEEDED(psmInitialize());
            if (!g_nifm) g_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_Admin));
            if (!g_time) g_time = R_SUCCEEDED(timeInitialize());
        });
    }

    // La pantalla nunca se queda apagada al salir de aquí.
    void BacklightOn() {
        if (g_backlight_off && g_lbl) lblSwitchBacklightOn(0);
        g_backlight_off = false;
    }

    void Close() {
        BacklightOn();
        if (g_lbl) { lblSaveCurrentSetting(); lblExit(); g_lbl = false; }
        if (g_psm) { psmExit(); g_psm = false; }
        if (g_nifm) { nifmExit(); g_nifm = false; }
        if (g_time) { timeExit(); g_time = false; }
    }

    // Brillo en escalones de 0 a 10 (StepTrackBar), como el del sistema.
    u8 BrightnessStep() {
        float value = 0.5f;
        if (g_lbl) lblGetCurrentBrightnessSetting(&value);
        if (value < 0.f) value = 0.f;
        if (value > 1.f) value = 1.f;
        return static_cast<u8>(value * 10.f + 0.5f);
    }

    void SetBrightnessStep(u8 step) {
        if (!g_lbl) return;
        // El 0 del todo deja la pantalla casi negra: se deja un mínimo.
        float value = static_cast<float>(step) / 10.f;
        if (value < 0.02f) value = 0.02f;
        lblSetCurrentBrightnessSetting(value);
        lblApplyCurrentBrightnessSettingToBacklight();
    }

    bool AutoBrightness() {
        bool on = false;
        if (g_lbl) lblIsAutoBrightnessControlEnabled(&on);
        return on;
    }

    void SetAutoBrightness(bool on) {
        if (!g_lbl) return;
        if (on) lblEnableAutoBrightnessControl(); else lblDisableAutoBrightnessControl();
        lblSaveCurrentSetting();
    }

    bool AirplaneMode() {
        bool wireless = true;
        if (g_nifm) nifmIsWirelessCommunicationEnabled(&wireless);
        return !wireless;
    }

    bool SetAirplaneMode(bool on) {
        return g_nifm && R_SUCCEEDED(nifmSetWirelessCommunicationEnabled(!on));
    }

    void BacklightOff() {
        if (!g_lbl) return;
        if (R_SUCCEEDED(lblSwitchBacklightOff(0))) g_backlight_off = true;
    }

    // "14:05", o vacío si no se puede leer la hora.
    std::string Clock() {
        if (!g_time) return {};
        u64 now = 0;
        TimeCalendarTime cal = {};
        TimeCalendarAdditionalInfo info = {};
        if (R_FAILED(timeGetCurrentTime(TimeType_LocalSystemClock, &now)) ||
            R_FAILED(timeToCalendarTimeWithMyRule(now, &cal, &info))) {
            return {};
        }
        char text[8];
        std::snprintf(text, sizeof(text), "%02u:%02u", cal.hour, cal.minute);
        return text;
    }

    // "Batería 80 % · Cargando", o vacío.
    std::string Battery() {
        if (!g_psm) return {};
        u32 percent = 0;
        PsmChargerType charger = PsmChargerType_Unconnected;
        if (R_FAILED(psmGetBatteryChargePercentage(&percent))) return {};
        psmGetChargerType(&charger);
        char text[48];
        std::snprintf(text, sizeof(text), "Batería %u %%%s", static_cast<unsigned>(percent),
                      charger != PsmChargerType_Unconnected ? " · Cargando" : "");
        return text;
    }

    // "Conectado a internet" / "Sin conexión" / "Modo avión".
    std::string Network() {
        if (!g_nifm) return {};
        if (AirplaneMode()) return "Modo avión";
        NifmInternetConnectionType type;
        u32 strength = 0;
        NifmInternetConnectionStatus status;
        if (R_FAILED(nifmGetInternetConnectionStatus(&type, &strength, &status))) return "Sin conexión";
        if (status != NifmInternetConnectionStatus_Connected) return "Conectando…";
        return type == NifmInternetConnectionType_WiFi ? "Wi-Fi conectado" : "Conectado por cable";
    }
}

class QuickGui : public tsl::Gui {
public:
    QuickGui() { quick::Open(); }
    ~QuickGui() override { quick::Close(); }

    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Ajustes rápidos", "OverTube");
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CustomDrawer(
            [this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
                DrawStatus(renderer, x, y, w, h);
            }), 96);

        list->addItem(new tsl::elm::CategoryHeader("Brillo de la pantalla"));
        auto* bright = new tsl::elm::StepTrackBar("", 11);
        bright->setProgress(quick::BrightnessStep());
        bright->setValueChangedListener([](u8 step) { quick::SetBrightnessStep(step); });
        list->addItem(bright);

        m_auto_item = new tsl::elm::ListItem("Brillo automático", quick::AutoBrightness() ? "Sí" : "No");
        m_auto_item->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            const bool on = !quick::AutoBrightness();
            quick::SetAutoBrightness(on);
            m_auto_item->setValue(quick::AutoBrightness() ? "Sí" : "No");
            return true;
        });
        list->addItem(m_auto_item);

        list->addItem(new tsl::elm::CategoryHeader("Conexión"));
        m_air_item = new tsl::elm::ListItem("Modo avión", quick::AirplaneMode() ? "Sí" : "No");
        m_air_item->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            const bool want = !quick::AirplaneMode();
            if (!quick::SetAirplaneMode(want)) {
                m_air_item->setValue("No se pudo", true);
                return true;
            }
            m_air_item->setValue(quick::AirplaneMode() ? "Sí" : "No");
            return true;
        });
        list->addItem(m_air_item);
        list->addItem(new tsl::elm::CustomDrawer(
            [](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
                renderer->drawString("Sin Wi-Fi, el vídeo de OverTube se para.", false, x + 18, y + 22, 15,
                                     renderer->a(tsl::style::color::ColorDescription));
            }), 34);

        list->addItem(new tsl::elm::CategoryHeader("Pantalla"));
        auto* screen_item = new tsl::elm::ListItem("Apagar la pantalla");
        screen_item->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            quick::BacklightOff();  // cualquier botón o toque la vuelve a encender
            return true;
        });
        list->addItem(screen_item);


        frame->setContent(list);
        return frame;
    }

    void update() override {
        UpdateCanvas(false);
        g_open_settings = false;
        if (g_hide_overlay) {
            g_hide_overlay = false;
            tsl::Overlay::get()->hide();
            return;
        }
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - m_status_at > 1'000'000'000ULL) {
            m_status_at = now;
            m_clock = quick::Clock();
            m_battery = quick::Battery();
            m_network = quick::Network();
        }
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState& touch, HidAnalogStickState,
                     HidAnalogStickState) override {
        // Pantalla apagada: el primer botón o toque solo la enciende.
        if (quick::g_backlight_off) {
            if (keysDown || touch.x != 0 || touch.y != 0) quick::BacklightOn();
            return true;
        }
        return false;
    }

private:
    void DrawStatus(tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
        const tsl::Color text = tsl::style::color::ColorText;
        const tsl::Color faint = tsl::style::color::ColorDescription;
        renderer->drawString(m_clock.empty() ? "--:--" : m_clock.c_str(), false, x + 18, y + 46, 38,
                             renderer->a(text));
        renderer->drawString(m_battery.c_str(), false, x + 150, y + 30, 17, renderer->a(text));
        renderer->drawString(m_network.c_str(), false, x + 150, y + 58, 17, renderer->a(faint));
    }

    tsl::elm::ListItem* m_auto_item = nullptr;
    tsl::elm::ListItem* m_air_item = nullptr;
    u64 m_status_at = 0;
    std::string m_clock;
    std::string m_battery;
    std::string m_network;
};

// Fila de iconos de reproducción en los ajustes: volver a poner el último,
// -10 s, reproducir/pausa, +30 s y detener. Con la cruceta se elige (izquierda
// y derecha) y A lo pulsa; también con el táctil.
class ControlsRow : public tsl::elm::Element {
public:
    using Header = std::function<void(tsl::gfx::Renderer*, s32, s32, s32, s32)>;
    // header: lo que va encima de los iconos (la miniatura y el estado). Va en
    // el mismo elemento para que sea el primero con foco: así la lista nunca
    // se desplaza al abrirse (si no, Tesla la baja y lo de arriba se corta).
    explicit ControlsRow(std::function<bool()> is_playing, Header header = {}, u16 header_h = 0)
        : m_is_playing(std::move(is_playing)), m_header(std::move(header)), m_header_h(header_h) {}

    tsl::elm::Element* requestFocus(tsl::elm::Element*, tsl::FocusDirection) override { return this; }

    void layout(u16, u16, u16, u16) override {
        setBoundaries(getX(), getY(), getWidth(), m_header_h + kHeight);
    }

    bool onClick(u64 keys) override {
        if (!(keys & HidNpadButton_A)) return false;
        Fire(m_sel);
        return true;
    }

    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        if (keysDown & HidNpadButton_AnyLeft) { if (m_sel > 0) --m_sel; return true; }
        if (keysDown & HidNpadButton_AnyRight) { if (m_sel < kCount - 1) ++m_sel; return true; }
        return (keysHeld & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) != 0;
    }

    bool onTouch(tsl::elm::TouchEvent event, s32 x, s32 y, s32, s32, s32, s32) override {
        if (event == tsl::elm::TouchEvent::Touch) {
            m_touched = inBounds(x, y) && y >= getY() + m_header_h ? IndexAt(x) : -1;
        } else if (event == tsl::elm::TouchEvent::Release && m_touched >= 0) {
            const int index = m_touched;
            m_touched = -1;
            if (tsl::elm::Element::getInputMode() == tsl::InputMode::Touch) {
                m_sel = index;
                Fire(index);
                return true;
            }
        }
        return false;
    }

    void drawFocusBackground(tsl::gfx::Renderer*) override {}
    void drawHighlight(tsl::gfx::Renderer* renderer) override {
        const s32 cx = CenterX(m_sel);
        const s32 cy = getY() + m_header_h + 34;
        for (int r = 25; r <= 27; ++r) {
            renderer->drawCircle(cx, cy, r, false, renderer->a(tsl::style::color::ColorHighlight));
        }
    }

    void draw(tsl::gfx::Renderer* renderer) override {
        static const char* const kLabels[kCount] = {"Repetir", "-10 s", "", "+30 s", "Detener"};
        const tsl::Color white = renderer->a(tsl::Color(0xF, 0xF, 0xF, 0xF));
        const tsl::Color faint = renderer->a(tsl::style::color::ColorDescription);
        if (m_header) {
            renderer->enableScissoringInside(getX(), getY(), getWidth(), m_header_h);
            m_header(renderer, getX(), getY(), getWidth(), m_header_h);
            renderer->disableScissoring();
        }
        const bool playing = m_is_playing && m_is_playing();
        const s32 cy = getY() + m_header_h + 34;
        for (int i = 0; i < kCount; ++i) {
            const s32 cx = CenterX(i);
            const bool big = i == 2;
            FillCircle(renderer, cx, cy, big ? 24 : 21,
                       renderer->a(big ? tsl::Color(0xF, 0x1, 0x1, 0xF) : tsl::Color(0x3, 0x3, 0x3, 0xF)));
            switch (i) {
            case 0:  // flecha en círculo: volver a poner
                for (int a = 0; a < 28; ++a) {
                    const float ang = 0.6f + a * 0.19f;
                    renderer->drawRect(cx + static_cast<s32>(std::cos(ang) * 9.f) - 1,
                                       cy + static_cast<s32>(std::sin(ang) * 9.f) - 1, 3, 3, white);
                }
                FillTriangle(renderer, cx + 9, cy - 3, 9, 1, white);
                break;
            case 1: DrawSkipIcon(renderer, cx, cy - 4, 18, -1, white, "10"); break;
            case 2:
                if (playing) DrawPauseIcon(renderer, cx, cy, 20, white);
                else DrawPlayIcon(renderer, cx, cy, 20, white);
                break;
            case 3: DrawSkipIcon(renderer, cx, cy - 4, 18, 1, white, "30"); break;
            default: renderer->drawRect(cx - 8, cy - 8, 16, 16, white); break;
            }
            const char* label = i == 2 ? (playing ? "Pausar" : "Reproducir") : kLabels[i];
            const auto width = renderer->drawString(label, false, 0, 0, 13, tsl::style::color::ColorTransparent).first;
            renderer->drawString(label, false, cx - static_cast<s32>(width) / 2, getY() + m_header_h + 78, 13, faint);
        }
    }

private:
    static constexpr int kCount = 5;
    static constexpr u16 kHeight = 88;

    s32 CenterX(int i) { return getX() + getWidth() * (2 * i + 1) / (2 * kCount); }
    int IndexAt(s32 x) {
        int i = static_cast<int>((x - getX()) * kCount / std::max<s32>(1, getWidth()));
        return std::clamp(i, 0, kCount - 1);
    }
    static void Fire(int i) {
        static const char* const kCommands[kCount] = {"replay", "seek -10", "toggle", "seek 30", "stop"};
        SendCommand(kCommands[i]);
    }

    std::function<bool()> m_is_playing;
    Header m_header;
    u16 m_header_h = 0;
    int m_sel = 2;
    int m_touched = -1;
};

// Lo de la ventana de vídeo, en su propio menú.
class PipSettingsGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Ventana de vídeo", "Encima del juego");
        auto* list = new tsl::elm::List();

        auto* show = new tsl::elm::ListItem("Mostrar la ventana", "A");
        show->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            g_pip_wanted = true;
            tsl::changeTo<PipGui>();
            return true;
        });
        list->addItem(show);

        auto* corner = new tsl::elm::ListItem("Posición", kCornerNames[g_pip_settings.corner]);
        corner->setClickListener([corner](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            g_pip_settings.corner = (g_pip_settings.corner + 1) & 3;
            PlaceAtCorner();
            corner->setValue(kCornerNames[g_pip_settings.corner]);
            SavePipSettings();
            return true;
        });
        list->addItem(corner);

        auto* size = new tsl::elm::ListItem("Tamaño", kSizeNames[g_pip_settings.size]);
        size->setClickListener([size](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            g_pip_settings.size = (g_pip_settings.size + 1) % 3;
            g_pip_settings.width = kPipWidths[g_pip_settings.size];
            ClampPipPosition();
            size->setValue(kSizeNames[g_pip_settings.size]);
            SavePipSettings();
            return true;
        });
        list->addItem(size);

        // Calidad: 360p por defecto. El Mini reserva más memoria al arrancar y,
        // si el sistema no se la da o se agota, vuelve solo a 240p.
        auto* quality = new tsl::elm::ListItem("Calidad", g_quality360 ? "360p" : "240p");
        quality->setClickListener([quality](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            g_quality360 = !g_quality360;
            SendCommand(g_quality360 ? "calidad 360" : "calidad 240");
            quality->setValue(g_quality360 ? "360p" : "240p");
            SavePipSettings();
            return true;
        });
        list->addItem(quality);

        m_hide = new tsl::elm::ListItem("Quitar ventana", "A");
        m_hide->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            if (!g_pip_wanted) return true;
            g_pip_wanted = false;
            m_hide_wanted = false;
            m_hide->setValue("Quitada", true);
            return true;
        });
        list->addItem(m_hide);

        list->addItem(new tsl::elm::CategoryHeader("Pantalla de YouTube"));
        auto* full = new tsl::elm::ListItem("Pantalla completa", g_fullscreen ? "Sí" : "No");
        full->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            SetFullscreen(!g_fullscreen);
            g_to_youtube = true;  // a YouTube, para verla ya con el tamaño nuevo
            return true;
        });
        list->addItem(full);

        frame->setContent(list);
        return frame;
    }

    void update() override {
        UpdateCanvas(false);
        if (g_to_youtube) { tsl::goBack(); return; }
        // La rueda de la ventana abierta desde aquí: a los ajustes de OverTube
        // (están debajo), no a este submenú.
        if (g_open_settings) { tsl::goBack(); return; }
        if (g_hide_overlay) {
            g_hide_overlay = false;
            tsl::Overlay::get()->hide();
            return;
        }
        if (m_hide && g_pip_wanted != m_hide_wanted) {
            m_hide_wanted = g_pip_wanted;
            m_hide->setValue(g_pip_wanted ? "A" : "No hay", !g_pip_wanted);
        }
    }

private:
    tsl::elm::ListItem* m_hide = nullptr;
    bool m_hide_wanted = true;  // lo que enseña m_hide ahora (se pone en update)
};

// Ayuda, atajos, créditos y licencias.
// Versión nueva publicada en GitHub (la mira el Mini una vez al día), o "".
bool UpdateChecksOn() {
    std::string unused;
    return !ReadFile(WYLDTUBE_NO_UPDATE_CHECK_PATH, unused, 64);
}
std::string AvailableUpdate() {
    if (!UpdateChecksOn()) return "";
    std::string text;
    if (!ReadFile(WYLDTUBE_UPDATE_PATH, text, 256)) return "";
    return FindValue(text, "version");
}

class HelpGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Ayuda y créditos", "OverTube v" WYLDTUBE_MINI_VERSION);
        auto* list = new tsl::elm::List();
        list->addItem(new tsl::elm::CategoryHeader("Cómo se usa"));
        list->addItem(new tsl::elm::CustomDrawer(
            [](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
                const tsl::Color color = tsl::style::color::ColorDescription;
                renderer->drawString("En YouTube, pulsa HOME mientras suena un vídeo", false,
                                     x + 4, y + 20, 14, renderer->a(color));
                renderer->drawString("y seguirá aquí, también en tus juegos.", false, x + 4,
                                     y + 40, 14, renderer->a(color));
                renderer->drawString("Cada vídeo sigue donde lo dejaste.", false, x + 4,
                                     y + 60, 14, renderer->a(color));
                renderer->drawString("Cola: mantén pulsado un vídeo (o ZR).", false, x + 4,
                                     y + 80, 14, renderer->a(color));
                // Los combos de ahora (se cambian en Ultrahand: OverTube, Y).
                const std::string shortcuts = "Atajos: " + ComboGlyphs(tsl::cfg::directCombo) +
                    " OverTube   " + ComboGlyphs(tsl::cfg::cardCombo) + " tarjeta";
                renderer->drawString(shortcuts.c_str(), false, x + 4, y + 106, 15, renderer->a(color));
            }), 122);

        // Versiones nuevas: el Mini mira GitHub una vez al día (se puede quitar).
        list->addItem(new tsl::elm::CategoryHeader("Actualizaciones"));
        list->addItem(new tsl::elm::CustomDrawer(
            [](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
                const std::string update = AvailableUpdate();
                if (!update.empty()) {
                    const std::string line = "Hay una versión nueva: v" + update;
                    renderer->drawString(line.c_str(), false, x + 4, y + 20, 16,
                                         renderer->a(tsl::style::color::ColorHighlight));
                    renderer->drawString("Descárgala en github.com/wyldts/overtube", false, x + 4,
                                         y + 42, 14, renderer->a(tsl::style::color::ColorDescription));
                } else {
                    renderer->drawString(UpdateChecksOn() ? "Tienes la última versión." :
                                         "Sin avisos de versiones nuevas.", false, x + 4, y + 20, 15,
                                         renderer->a(tsl::style::color::ColorDescription));
                    renderer->drawString("Se mira en GitHub una vez al día.", false, x + 4, y + 42,
                                         14, renderer->a(tsl::style::color::ColorDescription));
                }
            }), 56);
        auto* notices = new tsl::elm::ListItem("Avisos de versiones", UpdateChecksOn() ? "Sí" : "No");
        notices->setClickListener([notices](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            if (UpdateChecksOn()) {
                WriteFileAtomic(WYLDTUBE_NO_UPDATE_CHECK_PATH, "1\n");
            } else {
                std::remove(WYLDTUBE_NO_UPDATE_CHECK_PATH);
            }
            notices->setValue(UpdateChecksOn() ? "Sí" : "No");
            return true;
        });
        list->addItem(notices);
        list->addItem(new tsl::elm::CategoryHeader("Créditos"));
        list->addItem(new tsl::elm::CustomDrawer(
            [](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32, s32) {
                renderer->drawString("OverTube v" WYLDTUBE_MINI_VERSION, false, x + 4, y + 24, 18,
                                     renderer->a(tsl::style::color::ColorText));
                renderer->drawString("Creado por Wyld", false, x + 4, y + 50, 16,
                                     renderer->a(tsl::style::color::ColorHighlight));
            }), 70);
        // Lo último de la lista tiene que poder tener el foco: Tesla solo baja
        // hasta el último elemento con foco, y lo que hay debajo no se vería.
        auto* licenses = new tsl::elm::ListItem("Aviso y licencias", "\u203a");
        licenses->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            tsl::changeTo<LicensesGui>();
            return true;
        });
        list->addItem(licenses);
        frame->setContent(list);
        return frame;
    }
    void update() override { UpdateCanvas(false); }
};

class MiniGui : public tsl::Gui {
public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("Ajustes de OverTube", "v" WYLDTUBE_MINI_VERSION);
        auto* list = new tsl::elm::List();

        // Miniatura y estado, y debajo la reproducción con iconos.
        list->addItem(new ControlsRow(
            [this] { return m_state.state == "playing"; },
            [this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
                DrawInfo(renderer, x, y, w, h);
            }, 186));

        // Dos volúmenes por separado: el de OverTube (el vídeo) y el del juego.
        list->addItem(new tsl::elm::CategoryHeader("Volumen de OverTube"));
        auto* volume_bar = new tsl::elm::StepTrackBar("", 11);
        m_state = ReadState();
        // Las barras enseñan lo que se oye (contando el volumen del sistema),
        // en escalones de 10 (StepTrackBar trabaja con el escalón, no con el %):
        // se mueven con los botones de volumen de la consola.
        volume_bar->setProgress(static_cast<u8>((m_state.Heard(m_state.volume) + 5) / 10));
        volume_bar->setValueChangedListener([this](u8 step) {
            // StepTrackBar da el escalón (0-10), no el porcentaje.
            m_bar_changed_at = armTicksToNs(armGetSystemTick());
            char command[32];
            std::snprintf(command, sizeof(command), "mix overtube %u", static_cast<unsigned>(step) * 10);
            SendCommand(command);
        });
        list->addItem(volume_bar);
        m_volume_bar = volume_bar;

        list->addItem(new tsl::elm::CategoryHeader("Volumen del juego"));
        auto* game_bar = new tsl::elm::StepTrackBar("", 11);
        game_bar->setProgress(static_cast<u8>((m_state.Heard(m_state.game_volume) + 5) / 10));
        game_bar->setValueChangedListener([this](u8 step) {
            m_bar_changed_at = armTicksToNs(armGetSystemTick());
            char command[32];
            std::snprintf(command, sizeof(command), "mix game %u", static_cast<unsigned>(step) * 10);
            SendCommand(command);
        });
        list->addItem(game_bar);
        m_game_bar = game_bar;

        list->addItem(new tsl::elm::CategoryHeader("Más ajustes"));
        auto add_menu = [list](const char* text, auto open) {
            auto* item = new tsl::elm::ListItem(text, "\u203a");
            item->setClickListener([open](u64 keys) {
                if (!(keys & HidNpadButton_A)) return false;
                open();
                return true;
            });
            list->addItem(item);
        };
        // Velocidad del vídeo (1x, 1,25x... 2x, 0,75x), sin cambiar el tono.
        m_shown_speed = m_state.speed;
        m_speed_item = new tsl::elm::ListItem("Velocidad", SpeedName(m_shown_speed));
        m_speed_item->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            m_shown_speed = NextSpeed(m_shown_speed);
            m_speed_changed_at = armTicksToNs(armGetSystemTick());
            char command[24];
            std::snprintf(command, sizeof(command), "speed %d", m_shown_speed);
            SendCommand(command);
            m_speed_item->setValue(SpeedName(m_shown_speed));
            return true;
        });
        list->addItem(m_speed_item);
        // Como el menú de acceso rápido de la consola, pero sin salir de aquí.
        add_menu("Ajustes rápidos", [] { tsl::changeTo<QuickGui>(); });
        add_menu("Ventana de vídeo", [] { tsl::changeTo<PipSettingsGui>(); });

        m_service_item = new tsl::elm::ListItem("Servicio Mini");
        m_service_item->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A) || m_running) return false;
            m_running = LaunchMini();
            m_service_item->setValue(m_running ? "Iniciado" : "No se pudo iniciar", !m_running);
            return true;
        });
        list->addItem(m_service_item);

        // Cuenta de YouTube (opcional): "Para ti" y "Suscripciones".
        m_account_item = new tsl::elm::ListItem("Cuenta");
        m_account_item->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            if (!SignedIn()) {
                SendCommand("login");
                tsl::changeTo<LoginGui>();
            } else if (!m_logout_armed) {
                m_logout_armed = true;  // pedir confirmación
                m_account_item->setValue("A otra vez: cerrar", true);
            } else {
                m_logout_armed = false;
                SendCommand("logout");
                m_account_item->setValue("Sin sesión");
            }
            return true;
        });
        list->addItem(m_account_item);

        // Con una versión nueva en GitHub, se avisa aquí (los detalles, dentro).
        const std::string update = AvailableUpdate();
        auto* help = new tsl::elm::ListItem("Ayuda y créditos",
                                            update.empty() ? "\u203a" : "Nueva v" + update + " \u203a");
        help->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            tsl::changeTo<HelpGui>();
            return true;
        });
        list->addItem(help);

        frame->setContent(list);
        Refresh(true);
        return frame;
    }

    void update() override {
        UpdateCanvas(false);
        g_open_settings = false;  // ya está en los ajustes
        if (g_to_youtube) { tsl::goBack(); return; }  // ampliar desde la ventana
        // La ventana se cerró con su X: tampoco se deja el menú a la vista.
        if (g_hide_overlay) {
            g_hide_overlay = false;
            tsl::Overlay::get()->hide();
            return;
        }
        Refresh(false);
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        // Con la ventana puesta, B vuelve a ella en vez de cerrar el overlay.
        if ((keysDown & HidNpadButton_B) && g_pip_wanted) {
            tsl::changeTo<PipGui>();
            return true;
        }
        return false;
    }

private:
    tsl::elm::ListItem* AddCommand(tsl::elm::List* list, const char* text, const char* command) {
        auto* item = new tsl::elm::ListItem(text);
        item->setClickListener([this, command](u64 keys) {
            if (!(keys & HidNpadButton_A)) return false;
            SendCommand(command);
            m_next_poll = 0;
            return true;
        });
        list->addItem(item);
        return item;
    }

    void Refresh(bool force) {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (!force && now < m_next_poll) {
            return;
        }
        m_next_poll = now + kStatePollNs;
        m_state = ReadState();
        m_state_read_at = now;
        m_running = MiniRunning();

        if (m_state.thumb != m_thumb_id) {
            m_thumb_id = m_state.thumb;
            if (m_thumb_id.empty() || !LoadThumbnail(kThumbWidth, kThumbHeight, m_thumb)) {
                m_thumb.clear();
            }
        }
        if (m_service_item) {
            m_service_item->setValue(m_running ? "En marcha" : "Parado (pulsa A)", !m_running);
        }
        if (m_account_item && !m_logout_armed) {
            // Saliendo de la pantalla del código, el Mini sigue esperando a
            // que se escriba: aquí se ve (y A vuelve a enseñar el mismo código).
            std::string login;
            const bool waiting = !SignedIn() && ReadFile(WYLDTUBE_LOGIN_PATH, login, 1024) &&
                                 FindValue(login, "state") == "code";
            m_account_item->setValue(SignedIn() ? "Conectada" : waiting ? "Esperando el código" : "Iniciar sesión");
        }
        // La velocidad cambiada desde otro sitio (la pantalla de YouTube).
        if (m_speed_item && m_state.speed != m_shown_speed && now - m_speed_changed_at > 1'500'000'000ULL) {
            m_shown_speed = m_state.speed;
            m_speed_item->setValue(SpeedName(m_shown_speed));
        }
        // Los botones de volumen de la consola (o el Mini) cambiaron algo: las
        // barras lo siguen, salvo justo después de moverlas a mano.
        if (now - m_bar_changed_at > 1'500'000'000ULL) {
            if (m_volume_bar) m_volume_bar->setProgress(static_cast<u8>((m_state.Heard(m_state.volume) + 5) / 10));
            if (m_game_bar) m_game_bar->setProgress(static_cast<u8>((m_state.Heard(m_state.game_volume) + 5) / 10));
        }
    }

    void DrawInfo(tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
        const tsl::Color text = tsl::style::color::ColorText;
        const tsl::Color faint = tsl::style::color::ColorDescription;
        const tsl::Color accent = tsl::style::color::ColorHighlight;

        const s32 thumb_y = y + 2;
        if (!m_thumb.empty()) {
            BlitScaled(renderer, m_thumb.data(), kThumbWidth, kThumbHeight, x, thumb_y,
                       kThumbWidth, kThumbHeight);
        } else {
            renderer->drawRect(x, thumb_y, kThumbWidth, kThumbHeight,
                               renderer->a(tsl::Color(0x2, 0x2, 0x2, 0xF)));
            renderer->drawString("OverTube", false, x + 52, thumb_y + 62, 20, renderer->a(faint));
        }

        const s32 side_x = x + kThumbWidth + 12;
        const bool playing = m_state.state == "playing";
        long long position_ms = m_state.position_ms;
        if (playing) {
            const u64 now = armTicksToNs(armGetSystemTick());
            position_ms += static_cast<long long>((now - m_state_read_at) / 1'000'000ULL) * m_state.speed / 100;
        }
        long long position_s = position_ms / 1000;
        if (m_state.duration_s > 0 && position_s > m_state.duration_s) {
            position_s = m_state.duration_s;
        }
        renderer->drawString(m_running ? StateLabel(m_state.state, !m_state.video_id.empty()) : "Servicio parado", false,
                             side_x, thumb_y + 22, 18, renderer->a(playing ? accent : text));
        if (!m_state.video_id.empty() && m_state.live) {
            renderer->drawString("EN DIRECTO", false, side_x, thumb_y + 50, 16,
                                 renderer->a(tsl::Color(0xF, 0x3, 0x3, 0xF)));
        } else if (!m_state.video_id.empty()) {
            const std::string times =
                FormatTime(position_s) + " / " + FormatTime(m_state.duration_s);
            renderer->drawString(times.c_str(), false, side_x, thumb_y + 50, 16,
                                 renderer->a(text));
        }
        char volume[24];
        std::snprintf(volume, sizeof(volume), "Volumen %d%%", m_state.Heard(m_state.volume));
        renderer->drawString(volume, false, side_x, thumb_y + 76, 15, renderer->a(faint));

        s32 line_y = thumb_y + kThumbHeight + 24;
        if (m_state.state == "error" && !m_state.error.empty()) {
            renderer->drawString(Shorten(m_state.error, 44).c_str(), false, x, line_y, 15,
                                 renderer->a(tsl::Color(0xF, 0x6, 0x6, 0xF)));
        } else if (!m_state.title.empty()) {
            renderer->drawString(Shorten(m_state.title, 34).c_str(), false, x, line_y, 18,
                                 renderer->a(text));
        } else {
            renderer->drawString("Nada sonando. Pulsa HOME en un vídeo de YouTube.", false, x,
                                 line_y, 14, renderer->a(faint));
        }
        if (!m_state.author.empty() && m_state.state != "error") {
            renderer->drawString(Shorten(m_state.author, 40).c_str(), false, x, line_y + 22, 15,
                                 renderer->a(faint));
        }
        const s32 bar_y = line_y + 34;
        renderer->drawRect(x, bar_y, w, 4, renderer->a(tsl::Color(0x4, 0x4, 0x4, 0xF)));
        if (m_state.live && !m_state.video_id.empty()) {
            renderer->drawRect(x, bar_y, w, 4, renderer->a(tsl::Color(0xF, 0x0, 0x0, 0xF)));
        } else if (m_state.duration_s > 0) {
            const s32 filled = static_cast<s32>(w * position_s / m_state.duration_s);
            renderer->drawRect(x, bar_y, filled, 4, renderer->a(accent));
        }
        (void)h;
    }

    MiniState m_state;
    u64 m_state_read_at = 0;
    u64 m_next_poll = 0;
    bool m_running = false;
    std::string m_thumb_id;
    std::vector<u16> m_thumb;
    tsl::elm::ListItem* m_service_item = nullptr;
    tsl::elm::ListItem* m_account_item = nullptr;
    tsl::elm::StepTrackBar* m_volume_bar = nullptr;
    tsl::elm::StepTrackBar* m_game_bar = nullptr;
    u64 m_bar_changed_at = 0;
    bool m_logout_armed = false;
    tsl::elm::ListItem* m_speed_item = nullptr;
    int m_shown_speed = 100;
    u64 m_speed_changed_at = 0;
};

#include "youtube.hpp"
#include "tarjeta.hpp"

// ---------------------------------------------------------------------------
// Combos en Ultrahand: OverTube (key_combo) y la tarjeta (el modo --tarjeta,
// mode_args/mode_labels/mode_combos). Ultrahand los vigila mientras su menú es
// el overlay cargado; con OverTube cargado, los vigila tesla.hpp. Se apuntan
// una sola vez (combos.txt) y sin quitarle a nadie un combo que ya use: luego
// cada uno puede cambiarlos en Ultrahand (OverTube, Y).
// 1.10.0: el de OverTube pasa de R+DDOWN a L+R+DDOWN (R+abajo llegaba también
// al juego y hacía cosas en él). Se cambia una vez (combos.txt = 2), y solo si
// seguía el de antes: si alguien lo cambió a mano, se respeta.
// ---------------------------------------------------------------------------
namespace combos {
    constexpr const char* kOverlaysIni = "sdmc:/config/ultrahand/overlays.ini";
    constexpr const char* kMarker = WYLDTUBE_DIR "/combos.txt";
    constexpr const char* kSection = "[overtube.ovl]";
    constexpr const char* kOverTube = "L+R+DDOWN";
    // Los de antes: hasta la 1.7 y de la 1.8 a la 1.9.
    constexpr const char* kOldOverTubes[] = {"ZL+ZR+MINUS", "R+DDOWN"};
    constexpr const char* kMarkerVersion = "3";
    // El nombre que ponían en Ultrahand las versiones antiguas.
    constexpr const char* kOldName = "WyldTube";
    constexpr const char* kCard = "LS+RS";

    std::string Trim(const std::string& text) {
        std::size_t a = 0, b = text.size();
        while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
        return text.substr(a, b - a);
    }

    std::vector<std::string> Lines(const std::string& text) {
        std::vector<std::string> lines;
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
            pos = end + 1;
        }
        return lines;
    }

    // Los combos de una línea "key_combo=..." o "mode_combos=(a, b)".
    void CollectCombos(const std::string& value, std::vector<u64>& out) {
        std::string list = Trim(value);
        if (!list.empty() && list.front() == '(') list = list.substr(1);
        if (!list.empty() && list.back() == ')') list.pop_back();
        std::size_t start = 0;
        while (start <= list.size()) {
            std::size_t comma = list.find(',', start);
            if (comma == std::string::npos) comma = list.size();
            const u64 keys = tsl::hlp::comboStringToKeys(Trim(list.substr(start, comma - start)));
            if (keys) out.push_back(keys);
            start = comma + 1;
        }
    }

    // Combos de otros overlays y paquetes, y los del menú de Ultrahand/Tesla.
    std::vector<u64> UsedElsewhere(const std::vector<std::string>& overlay_lines) {
        std::vector<u64> used;
        auto scan = [&used](const std::vector<std::string>& lines, bool skip_ours) {
            bool ours = false;
            for (const std::string& raw : lines) {
                const std::string line = Trim(raw);
                if (!line.empty() && line.front() == '[') {
                    ours = skip_ours && line == kSection;
                    continue;
                }
                if (ours) continue;
                const std::size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string key = Trim(line.substr(0, eq));
                if (key == "key_combo" || key == "mode_combos") CollectCombos(line.substr(eq + 1), used);
            }
        };
        scan(overlay_lines, true);
        for (const char* path : {"sdmc:/config/ultrahand/packages.ini", "sdmc:/config/ultrahand/config.ini",
                                 "sdmc:/config/tesla/config.ini"}) {
            std::string text;
            if (ReadFile(path, text, 256 * 1024)) scan(Lines(text), false);
        }
        return used;
    }

    void Register() {
        std::string marker;
        if (ReadFile(kMarker, marker, 64) && Trim(marker) == kMarkerVersion) return;
        std::string text;
        if (!ReadFile(kOverlaysIni, text, 256 * 1024) || text.empty()) return;  // sin Ultrahand
        std::vector<std::string> lines = Lines(text);
        const std::vector<u64> used = UsedElsewhere(lines);
        auto free = [&used](const char* combo) {
            const u64 keys = tsl::hlp::comboStringToKeys(combo);
            return std::find(used.begin(), used.end(), keys) == used.end();
        };

        // Nuestra sección: dónde empieza y acaba, y qué tiene ya.
        std::size_t begin = lines.size(), end = lines.size();
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string line = Trim(lines[i]);
            if (begin == lines.size()) {
                if (line == kSection) begin = i;
            } else if (!line.empty() && line.front() == '[') {
                end = i;
                break;
            }
        }
        if (begin == lines.size()) {
            if (!lines.empty() && !Trim(lines.back()).empty()) lines.push_back("");
            lines.push_back(kSection);
            begin = lines.size() - 1;
            end = lines.size();
        }
        std::size_t last_key = begin;
        long combo_line = -1;
        long name_line = -1;
        std::string combo_value;
        bool has_modes = false;
        for (std::size_t i = begin + 1; i < end; ++i) {
            const std::string line = Trim(lines[i]);
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            last_key = i;
            const std::string key = Trim(line.substr(0, eq));
            if (key == "key_combo") {
                combo_line = static_cast<long>(i);
                combo_value = Trim(line.substr(eq + 1));
            } else if (key == "mode_args") {
                has_modes = true;
            } else if (key == "custom_name" && Trim(line.substr(eq + 1)) == kOldName) {
                name_line = static_cast<long>(i);
            }
        }

        std::vector<std::string> added;
        bool replace_combo = combo_value.empty();
        for (const char* old : kOldOverTubes) {
            if (tsl::hlp::comboStringToKeys(combo_value) == tsl::hlp::comboStringToKeys(old)) replace_combo = true;
        }
        if (replace_combo && free(kOverTube)) {
            const std::string line = std::string("key_combo=") + kOverTube;
            if (combo_line >= 0) lines[combo_line] = line;
            else added.push_back(line);
        }
        if (name_line >= 0) lines[name_line] = "custom_name=OverTube";
        if (!has_modes) {
            added.push_back("mode_args=(--tarjeta)");
            added.push_back("mode_labels=(Tarjeta de reproducción)");
            added.push_back(free(kCard) ? std::string("mode_combos=(") + kCard + ")" : "mode_combos=()");
        }
        lines.insert(lines.begin() + static_cast<long>(last_key) + 1, added.begin(), added.end());

        std::string out;
        for (const std::string& line : lines) out += line + "\n";
        if (WriteFileAtomic(kOverlaysIni, out)) {
            WriteFileAtomic(kMarker, std::string(kMarkerVersion) + "\n");
        }
        tsl::impl::readOverlayCombos();  // ya con lo apuntado
    }
}

bool g_launch_card = false;  // Ultrahand lo abrió con el combo de la tarjeta (--tarjeta)

class MiniOverlay : public tsl::Overlay {
public:
    void initServices() override {
        fsdevMountSdmc();
        migracion::Run();  // por si el Mini aún no lo hizo (1.10.1)
        tsl::impl::readOverlayCombos();
        wyld_memory::g_emergency = std::malloc(wyld_memory::kEmergencyBytes);
        LoadPipSettings();
        combos::Register();
        tsl::cfg::ComboHandler = &card::HandleCombo;
        tsl::cfg::FrameHook = &touch_shield::Frame;
        if (g_launch_card) tsl::cfg::ComboRequest = 2;
        // Se arranca siempre en la franja y se agranda antes del primer
        // fotograma: si la capa grande falla, se queda en la franja en vez de
        // dar un error del sistema.
        if (g_fullscreen) {
            tsl::cfg::PendingFramebufferWidth = kFullCanvasW;
            tsl::cfg::PendingFramebufferHeight = kFullCanvasH;
        }
    }

    void exitServices() override {
        touch_shield::Restore();  // el juego no se queda sin táctil
        quick::BacklightOn();     // ni la pantalla apagada
        fsdevUnmountDevice("sdmc");
    }

    void onShow() override {
        // Si se ocultó con la ventana de vídeo puesta, al volver sigue en ese modo.
        if (tsl::cfg::Passthrough) {
            PipGui::EnterPassthrough();
        }
        // Con qué combo se abrió: la tarjeta, o quitarla para ver OverTube.
        card::OnShow(tsl::cfg::ComboRequest.exchange(0));
    }

    // Oculto: el táctil vuelve a ser del juego.
    void onHide() override {
        touch_shield::Restore();
        quick::BacklightOn();
    }

    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return initially<YouTubeGui>();
    }
};

int main(int argc, char** argv) {
    for (int i = 0; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tarjeta") == 0) g_launch_card = true;
    }
    return tsl::loop<MiniOverlay>(argc, argv);
}
