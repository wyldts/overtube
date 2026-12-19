/**
 * Copyright (C) 2020 werwolv
 *
 * This file is part of libtesla.
 *
 * libtesla is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * libtesla is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with libtesla.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <switch.h>
#include <cstdarg>
#include <cstdio>
#include <malloc.h>
#include <unistd.h>

extern "C" void* sbrk(ptrdiff_t increment);  // WyldTube: para medir el heap libre
extern "C" char* fake_heap_end;              // (los dos son de newlib)

#include <stdlib.h>
#include <strings.h>
#include <math.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <functional>
#include <type_traits>
#include <mutex>
#include <atomic>
#include <memory>
#include <chrono>
#include <list>
#include <stack>
#include <map>
#include <filesystem>

// Define this makro before including tesla.hpp in your main file. If you intend
// to use the tesla.hpp header in more than one source file, only define it once!
// #define TESLA_INIT_IMPL

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"

#ifdef TESLA_INIT_IMPL
    #define STB_TRUETYPE_IMPLEMENTATION
#endif
#include "stb_truetype.h"

#pragma GCC diagnostic pop

#define ELEMENT_BOUNDS(elem) elem->getX(), elem->getY(), elem->getWidth(), elem->getHeight()

#define ASSERT_EXIT(x) if (R_FAILED(x)) std::exit(1)
#define ASSERT_FATAL(x) if (Result res = x; R_FAILED(res)) fatalThrow(res)

#define PACKED __attribute__((packed))
#define ALWAYS_INLINE inline __attribute__((always_inline))

/// Evaluates an expression that returns a result, and returns the result if it would fail.
#define TSL_R_TRY(resultExpr)           \
    ({                                  \
        const auto result = resultExpr; \
        if (R_FAILED(result)) {         \
            return result;              \
        }                               \
    })

using namespace std::literals::string_literals;
using namespace std::literals::chrono_literals;

namespace tsl {

    // Constants

    namespace cfg {

        constexpr u32 ScreenWidth = 1920;       ///< Width of the Screen
        constexpr u32 ScreenHeight = 1080;      ///< Height of the Screen

        extern u16 LayerWidth;                  ///< Width of the Tesla layer
        extern u16 LayerHeight;                 ///< Height of the Tesla layer
        extern u16 LayerPosX;                   ///< X position of the Tesla layer
        extern u16 LayerPosY;                   ///< Y position of the Tesla layer
        extern u16 FramebufferWidth;            ///< Width of the framebuffer
        extern u16 DesiredFramebufferWidth;     // WyldTube: 448 (franja) o 1280 (pantalla completa)
        extern u16 DesiredFramebufferHeight;
        extern u16 PendingFramebufferWidth;     // WyldTube: tamaño nuevo pedido (0 = ninguno), se aplica entre fotogramas
        extern u16 PendingFramebufferHeight;
        extern volatile u32 FrameCounter;       // WyldTube: fotogramas dibujados (para el vigilante)
        extern bool LastResizeFailed;           // WyldTube: el último cambio de tamaño no se pudo hacer
        extern u16 FramebufferHeight;           ///< Height of the framebuffer
        extern u64 launchCombo;                 ///< Overlay activation key combo
        // WyldTube: combo directo de este overlay (el de Ultrahand en
        // overlays.ini, key_combo; por defecto L+R+DDOWN). Hace lo mismo que
        // launchCombo mientras este overlay está cargado. Se compara exacto
        // (solo esos botones), como hace Ultrahand.
        extern u64 directCombo;
        // WyldTube: combo de la tarjeta de reproducción (el modo "--tarjeta"
        // de Ultrahand en overlays.ini: mode_args/mode_combos; por defecto
        // LS+RS). 0 = sin combo.
        extern u64 cardCombo;
        // WyldTube: petición de un combo para el overlay (1 = el de OverTube
        // con la tarjeta abierta, 2 = el de la tarjeta). La atiende ComboHandler
        // en el hilo principal: al mostrarse (onShow) o en la vuelta siguiente.
        extern std::atomic<int> ComboRequest;
        extern void (*ComboHandler)(int request);
        extern std::atomic<bool> CardOpen;  // la tarjeta está delante
        // WyldTube: se llama una vez por fotograma (antes de update), con el
        // overlay a la vista: ahí se decide si el juego tiene el táctil.
        extern void (*FrameHook)();
        // WyldTube: la Gui de delante se ocupa del táctil (coordenadas de
        // pantalla, con la capa movida): no ocultar al tocar a la derecha de la
        // capa ni tomar la esquina de abajo a la izquierda como B.
        extern bool CustomTouch;
        // WyldTube: modo "passthrough". La capa sigue visible pero los botones
        // van al juego; el combo de Tesla pide salir (PassthroughExit) en vez
        // de ocultar, y HOME no oculta la capa.
        extern bool Passthrough;
        extern bool PassthroughExit;
        // WyldTube: el táctil completo (todos los dedos, coordenadas 1280x720)
        // de la última vuelta, también en modo passthrough (el juego lo recibe
        // igualmente).
        extern HidTouchScreenState PassthroughTouch;
        // WyldTube: cada vez que se pone o se quita el primer dedo, aunque el
        // toque dure menos que un fotograma (si no, los toques cortos se
        // pierden). La ventana los consume en orden.
        struct TouchEdge {
            bool down;  // true = se puso el dedo, false = se quitó
            s32 x;
            s32 y;
        };
        constexpr size_t MaxTouchEdges = 16;
        extern TouchEdge TouchEdges[MaxTouchEdges];
        extern size_t TouchEdgeCount;

    }

    /**
     * @brief RGBA4444 Color structure
     */
    struct Color {

        union {
            struct {
                u16 r: 4, g: 4, b: 4, a: 4;
            } PACKED;
            u16 rgba;
        };

        constexpr inline Color(u16 raw): rgba(raw) {}
        constexpr inline Color(u8 r, u8 g, u8 b, u8 a): r(r), g(g), b(b), a(a) {}
    };

    namespace style {
        constexpr u32 ListItemDefaultHeight         = 70;       ///< Standard list item height
        constexpr u32 TrackBarDefaultHeight         = 90;       ///< Standard track bar height
        constexpr u8  ListItemHighlightSaturation   = 6;        ///< Maximum saturation of Listitem highlights
        constexpr u8  ListItemHighlightLength       = 22;       ///< Maximum length of Listitem highlights

        namespace color {
            constexpr Color ColorFrameBackground  = { 0x0, 0x0, 0x0, 0xF };   ///< WyldTube: opaco (al usuario no le gusta el fondo transparente)
            constexpr Color ColorTransparent      = { 0x0, 0x0, 0x0, 0x0 };   ///< Transparent color
            constexpr Color ColorHighlight        = { 0x0, 0xF, 0xD, 0xF };   ///< Greenish highlight color
            constexpr Color ColorFrame            = { 0x7, 0x7, 0x7, 0xF };   ///< Outer boarder color
            constexpr Color ColorHandle           = { 0x5, 0x5, 0x5, 0xF };   ///< Track bar handle color
            constexpr Color ColorText             = { 0xF, 0xF, 0xF, 0xF };   ///< Standard text color
            constexpr Color ColorDescription      = { 0xA, 0xA, 0xA, 0xF };   ///< Description text color
            constexpr Color ColorHeaderBar        = { 0xC, 0xC, 0xC, 0xF };   ///< Category header rectangle color
            constexpr Color ColorClickAnimation   = { 0x0, 0x2, 0x2, 0xF };   ///< Element click animation color
        }
    }

    // Declarations

    /**
     * @brief Direction in which focus moved before landing on
     *        the currently focused element
     */
    enum class FocusDirection {
        None,                       ///< Focus was placed on the element programatically without user input
        Up,                         ///< Focus moved upwards
        Down,                       ///< Focus moved downwards
        Left,                       ///< Focus moved from left to rigth
        Right                       ///< Focus moved from right to left
    };

    /**
     * @brief Current input controll mode
     *
     */
    enum class InputMode {
        Controller,                 ///< Input from controller
        Touch,                      ///< Touch input
        TouchScroll                 ///< Moving/scrolling touch input
    };

    class Overlay;
    namespace elm { class Element; }

    namespace impl {

        /**
         * @brief Overlay launch parameters
         */
        enum class LaunchFlags : u8 {
            None = 0,                       ///< Do nothing special at launch
            CloseOnExit        = BIT(0)     ///< Close the overlay the last Gui gets poped from the stack
        };

        [[maybe_unused]] static constexpr LaunchFlags operator|(LaunchFlags lhs, LaunchFlags rhs) {
            return static_cast<LaunchFlags>(u8(lhs) | u8(rhs));
        }

        /**
         * @brief Combo key mapping
         */
        struct KeyInfo {
            u64 key;
            const char* name;
            const char* glyph;
        };

        /**
         * @brief Combo key mappings
         *
         * Ordered as they should be displayed
         */
        constexpr std::array<KeyInfo, 18> KEYS_INFO = {{
            { HidNpadButton_L, "L", "\uE0A4" }, { HidNpadButton_R, "R", "\uE0A5" },
            { HidNpadButton_ZL, "ZL", "\uE0A6" }, { HidNpadButton_ZR, "ZR", "\uE0A7" },
            { HidNpadButton_AnySL, "SL", "\uE0A8" }, { HidNpadButton_AnySR, "SR", "\uE0A9" },
            { HidNpadButton_Left, "DLEFT", "\uE07B" }, { HidNpadButton_Up, "DUP", "\uE079" }, { HidNpadButton_Right, "DRIGHT", "\uE07C" }, { HidNpadButton_Down, "DDOWN", "\uE07A" },
            { HidNpadButton_A, "A", "\uE0A0" }, { HidNpadButton_B, "B", "\uE0A1" }, { HidNpadButton_X, "X", "\uE0A2" }, { HidNpadButton_Y, "Y", "\uE0A3" },
            { HidNpadButton_StickL, "LS", "\uE08A" }, { HidNpadButton_StickR, "RS", "\uE08B" },
            { HidNpadButton_Minus, "MINUS", "\uE0B6" }, { HidNpadButton_Plus, "PLUS", "\uE0B5" }
        }};

    }

    [[maybe_unused]] static void goBack();

    [[maybe_unused]] static void setNextOverlay(const std::string& ovlPath, std::string args = "");

    template<typename TOverlay, impl::LaunchFlags launchFlags = impl::LaunchFlags::CloseOnExit>
    int loop(int argc, char** argv);

    // Helpers

    namespace hlp {

        /**
         * @brief Wrapper for service initialization
         *
         * @param f wrapped function
         */
        // WyldTube: bytes libres del heap (newlib usa fake_heap_start/end).
        static inline size_t heapFreeBytes() {
            char* brk = static_cast<char*>(sbrk(0));
            const size_t top = (fake_heap_end != nullptr && brk != reinterpret_cast<char*>(-1) && fake_heap_end > brk)
                ? static_cast<size_t>(fake_heap_end - brk) : 0;
            return top + static_cast<size_t>(mallinfo().fordblks);
        }

        // WyldTube: bytes que ocupa un framebuffer RGBA4444 doble (como libnx).
        static inline size_t framebufferBytes(u32 w, u32 h) {
            const size_t pitch = (static_cast<size_t>(w) * 2 + 63) & ~size_t(63);
            const size_t rows = (static_cast<size_t>(h) + 127) & ~size_t(127);
            return (2 * pitch * rows + 0xFFF) & ~size_t(0xFFF);
        }

        // WyldTube: copia de framebufferCreate/framebufferClose de libnx que usa un
        // bloque de memoria fijo en vez de pedir uno nuevo al heap cada vez. Así
        // cambiar el tamaño del lienzo no depende de que quede un hueco contiguo
        // grande (con el heap fragmentado, eso fallaba con 0x559 y tumbaba el
        // sistema).
        static inline void framebufferCloseInPool(Framebuffer* fb) {
            if (!fb || !fb->has_init)
                return;
            if (fb->buf) {
                nwindowReleaseBuffers(fb->win);
                nvMapClose(&fb->map);
            }
            memset(fb, 0, sizeof(*fb));
            nvFenceExit();
            nvMapExit();
            nvExit();
        }

        static inline Result framebufferCreateInPool(Framebuffer* fb, NWindow* win, u32 width, u32 height, void* pool, size_t poolSize) {
            constexpr u32 numFbs = 2;
            if (!fb || !pool || !nwindowIsValid(win) || !width || !height)
                return MAKERESULT(Module_Libnx, LibnxError_BadInput);

            const NvColorFormat colorfmt = NvColorFormat_A4B4G4R4;
            const u32 bytesPerPixel = (static_cast<u64>(colorfmt) >> 3) & 0x1F;
            const u32 blockHeightLog2 = 4;
            const u32 blockHeight = 8 * (1U << blockHeightLog2);
            const u32 widthAlignedBytes = (width * bytesPerPixel + 63) & ~63U;
            const u32 widthAligned = widthAlignedBytes / bytesPerPixel;
            const u32 heightAligned = (height + blockHeight - 1) & ~(blockHeight - 1);
            const u32 fbSize = widthAlignedBytes * heightAligned;
            const u32 bufSize = (numFbs * fbSize + 0xFFF) & ~0xFFFU;
            if (bufSize > poolSize)
                return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);

            Result rc = nwindowSetDimensions(win, width, height);
            if (R_FAILED(rc))
                return rc;

            rc = nvInitialize();
            if (R_SUCCEEDED(rc)) {
                rc = nvMapInit();
                if (R_SUCCEEDED(rc)) {
                    rc = nvFenceInit();
                    if (R_FAILED(rc))
                        nvMapExit();
                }
                if (R_FAILED(rc))
                    nvExit();
            }
            if (R_FAILED(rc))
                return rc;

            memset(fb, 0, sizeof(*fb));
            fb->has_init = true;
            fb->win = win;
            fb->num_fbs = numFbs;
            fb->buf = pool;

            NvGraphicBuffer grbuf = {};
            grbuf.header.num_ints = (sizeof(NvGraphicBuffer) - sizeof(NativeHandle)) / 4;
            grbuf.unk0 = -1;
            grbuf.magic = 0xDAFFCAFF;
            grbuf.pid = 42;
            grbuf.usage = GRALLOC_USAGE_HW_COMPOSER | GRALLOC_USAGE_HW_RENDER | GRALLOC_USAGE_HW_TEXTURE;
            grbuf.format = PIXEL_FORMAT_RGBA_4444;
            grbuf.ext_format = PIXEL_FORMAT_RGBA_4444;
            grbuf.num_planes = 1;
            grbuf.planes[0].width = width;
            grbuf.planes[0].height = height;
            grbuf.planes[0].color_format = colorfmt;
            grbuf.planes[0].layout = NvLayout_BlockLinear;
            grbuf.planes[0].kind = NvKind_Generic_16BX2;
            grbuf.planes[0].block_height_log2 = blockHeightLog2;

            rc = nvMapCreate(&fb->map, fb->buf, bufSize, 0x20000, NvKind_Pitch, true);
            if (R_SUCCEEDED(rc)) {
                grbuf.nvmap_id = nvMapGetId(&fb->map);
                grbuf.stride = widthAligned;
                grbuf.total_size = fbSize;
                grbuf.planes[0].pitch = widthAlignedBytes;
                grbuf.planes[0].size = fbSize;
                for (u32 i = 0; i < numFbs; i++) {
                    grbuf.planes[0].offset = i * fbSize;
                    rc = nwindowConfigureBuffer(win, i, &grbuf);
                    if (R_FAILED(rc))
                        break;
                }
            }

            if (R_SUCCEEDED(rc)) {
                fb->stride = widthAlignedBytes;
                fb->width_aligned = widthAligned;
                fb->height_aligned = heightAligned;
                fb->fb_size = fbSize;
            } else {
                framebufferCloseInPool(fb);
            }
            return rc;
        }

        template<typename F>
        static inline void doWithSmSession(F f) {
            smInitialize();
            f();
            smExit();
        }

        /**
         * @brief Wrapper for sd card access using stdio
         * @note Consider using raw fs calls instead as they are faster and need less space
         *
         * @param f wrapped function
         */
        template<typename F>
        static inline void doWithSDCardHandle(F f) {
            fsdevMountSdmc();
            f();
            fsdevUnmountDevice("sdmc");
        }

        /**
         * @brief Guard that will execute a passed function at the end of the current scope
         *
         * @param f wrapped function
         */
        template<typename F>
        class ScopeGuard {
            ScopeGuard(const ScopeGuard&) = delete;
            ScopeGuard& operator=(const ScopeGuard&) = delete;
            private:
                F f;
                bool canceled = false;
            public:
                ALWAYS_INLINE ScopeGuard(F f) : f(std::move(f)) { }
                ALWAYS_INLINE ~ScopeGuard() { if (!canceled) { f(); } }
                void dismiss() { canceled = true; }
        };

        /**
         * @brief libnx hid:sys shim that gives or takes away frocus to or from the process with the given aruid
         *
         * @param enable Give focus or take focus
         * @param aruid Aruid of the process to focus/unfocus
         * @return Result Result
         */
        static Result hidsysEnableAppletToGetInput(bool enable, u64 aruid) {
            const struct {
                u8 permitInput;
                u64 appletResourceUserId;
            } in = { enable != 0, aruid };

            return serviceDispatchIn(hidsysGetServiceSession(), 503, in);
        }

        static Result viAddToLayerStack(ViLayer *layer, ViLayerStack stack) {
            const struct {
                u32 stack;
                u64 layerId;
            } in = { stack, layer->layer_id };

            return serviceDispatchIn(viGetSession_IManagerDisplayService(), 6000, in);
        }

        /**
         * @brief Toggles focus between the Tesla overlay and the rest of the system
         *
         * @param enabled Focus Tesla?
         */
        static void requestForeground(bool enabled) {
            u64 applicationAruid = 0, appletAruid = 0;

            for (u64 programId = 0x0100000000001000UL; programId < 0x0100000000001020UL; programId++) {
                pmdmntGetProcessId(&appletAruid, programId);

                if (appletAruid != 0)
                    hidsysEnableAppletToGetInput(!enabled, appletAruid);
            }

            pmdmntGetApplicationProcessId(&applicationAruid);
            hidsysEnableAppletToGetInput(!enabled, applicationAruid);

            hidsysEnableAppletToGetInput(true, 0);
        }

        /**
         * @brief Splits a string at the given delimeters
         *
         * @param str String to split
         * @param delim Delimeter
         * @return Vector containing the split tokens
         */
        static std::vector<std::string> split(const std::string& str, char delim = ' ') {
            std::vector<std::string> out;

            std::size_t current, previous = 0;
            current = str.find(delim);
            while (current != std::string::npos) {
                out.push_back(str.substr(previous, current - previous));
                previous = current + 1;
                current = str.find(delim, previous);
            }
            out.push_back(str.substr(previous, current - previous));

            return out;
        }

        namespace ini {

            /**
             * @brief Ini file type
             */
            using IniData = std::map<std::string, std::map<std::string, std::string>>;

            /**
             * @brief Tesla config file
             */
            static const char* CONFIG_FILE = "/config/tesla/config.ini";

            /**
             * @brief Parses a ini string
             *
             * @param str String to parse
             * @return Parsed data
             */
            static IniData parseIni(const std::string &str) {
                IniData iniData;

                auto lines = split(str, '\n');

                std::string lastHeader = "";
                for (auto& line : lines) {
                    line.erase(std::remove_if(line.begin(), line.end(), ::isspace), line.end());

                    if (line[0] == '[' && line[line.size() - 1] == ']') {
                        lastHeader = line.substr(1, line.size() - 2);
                        iniData.emplace(lastHeader, std::map<std::string, std::string>{});
                    }
                    else if (auto keyValuePair = split(line, '='); keyValuePair.size() == 2) {
                        iniData[lastHeader].emplace(keyValuePair[0], keyValuePair[1]);
                    }
                }

                return iniData;
            }

            /**
             * @brief Unparses ini data into a string
             *
             * @param iniData Ini data
             * @return Ini string
             */
            static std::string unparseIni(IniData const &iniData) {
                std::string string;
                bool addSectionGap = false;
                for (auto &section : iniData) {
                    if (addSectionGap)
                        string += "\n";
                    string += "["s + section.first + "]\n"s;
                    for (auto &keyValue : section.second) {
                        string += keyValue.first + "="s + keyValue.second + "\n"s;
                    }
                }
                return string;
            }

            /**
             * @brief Read Tesla settings file
             *
             * @return Settings data
             */
            // WyldTube: lee cualquier INI de la SD (ruta sin "sdmc:").
            static IniData readIniFile(const char* path) {
                FsFileSystem fsSdmc;
                if (R_FAILED(fsOpenSdCardFileSystem(&fsSdmc)))
                    return {};
                hlp::ScopeGuard fsGuard([&] { fsFsClose(&fsSdmc); });
                FsFile file;
                if (R_FAILED(fsFsOpenFile(&fsSdmc, path, FsOpenMode_Read, &file)))
                    return {};
                hlp::ScopeGuard fileGuard([&] { fsFileClose(&file); });
                s64 size;
                if (R_FAILED(fsFileGetSize(&file, &size)) || size <= 0 || size > 256 * 1024)
                    return {};
                std::string data(size, '\0');
                u64 readSize;
                if (R_FAILED(fsFileRead(&file, 0, data.data(), size, FsReadOption_None, &readSize)) ||
                    readSize != static_cast<u64>(size))
                    return {};
                return parseIni(data);
            }

            static IniData readOverlaySettings() {
                /* Open Sd card filesystem. */
                FsFileSystem fsSdmc;
                if (R_FAILED(fsOpenSdCardFileSystem(&fsSdmc)))
                    return {};
                hlp::ScopeGuard fsGuard([&] { fsFsClose(&fsSdmc); });

                /* Open config file. */
                FsFile fileConfig;
                if (R_FAILED(fsFsOpenFile(&fsSdmc, CONFIG_FILE, FsOpenMode_Read, &fileConfig)))
                    return {};
                hlp::ScopeGuard fileGuard([&] { fsFileClose(&fileConfig); });

                /* Get config file size. */
                s64 configFileSize;
                if (R_FAILED(fsFileGetSize(&fileConfig, &configFileSize)))
                    return {};

                /* Read and parse config file. */
                std::string configFileData(configFileSize, '\0');
                u64 readSize;
                Result rc = fsFileRead(&fileConfig, 0, configFileData.data(), configFileSize, FsReadOption_None, &readSize);
                if (R_FAILED(rc) || readSize != static_cast<u64>(configFileSize))
                    return {};

                return parseIni(configFileData);
            }

            /**
             * @brief Replace Tesla settings file with new data
             *
             * @param iniData new data
             */
            static void writeOverlaySettings(IniData const &iniData) {
                /* Open Sd card filesystem. */
                FsFileSystem fsSdmc;
                if (R_FAILED(fsOpenSdCardFileSystem(&fsSdmc)))
                    return;
                hlp::ScopeGuard fsGuard([&] { fsFsClose(&fsSdmc); });

                /* Open config file. */
                FsFile fileConfig;
                if (R_FAILED(fsFsOpenFile(&fsSdmc, CONFIG_FILE, FsOpenMode_Write, &fileConfig)))
                    return;
                hlp::ScopeGuard fileGuard([&] { fsFileClose(&fileConfig); });

                std::string iniString = unparseIni(iniData);

                fsFileWrite(&fileConfig, 0, iniString.c_str(), iniString.length(), FsWriteOption_Flush);
            }

            /**
             * @brief Merge and save changes into Tesla settings file
             *
             * @param changes setting values to add or update
             */
            static void updateOverlaySettings(IniData const &changes) {
                hlp::ini::IniData iniData = hlp::ini::readOverlaySettings();
                for (auto &section : changes) {
                    for (auto &keyValue : section.second) {
                        iniData[section.first][keyValue.first] = keyValue.second;
                    }
                }
                writeOverlaySettings(iniData);
            }

        }

        /**
         * @brief Decodes a key string into it's key code
         *
         * @param value Key string
         * @return Key code
         */
        static u64 stringToKeyCode(const std::string &value) {
            for (auto &keyInfo : impl::KEYS_INFO) {
                if (strcasecmp(value.c_str(), keyInfo.name) == 0)
                    return keyInfo.key;
            }
            return 0;
        }

        /**
         * @brief Decodes a combo string into key codes
         *
         * @param value Combo string
         * @return Key codes
         */
        static u64 comboStringToKeys(const std::string &value) {
            u64 keyCombo = 0x00;
            for (std::string key : hlp::split(value, '+')) {
                keyCombo |= hlp::stringToKeyCode(key);
            }
            return keyCombo;
        }

        /**
         * @brief Encodes key codes into a combo string
         *
         * @param keys Key codes
         * @return Combo string
         */
        static std::string keysToComboString(u64 keys) {
            std::string str;
            for (auto &keyInfo : impl::KEYS_INFO) {
                if (keys & keyInfo.key) {
                    if (!str.empty())
                        str.append("+");
                    str.append(keyInfo.name);
                }
            }
            return str;
        }

    }

    // Renderer

    namespace gfx {

        extern "C" u64 __nx_vi_layer_id;

        struct ScissoringConfig {
            s32 x, y, w, h;
        };

        /**
         * @brief Manages the Tesla layer and draws raw data to the screen
         */
        class Renderer final {
        public:
            Renderer& operator=(Renderer&) = delete;

            friend class tsl::Overlay;

            /**
             * @brief Handles opacity of drawn colors for fadeout. Pass all colors through this function in order to apply opacity properly
             *
             * @param c Original color
             * @return Color with applied opacity
             */
            static Color a(const Color &c) {
                return (c.rgba & 0x0FFF) | (static_cast<u8>(c.a * Renderer::s_opacity) << 12);
            }

            /**
             * @brief Enables scissoring, discarding of any draw outside the given boundaries
             *
             * @param x x pos
             * @param y y pos
             * @param w Width
             * @param h Height
             */
            inline void enableScissoring(s32 x, s32 y, s32 w, s32 h) {
                this->m_scissoringStack.emplace(x, y, w, h);
            }

            /**
             * @brief Disables scissoring
             */
            inline void disableScissoring() {
                this->m_scissoringStack.pop();
            }

            // WyldTube: como enableScissoring, pero sin salirse del recorte que ya
            // hay (el de una lista): si no, lo de dentro pinta encima del pie.
            inline void enableScissoringInside(s32 x, s32 y, s32 w, s32 h) {
                if (!this->m_scissoringStack.empty()) {
                    const ScissoringConfig outer = this->m_scissoringStack.top();
                    const s32 x2 = std::min(x + w, outer.x + outer.w);
                    const s32 y2 = std::min(y + h, outer.y + outer.h);
                    x = std::max(x, outer.x);
                    y = std::max(y, outer.y);
                    w = std::max<s32>(0, x2 - x);
                    h = std::max<s32>(0, y2 - y);
                }
                this->m_scissoringStack.emplace(x, y, w, h);
            }


            // Drawing functions

            /**
             * @brief Draw a single pixel onto the screen
             *
             * @param x X pos
             * @param y Y pos
             * @param color Color
             */
            // WyldTube: mueve la capa (coordenadas de pantalla 1920x1080).
            static void setLayerPos(u16 x, u16 y) {
                Renderer& renderer = get();
                cfg::LayerPosX = x;
                cfg::LayerPosY = y;
                if (renderer.m_initialized)
                    viSetLayerPosition(&renderer.m_layer, x, y);
            }

            // WyldTube: cambia el tamaño de la capa y del framebuffer sin cerrar el
            // overlay (volver a abrirlo con envSetNextLoad tumbaba nx-ovlloader).
            // Solo fuera de un fotograma. Si el tamaño nuevo falla, vuelve al de antes.
            static void resizeLog(const char* fmt, ...) {
                FILE* f = fopen("sdmc:/config/wyldtube/overlay_log.txt", "a");
                if (!f) return;
                fseek(f, 0, SEEK_END);
                if (ftell(f) > 32 * 1024) {  // que no crezca sin fin
                    fclose(f);
                    f = fopen("sdmc:/config/wyldtube/overlay_log.txt", "w");
                    if (!f) return;
                }
                va_list args;
                va_start(args, fmt);
                vfprintf(f, fmt, args);
                va_end(args);
                fputc('\n', f);
                fclose(f);
            }

            // Memoria libre del heap del overlay, en KB: lo que queda por encima
            // del break más lo libre dentro de malloc (puede estar fragmentado).
            static size_t heapFreeKb() {
                return hlp::heapFreeBytes() / 1024;
            }

            static bool resize(u16 width, u16 height) {
                Renderer& r = get();
                cfg::LastResizeFailed = false;
                if (!r.m_initialized) {
                    cfg::DesiredFramebufferWidth = width;
                    cfg::DesiredFramebufferHeight = height;
                    return true;
                }
                if (width == cfg::FramebufferWidth && height == cfg::FramebufferHeight)
                    return true;
                // Reconfigurar la misma ventana no funciona (el compositor sigue con
                // los búferes viejos), así que se cierra la capa entera y se crea otra,
                // como al abrir el overlay. Antes se comprueba que cabe: si
                // framebufferCreate se queda sin memoria dentro de init(), es un error
                // del sistema.
                // Si el lienzo nuevo cabe en la memoria reservada, no hace falta
                // pedir nada al heap: solo un margen para los servicios.
                const bool fitsPool = s_fbPool != nullptr && hlp::framebufferBytes(width, height) <= s_fbPoolSize;
                const size_t freeBytes = hlp::heapFreeBytes() + (r.m_fbInPool ? 0 : hlp::framebufferBytes(cfg::FramebufferWidth, cfg::FramebufferHeight));
                const size_t needBytes = (fitsPool ? 0 : hlp::framebufferBytes(width, height)) + 128 * 1024;
                resizeLog("resize %ux%u -> %ux%u: libre %zu KB (contando el framebuffer actual), hace falta %zu KB",
                          cfg::FramebufferWidth, cfg::FramebufferHeight, width, height, freeBytes / 1024, needBytes / 1024);
                if (freeBytes < needBytes) {
                    cfg::LastResizeFailed = true;
                    return false;
                }
                const u16 posX = cfg::LayerPosX, posY = cfg::LayerPosY;
                r.exit();
                r.m_initialized = false;
                cfg::DesiredFramebufferWidth = width;
                cfg::DesiredFramebufferHeight = height;
                r.init();
                if (cfg::FramebufferWidth != width || cfg::FramebufferHeight != height)
                    cfg::LastResizeFailed = true;
                cfg::LayerPosX = posX;
                cfg::LayerPosY = posY;
                viSetLayerPosition(&r.m_layer, posX, posY);
                resizeLog("  capa nueva %ux%u (lienzo %ux%u)", cfg::LayerWidth, cfg::LayerHeight, cfg::FramebufferWidth, cfg::FramebufferHeight);
                return true;
            }

            // WyldTube: escribe un píxel sin mezclar (para vídeo).
            inline void setPixelRaw(s32 x, s32 y, u16 rgba) {
                if (x < 0 || y < 0 || x >= cfg::FramebufferWidth || y >= cfg::FramebufferHeight)
                    return;
                const u32 offset = this->getPixelOffset(x, y);
                if (offset != UINT32_MAX)  // fuera del recorte (scissoring)
                    static_cast<u16*>(this->getCurrentFramebuffer())[offset] = rgba;
            }

            inline void setPixel(s32 x, s32 y, Color color) {
                if (x < 0 || y < 0 || x >= cfg::FramebufferWidth || y >= cfg::FramebufferHeight)
                    return;

                u32 offset = this->getPixelOffset(x, y);

                if (offset != UINT32_MAX)
                    static_cast<Color*>(this->getCurrentFramebuffer())[offset] = color;
            }

            /**
             * @brief Blends two colors
             *
             * @param src Source color
             * @param dst Destination color
             * @param alpha Opacity
             * @return Blended color
             */
            inline u8 blendColor(u8 src, u8 dst, u8 alpha) {
                u8 oneMinusAlpha = 0x0F - alpha;

                return (dst * alpha + src * oneMinusAlpha) / float(0xF);
            }

            /**
             * @brief Draws a single source blended pixel onto the screen
             *
             * @param x X pos
             * @param y Y pos
             * @param color Color
             */
            inline void setPixelBlendSrc(s32 x, s32 y, Color color) {
                if (x < 0 || y < 0 || x >= cfg::FramebufferWidth || y >= cfg::FramebufferHeight)
                    return;

                u32 offset = this->getPixelOffset(x, y);

                if (offset == UINT32_MAX)
                    return;

                Color src((static_cast<u16*>(this->getCurrentFramebuffer()))[offset]);
                Color dst(color);
                Color end(0);

                end.r = this->blendColor(src.r, dst.r, dst.a);
                end.g = this->blendColor(src.g, dst.g, dst.a);
                end.b = this->blendColor(src.b, dst.b, dst.a);
                end.a = src.a;

                this->setPixel(x, y, end);
            }

            /**
             * @brief Draws a single destination blended pixel onto the screen
             *
             * @param x X pos
             * @param y Y pos
             * @param color Color
             */
            inline void setPixelBlendDst(s32 x, s32 y, Color color) {
                if (x < 0 || y < 0 || x >= cfg::FramebufferWidth || y >= cfg::FramebufferHeight)
                    return;

                u32 offset = this->getPixelOffset(x, y);

                if (offset == UINT32_MAX)
                    return;

                Color src((static_cast<u16*>(this->getCurrentFramebuffer()))[offset]);
                Color dst(color);
                Color end(0);

                end.r = this->blendColor(src.r, dst.r, dst.a);
                end.g = this->blendColor(src.g, dst.g, dst.a);
                end.b = this->blendColor(src.b, dst.b, dst.a);
                end.a = std::min(dst.a + src.a, 0xF);

                this->setPixel(x, y, end);
            }

            /**
             * @brief Draws a rectangle of given sizes
             *
             * @param x X pos
             * @param y Y pos
             * @param w Width
             * @param h Height
             * @param color Color
             */
            inline void drawRect(s32 x, s32 y, s32 w, s32 h, Color color) {
                for (s32 x1 = x; x1 < (x + w); x1++)
                    for (s32 y1 = y; y1 < (y + h); y1++)
                        this->setPixelBlendDst(x1, y1, color);
            }

            void drawCircle(s32 centerX, s32 centerY, u16 radius, bool filled, Color color) {
                s32 x = radius;
                s32 y = 0;
                s32 radiusError = 0;
                s32 xChange = 1 - (radius << 1);
                s32 yChange = 0;

                while (x >= y) {
                    if(filled) {
                        for (s32 i = centerX - x; i <= centerX + x; i++) {
                            s32 y0 = centerY + y;
                            s32 y1 = centerY - y;
                            s32 x0 = i;

                            this->setPixelBlendDst(x0, y0, color);
                            this->setPixelBlendDst(x0, y1, color);
                        }

                        for (s32 i = centerX - y; i <= centerX + y; i++) {
                            s32 y0 = centerY + x;
                            s32 y1 = centerY - x;
                            s32 x0 = i;

                            this->setPixelBlendDst(x0, y0, color);
                            this->setPixelBlendDst(x0, y1, color);
                        }

                        y++;
                        radiusError += yChange;
                        yChange += 2;
                        if (((radiusError << 1) + xChange) > 0) {
                            x--;
                            radiusError += xChange;
                            xChange += 2;
                        }
                    } else {
                        this->setPixelBlendDst(centerX + x, centerY + y, color);
                        this->setPixelBlendDst(centerX + y, centerY + x, color);
                        this->setPixelBlendDst(centerX - y, centerY + x, color);
                        this->setPixelBlendDst(centerX - x, centerY + y, color);
                        this->setPixelBlendDst(centerX - x, centerY - y, color);
                        this->setPixelBlendDst(centerX - y, centerY - x, color);
                        this->setPixelBlendDst(centerX + y, centerY - x, color);
                        this->setPixelBlendDst(centerX + x, centerY - y, color);

                        if(radiusError <= 0) {
                            y++;
                            radiusError += 2 * y + 1;
                        } else {
                            x--;
                            radiusError -= 2 * x + 1;
                        }
                    }
                }
            }

            /**
             * @brief Draws a RGBA8888 bitmap from memory
             *
             * @param x X start position
             * @param y Y start position
             * @param w Bitmap width
             * @param h Bitmap height
             * @param bmp Pointer to bitmap data
             */
            void drawBitmap(s32 x, s32 y, s32 w, s32 h, const u8 *bmp) {
                for (s32 y1 = 0; y1 < h; y1++) {
                    for (s32 x1 = 0; x1 < w; x1++) {
                        const Color color = { static_cast<u8>(bmp[0] >> 4), static_cast<u8>(bmp[1] >> 4), static_cast<u8>(bmp[2] >> 4), static_cast<u8>(bmp[3] >> 4) };
                        setPixelBlendSrc(x + x1, y + y1, a(color));
                        bmp += 4;
                    }
                }
            }

            /**
             * @brief Fills the entire layer with a given color
             *
             * @param color Color
             */
            inline void fillScreen(Color color) {
                std::fill_n(static_cast<Color*>(this->getCurrentFramebuffer()), this->getFramebufferSize() / sizeof(Color), color);
            }

            /**
             * @brief Clears the layer (With transparency)
             *
             */
            inline void clearScreen() {
                this->fillScreen({ 0x00, 0x00, 0x00, 0x00 });
            }

            /**
             * @brief Draws a string
             *
             * @param string String to draw
             * @param monospace Draw string in monospace font
             * @param x X pos
             * @param y Y pos
             * @param fontSize Height of the text drawn in pixels
             * @param color Text color. Use transparent color to skip drawing and only get the string's dimensions
             * @return Dimensions of drawn string
             */
            std::pair<u32, u32> drawString(const char* string, bool monospace, s32 x, s32 y, float fontSize, Color color, ssize_t maxWidth = 0) {
                s32 maxX = x;
                s32 currX = x;
                s32 currY = y;

                struct Glyph {
                    stbtt_fontinfo *currFont;
                    float currFontSize;
                    int bounds[4];
                    int xAdvance;
                    u8 *glyphBmp;
                    int width, height;
                };

                static std::unordered_map<u64, Glyph> s_glyphCache;

                // WyldTube: la caché de glifos crecía sin límite (títulos en muchos
                // idiomas y varios tamaños) hasta agotar el heap. Se vacía al pasar
                // de cierto tamaño o si queda poca memoria.
                static u32 s_heapCheck = 0;
                if (s_glyphCache.size() > 1500 || (s_glyphCache.size() > 64 && (++s_heapCheck & 63) == 0 && hlp::heapFreeBytes() < 640 * 1024)) {
                    for (auto& entry : s_glyphCache)
                        if (entry.second.glyphBmp != nullptr)
                            stbtt_FreeBitmap(entry.second.glyphBmp, nullptr);
                    s_glyphCache.clear();
                    s_glyphCache.rehash(0);
                }

                do {
                    if (maxWidth > 0 && maxWidth < (currX - x))
                        break;

                    u32 currCharacter;
                    ssize_t codepointWidth = decode_utf8(&currCharacter, reinterpret_cast<const u8*>(string));

                    if (codepointWidth <= 0)
                        break;

                    string += codepointWidth;

                    if (currCharacter == '\n') {
                        maxX = std::max(currX, maxX);

                        currX = x;
                        currY += fontSize;

                        continue;
                    }

                    u64 key = (static_cast<u64>(currCharacter) << 32) | static_cast<u64>(monospace) << 31 | static_cast<u64>(std::bit_cast<u32>(fontSize));

                    Glyph *glyph = nullptr;

                    auto it = s_glyphCache.find(key);
                    if (it == s_glyphCache.end()) {
                        /* Cache glyph */
                        glyph = &s_glyphCache.emplace(key, Glyph()).first->second;

                        glyph->currFont = this->pickFont(currCharacter);

                        glyph->currFontSize = stbtt_ScaleForPixelHeight(glyph->currFont, fontSize);

                        stbtt_GetCodepointBitmapBoxSubpixel(glyph->currFont, currCharacter, glyph->currFontSize, glyph->currFontSize,
                                                            0, 0, &glyph->bounds[0], &glyph->bounds[1], &glyph->bounds[2], &glyph->bounds[3]);

                        int yAdvance = 0;
                        stbtt_GetCodepointHMetrics(glyph->currFont, monospace ? 'W' : currCharacter, &glyph->xAdvance, &yAdvance);

                        glyph->glyphBmp = stbtt_GetCodepointBitmap(glyph->currFont, glyph->currFontSize, glyph->currFontSize, currCharacter, &glyph->width, &glyph->height, nullptr, nullptr);
                    } else {
                        /* Use cached glyph */
                        glyph = &it->second;
                    }

                    if (glyph->glyphBmp != nullptr && !std::iswspace(currCharacter) && fontSize > 0 && color.a != 0x0) {

                        auto x = currX + glyph->bounds[0];
                        auto y = currY + glyph->bounds[1];
                        for (s32 bmpY = 0; bmpY < glyph->height; bmpY++) {
                            for (s32 bmpX = 0; bmpX < glyph->width; bmpX++) {
                                auto bmpColor = glyph->glyphBmp[glyph->width * bmpY + bmpX] >> 4;
                                if (bmpColor == 0xF) {
                                    this->setPixel(x + bmpX, y + bmpY, color);
                                } else if (bmpColor != 0x0) {
                                    Color tmpColor = color;
                                    tmpColor.a = bmpColor * (float(tmpColor.a) / 0xF);
                                    this->setPixelBlendDst(x + bmpX, y + bmpY, tmpColor);
                                }
                            }
                        }

                    }

                    currX += static_cast<s32>(glyph->xAdvance * glyph->currFontSize);

                } while (*string != '\0');

                maxX = std::max(currX, maxX);

                return { maxX - x, currY - y };
            }

            /**
             * @brief Limit a strings length and end it with "…"
             *
             * @param string String to truncate
             * @param maxLength Maximum length of string
             */
            std::string limitStringLength(std::string string, bool monospace, float fontSize, s32 maxLength) {
                if (string.size() < 2)
                    return string;

                s32 currX = 0;
                ssize_t strPos = 0;
                ssize_t codepointWidth;

                do {
                    u32 currCharacter;
                    codepointWidth = decode_utf8(&currCharacter, reinterpret_cast<const u8*>(&string[strPos]));

                    if (codepointWidth <= 0)
                        break;

                    strPos += codepointWidth;

                    stbtt_fontinfo *currFont = nullptr;

                    currFont = this->pickFont(currCharacter);

                    float currFontSize = stbtt_ScaleForPixelHeight(currFont, fontSize);

                    int xAdvance = 0, yAdvance = 0;
                    stbtt_GetCodepointHMetrics(currFont, monospace ? 'W' : currCharacter, &xAdvance, &yAdvance);

                    currX += static_cast<s32>(xAdvance * currFontSize);

                } while (string[strPos] != '\0' && string[strPos] != '\n' && currX < maxLength);

                string = string.substr(0, strPos - codepointWidth) + "…";
                string.shrink_to_fit();

                return string;
            }

        private:
            Renderer() {}

            /**
             * @brief Gets the renderer instance
             *
             * @return Renderer
             */
            static Renderer& get() {
                static Renderer renderer;

                return renderer;
            }

            /**
             * @brief Sets the opacity of the layer
             *
             * @param opacity Opacity
             */
            static void setOpacity(float opacity) {
                opacity = std::clamp(opacity, 0.0F, 1.0F);

                Renderer::s_opacity = opacity;
            }

            bool m_initialized = false;
            ViDisplay m_display;
            ViLayer m_layer;
            Event m_vsyncEvent;

            NWindow m_window;
            Framebuffer m_framebuffer;
            void *m_currentFramebuffer = nullptr;
            // WyldTube: memoria del framebuffer, reservada una vez para el lienzo
            // más grande y reutilizada en cada cambio de tamaño.
            static inline void* s_fbPool = nullptr;
            static inline size_t s_fbPoolSize = 0;
            bool m_fbInPool = false;

            std::stack<ScissoringConfig> m_scissoringStack;

            stbtt_fontinfo m_stdFont, m_localFont, m_extFont, m_cjkFont;
            bool m_hasLocalFont = false;
            bool m_hasCjkFont = false;

        public:
            // WyldTube: si alguna de las fuentes cargadas tiene este carácter (para
            // no dibujar cuadros). Antes de iniciar el renderer se da por bueno.
            static bool hasGlyph(u32 character) {
                Renderer& r = get();
                if (!r.m_initialized)
                    return true;
                return stbtt_FindGlyphIndex(&r.m_stdFont, character) ||
                       stbtt_FindGlyphIndex(&r.m_extFont, character) ||
                       (r.m_hasLocalFont && stbtt_FindGlyphIndex(&r.m_localFont, character)) ||
                       (r.m_hasCjkFont && stbtt_FindGlyphIndex(&r.m_cjkFont, character));
            }
        private:
            // WyldTube: fuente para cada carácter: iconos, la normal, la local
            // (coreano por defecto) y, si ninguna lo tiene, la china simplificada.
            stbtt_fontinfo* pickFont(u32 character) {
                if (stbtt_FindGlyphIndex(&this->m_extFont, character))
                    return &this->m_extFont;
                if (stbtt_FindGlyphIndex(&this->m_stdFont, character))
                    return &this->m_stdFont;
                if (this->m_hasLocalFont && stbtt_FindGlyphIndex(&this->m_localFont, character))
                    return &this->m_localFont;
                if (this->m_hasCjkFont && stbtt_FindGlyphIndex(&this->m_cjkFont, character))
                    return &this->m_cjkFont;
                return this->m_hasLocalFont ? &this->m_localFont : &this->m_stdFont;
            }

            static inline float s_opacity = 1.0F;

            /**
             * @brief Get the current framebuffer address
             *
             * @return Framebuffer address
             */
            inline void* getCurrentFramebuffer() {
                return this->m_currentFramebuffer;
            }

            /**
             * @brief Get the next framebuffer address
             *
             * @return Next framebuffer address
             */
            inline void* getNextFramebuffer() {
                return static_cast<u8*>(this->m_framebuffer.buf) + this->getNextFramebufferSlot() * this->getFramebufferSize();
            }

            /**
             * @brief Get the framebuffer size
             *
             * @return Framebuffer size
             */
            inline size_t getFramebufferSize() {
                return this->m_framebuffer.fb_size;
            }

            /**
             * @brief Get the number of framebuffers in use
             *
             * @return Number of framebuffers
             */
            inline size_t getFramebufferCount() {
                return this->m_framebuffer.num_fbs;
            }

            /**
             * @brief Get the currently used framebuffer's slot
             *
             * @return Slot
             */
            inline u8 getCurrentFramebufferSlot() {
                return this->m_window.cur_slot;
            }

            /**
             * @brief Get the next framebuffer's slot
             *
             * @return Next slot
             */
            inline u8 getNextFramebufferSlot() {
                return (this->getCurrentFramebufferSlot() + 1) % this->getFramebufferCount();
            }

            /**
             * @brief Waits for the vsync event
             *
             */
            inline void waitForVSync() {
                eventWait(&this->m_vsyncEvent, UINT64_MAX);
            }

            /**
             * @brief Decodes a x and y coordinate into a offset into the swizzled framebuffer
             *
             * @param x X pos
             * @param y Y Pos
             * @return Offset
             */
            u32 getPixelOffset(s32 x, s32 y) {
                if (!this->m_scissoringStack.empty()) {
                    auto currScissorConfig = this->m_scissoringStack.top();
                    if (x < currScissorConfig.x ||
                        y < currScissorConfig.y ||
                        x > currScissorConfig.x + currScissorConfig.w ||
                        y > currScissorConfig.y + currScissorConfig.h)
                            return UINT32_MAX;
                }

                u32 tmpPos = ((y & 127) / 16) + (x / 32 * 8) + ((y / 16 / 8) * (((cfg::FramebufferWidth / 2) / 16 * 8)));
                tmpPos *= 16 * 16 * 4;

                tmpPos += ((y % 16) / 8) * 512 + ((x % 32) / 16) * 256 + ((y % 8) / 2) * 64 + ((x % 16) / 8) * 32 + (y % 2) * 16 + (x % 8) * 2;

                return tmpPos / 2;
            }

            /**
             * @brief Initializes the renderer and layers
             *
             */
            void init() {

                cfg::LayerPosX = 0;
                cfg::LayerPosY = 0;
                cfg::FramebufferWidth  = cfg::DesiredFramebufferWidth;
                cfg::FramebufferHeight = cfg::DesiredFramebufferHeight;
                cfg::LayerWidth  = cfg::ScreenHeight * (float(cfg::FramebufferWidth) / float(cfg::FramebufferHeight));
                cfg::LayerHeight = cfg::ScreenHeight;

                if (this->m_initialized)
                    return;

                // WyldTube: cada paso se reintenta unas veces (al recrear la capa el
                // servicio puede tardar en soltar la anterior) y, si falla, queda en
                // el registro qué paso fue antes del error del sistema.
                #define WYLD_INIT_TRY(expr) do { \
                    Result _rc = 0; \
                    for (int _try = 0; _try < 5; ++_try) { \
                        _rc = (expr); \
                        if (R_SUCCEEDED(_rc)) break; \
                        svcSleepThread(40'000'000ULL); \
                    } \
                    if (R_FAILED(_rc)) { \
                        resizeLog("init: falla %s = 0x%x", #expr, _rc); \
                        fatalThrow(_rc); \
                    } \
                } while (0)
                tsl::hlp::doWithSmSession([this]{
                    WYLD_INIT_TRY(viInitialize(ViServiceType_Manager));
                    WYLD_INIT_TRY(viOpenDefaultDisplay(&this->m_display));
                    WYLD_INIT_TRY(viGetDisplayVsyncEvent(&this->m_display, &this->m_vsyncEvent));
                    WYLD_INIT_TRY(viCreateManagedLayer(&this->m_display, static_cast<ViLayerFlags>(0), 0, &__nx_vi_layer_id));
                    WYLD_INIT_TRY(viCreateLayer(&this->m_display, &this->m_layer));
                    WYLD_INIT_TRY(viSetLayerScalingMode(&this->m_layer, ViScalingMode_FitToLayer));

                    if (s32 layerZ = 0; R_SUCCEEDED(viGetZOrderCountMax(&this->m_display, &layerZ)) && layerZ > 0)
                        WYLD_INIT_TRY(viSetLayerZ(&this->m_layer, layerZ));

                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Default));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Screenshot));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Recording));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Arbitrary));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_LastFrame));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Null));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_ApplicationForDebug));
                    WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, ViLayerStack_Lcd));
                    //WYLD_INIT_TRY(tsl::hlp::viAddToLayerStack(&this->m_layer, 8));

                    WYLD_INIT_TRY(viSetLayerSize(&this->m_layer, cfg::LayerWidth, cfg::LayerHeight));
                    WYLD_INIT_TRY(viSetLayerPosition(&this->m_layer, cfg::LayerPosX, cfg::LayerPosY));
                    WYLD_INIT_TRY(nwindowCreateFromLayer(&this->m_window, &this->m_layer));
                    // WyldTube: la memoria del framebuffer se reserva la primera vez, para
                    // el lienzo más grande (960x540), y se reutiliza siempre.
                    if (s_fbPool == nullptr) {
                        const size_t poolSize = std::max(hlp::framebufferBytes(960, 540), hlp::framebufferBytes(cfg::FramebufferWidth, cfg::FramebufferHeight));
                        s_fbPool = aligned_alloc(0x1000, poolSize);
                        if (s_fbPool != nullptr)
                            s_fbPoolSize = poolSize;
                        resizeLog("reserva framebuffer %zu KB: %s", poolSize / 1024, s_fbPool ? "ok" : "sin memoria");
                    }
                    auto createFb = [this]() -> Result {
                        if (s_fbPool != nullptr && hlp::framebufferBytes(cfg::FramebufferWidth, cfg::FramebufferHeight) <= s_fbPoolSize) {
                            this->m_fbInPool = true;
                            return hlp::framebufferCreateInPool(&this->m_framebuffer, &this->m_window, cfg::FramebufferWidth, cfg::FramebufferHeight, s_fbPool, s_fbPoolSize);
                        }
                        this->m_fbInPool = false;
                        return framebufferCreate(&this->m_framebuffer, &this->m_window, cfg::FramebufferWidth, cfg::FramebufferHeight, PIXEL_FORMAT_RGBA_4444, 2);
                    };
                    Result fbRc = createFb();
                    // WyldTube: si el lienzo grande no se puede crear, se vuelve a la
                    // franja en vez de dar un error del sistema.
                    if (R_FAILED(fbRc) && (cfg::FramebufferWidth != 448 || cfg::FramebufferHeight != 720)) {
                        resizeLog("  framebufferCreate %ux%u=0x%x: se vuelve a la franja", cfg::FramebufferWidth, cfg::FramebufferHeight, fbRc);
                        cfg::LastResizeFailed = true;
                        cfg::FramebufferWidth = cfg::DesiredFramebufferWidth = 448;
                        cfg::FramebufferHeight = cfg::DesiredFramebufferHeight = 720;
                        cfg::LayerWidth = cfg::ScreenHeight * (float(cfg::FramebufferWidth) / float(cfg::FramebufferHeight));
                        viSetLayerSize(&this->m_layer, cfg::LayerWidth, cfg::LayerHeight);
                        fbRc = createFb();
                    }
                    WYLD_INIT_TRY(fbRc = R_SUCCEEDED(fbRc) ? fbRc : createFb());
                    WYLD_INIT_TRY(setInitialize());
                    WYLD_INIT_TRY(this->initFonts());
                    setExit();
                });
                #undef WYLD_INIT_TRY

                this->m_initialized = true;
            }

            /**
             * @brief Exits the renderer and layer
             *
             */
            void exit() {
                if (!this->m_initialized)
                    return;

                if (this->m_fbInPool)
                    hlp::framebufferCloseInPool(&this->m_framebuffer);
                else
                    framebufferClose(&this->m_framebuffer);
                this->m_fbInPool = false;
                nwindowClose(&this->m_window);
                viDestroyManagedLayer(&this->m_layer);
                viCloseDisplay(&this->m_display);
                eventClose(&this->m_vsyncEvent);
                viExit();
            }

            /**
             * @brief Initializes Nintendo's shared fonts. Default and Extended
             *
             * @return Result
             */
            Result initFonts() {
                static PlFontData stdFontData, localFontData, extFontData;

                // Nintendo's default font
                TSL_R_TRY(plGetSharedFontByType(&stdFontData, PlSharedFontType_Standard));

                u8 *fontBuffer = reinterpret_cast<u8*>(stdFontData.address);
                stbtt_InitFont(&this->m_stdFont, fontBuffer, stbtt_GetFontOffsetForIndex(fontBuffer, 0));

                u64 languageCode;
                if (R_SUCCEEDED(setGetSystemLanguage(&languageCode))) {
                    // Check if need localization font
                    SetLanguage setLanguage;
                    TSL_R_TRY(setMakeLanguage(languageCode, &setLanguage));
                    this->m_hasLocalFont = true;
                    switch (setLanguage) {
                    case SetLanguage_ZHCN:
                    case SetLanguage_ZHHANS:
                        TSL_R_TRY(plGetSharedFontByType(&localFontData, PlSharedFontType_ChineseSimplified));
                        break;
                    case SetLanguage_KO:
                        TSL_R_TRY(plGetSharedFontByType(&localFontData, PlSharedFontType_KO));
                        break;
                    case SetLanguage_ZHTW:
                    case SetLanguage_ZHHANT:
                        TSL_R_TRY(plGetSharedFontByType(&localFontData, PlSharedFontType_ChineseTraditional));
                        break;
                    default:
                        // WyldTube: el coreano como respaldo (títulos de YouTube).
                        this->m_hasLocalFont = R_SUCCEEDED(plGetSharedFontByType(&localFontData, PlSharedFontType_KO));
                        break;
                    }

                    if (this->m_hasLocalFont) {
                        fontBuffer = reinterpret_cast<u8*>(localFontData.address);
                        stbtt_InitFont(&this->m_localFont, fontBuffer, stbtt_GetFontOffsetForIndex(fontBuffer, 0));
                    }
                }

                // WyldTube: china simplificada como último respaldo (memoria
                // compartida del sistema, no gasta heap).
                {
                    static PlFontData cjkFontData;
                    this->m_hasCjkFont = R_SUCCEEDED(plGetSharedFontByType(&cjkFontData, PlSharedFontType_ChineseSimplified));
                    if (this->m_hasCjkFont) {
                        fontBuffer = reinterpret_cast<u8*>(cjkFontData.address);
                        stbtt_InitFont(&this->m_cjkFont, fontBuffer, stbtt_GetFontOffsetForIndex(fontBuffer, 0));
                    }
                }

                // Nintendo's extended font containing a bunch of icons
                TSL_R_TRY(plGetSharedFontByType(&extFontData, PlSharedFontType_NintendoExt));

                fontBuffer = reinterpret_cast<u8*>(extFontData.address);
                stbtt_InitFont(&this->m_extFont, fontBuffer, stbtt_GetFontOffsetForIndex(fontBuffer, 0));

                return 0;
            }

            /**
             * @brief Start a new frame
             * @warning Don't call this more than once before calling \ref endFrame
             */
            inline void startFrame() {
                this->m_currentFramebuffer = framebufferBegin(&this->m_framebuffer, nullptr);
            }

            /**
             * @brief End the current frame
             * @warning Don't call this before calling \ref startFrame once
             */
            inline void endFrame() {
                this->waitForVSync();
                framebufferEnd(&this->m_framebuffer);

                this->m_currentFramebuffer = nullptr;
            }
        };

    }

    // Elements

    namespace elm {

        enum class TouchEvent {
            Touch,
            Hold,
            Scroll,
            Release
        };

        /**
         * @brief The top level Element of the libtesla UI library
         * @note When creating your own elements, extend from this or one of it's sub classes
         */
        class Element {
        public:
            Element() {}
            virtual ~Element() { }

            /**
             * @brief Handles focus requesting
             * @note This function should return the element to focus.
             *       When this element should be focused, return `this`.
             *       When one of it's child should be focused, return `this->child->requestFocus(oldFocus, direction)`
             *       When this element is not focusable, return `nullptr`
             *
             * @param oldFocus Previously focused element
             * @param direction Direction in which focus moved. \ref FocusDirection::None is passed for the initial load
             * @return Element to focus
             */
            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) {
                return nullptr;
            }

            /**
             * @brief Function called when a joycon button got pressed
             *
             * @param keys Keys pressed in the last frame
             * @return true when button press has been consumed
             * @return false when button press should be passed on to the parent
             */
            virtual bool onClick(u64 keys) {
                return m_clickListener(keys);
            }

            /**
             * @brief Called once per frame with the latest HID inputs
             *
             * @param keysDown Buttons pressed in the last frame
             * @param keysHeld Buttons held down longer than one frame
             * @param touchInput Last touch position
             * @param leftJoyStick Left joystick position
             * @param rightJoyStick Right joystick position
             * @return Weather or not the input has been consumed
             */
            virtual bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState &touchPos, HidAnalogStickState joyStickPosLeft, HidAnalogStickState joyStickPosRight) {
                return false;
            }

            /**
             * @brief Function called when the element got touched
             * @todo Not yet implemented
             *
             * @param x X pos
             * @param y Y pos
             * @return true when touch input has been consumed
             * @return false when touch input should be passed on to the parent
             */
            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) {
                return false;
            }

            /**
             * @brief Called once per frame to draw the element
             * @warning Do not call this yourself. Use \ref Element::frame(gfx::Renderer *renderer)
             *
             * @param renderer Renderer
             */
            virtual void draw(gfx::Renderer *renderer) = 0;

            /**
             * @brief Called when the underlying Gui gets created and after calling \ref Gui::invalidate() to calculate positions and boundaries of the element
             * @warning Do not call this yourself. Use \ref Element::invalidate()
             *
             * @param parentX Parent X pos
             * @param parentY Parent Y pos
             * @param parentWidth Parent Width
             * @param parentHeight Parent Height
             */
            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) = 0;

            /**
             * @brief Draws highlighting and the element itself
             * @note When drawing children of a element in \ref Element::draw(gfx::Renderer *renderer), use `this->child->frame(renderer)` instead of calling draw directly
             *
             * @param renderer
             */
            void frame(gfx::Renderer *renderer) {
                renderer->enableScissoring(0, 0, tsl::cfg::FramebufferWidth, tsl::cfg::FramebufferHeight);

                if (this->m_focused)
                    this->drawFocusBackground(renderer);

                renderer->disableScissoring();

                this->draw(renderer);

                renderer->enableScissoring(0, 0, tsl::cfg::FramebufferWidth, tsl::cfg::FramebufferHeight);

                if (this->m_focused)
                    this->drawHighlight(renderer);

                renderer->disableScissoring();
            }

            /**
             * @brief Forces a layout recreation of a element
             *
             */
            void invalidate() {
                const auto& parent = this->getParent();

                if (parent == nullptr)
                    this->layout(0, 0, cfg::FramebufferWidth, cfg::FramebufferHeight);
                else
                    this->layout(ELEMENT_BOUNDS(parent));
            }

            /**
             * @brief Shake the highlight in the given direction to signal that the focus cannot move there
             *
             * @param direction Direction to shake highlight in
             */
            void shakeHighlight(FocusDirection direction) {
                this->m_highlightShaking = true;
                this->m_highlightShakingDirection = direction;
                this->m_highlightShakingStartTime = std::chrono::system_clock::now();
            }

            /**
             * @brief Triggers the blue click animation to signal a element has been clicked on
             *
             */
            void triggerClickAnimation() {
                this->m_clickAnimationProgress = tsl::style::ListItemHighlightLength;
            }

            /**
             * @brief Resets the click animation progress, canceling the animation
             */
            void resetClickAnimation() {
                this->m_clickAnimationProgress = 0;
            }

            /**
             * @brief Draws the blue highlight animation when clicking on a button
             * @note Override this if you have a element that e.g requires a non-rectangular animation or a different color
             *
             * @param renderer Renderer
             */
            virtual void drawClickAnimation(gfx::Renderer *renderer) {
                Color animColor = tsl::style::color::ColorClickAnimation;
                u8 saturation = tsl::style::ListItemHighlightSaturation * (float(this->m_clickAnimationProgress) / float(tsl::style::ListItemHighlightLength));

                animColor.g = saturation;
                animColor.b = saturation;

                renderer->drawRect(ELEMENT_BOUNDS(this), a(animColor));
            }

            /**
             * @brief Draws the back background when a element is highlighted
             * @note Override this if you have a element that e.g requires a non-rectangular focus
             *
             * @param renderer Renderer
             */
            virtual void drawFocusBackground(gfx::Renderer *renderer) {
                renderer->drawRect(ELEMENT_BOUNDS(this), a(0xF000));

                if (this->m_clickAnimationProgress > 0) {
                    this->drawClickAnimation(renderer);
                    this->m_clickAnimationProgress--;
                }
            }

            /**
             * @brief Draws the blue boarder when a element is highlighted
             * @note Override this if you have a element that e.g requires a non-rectangular focus
             *
             * @param renderer Renderer
             */
            virtual void drawHighlight(gfx::Renderer *renderer) {
                static float counter = 0;
                const float progress = (std::sin(counter) + 1) / 2;
                Color highlightColor = {   static_cast<u8>((0x2 - 0x8) * progress + 0x8),
                                                static_cast<u8>((0x8 - 0xF) * progress + 0xF),
                                                static_cast<u8>((0xC - 0xF) * progress + 0xF),
                                                0xF };

                counter += 0.1F;

                s32 x = 0, y = 0;

                if (this->m_highlightShaking) {
                    auto t = (std::chrono::system_clock::now() - this->m_highlightShakingStartTime);
                    if (t >= 100ms)
                        this->m_highlightShaking = false;
                    else {
                        s32 amplitude = std::rand() % 5 + 5;

                        switch (this->m_highlightShakingDirection) {
                            case FocusDirection::Up:
                                y -= shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Down:
                                y += shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Left:
                                x -= shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Right:
                                x += shakeAnimation(t, amplitude);
                                break;
                            default:
                                break;
                        }

                        x = std::clamp(x, -amplitude, amplitude);
                        y = std::clamp(y, -amplitude, amplitude);
                    }
                }

                renderer->drawRect(this->getX() + x - 4, this->getY() + y - 4, this->getWidth() + 8, 4, a(highlightColor));
                renderer->drawRect(this->getX() + x - 4, this->getY() + y + this->getHeight(), this->getWidth() + 8, 4, a(highlightColor));
                renderer->drawRect(this->getX() + x - 4, this->getY() + y, 4, this->getHeight(), a(highlightColor));
                renderer->drawRect(this->getX() + x + this->getWidth(), this->getY() + y, 4, this->getHeight(), a(highlightColor));

            }

            /**
             * @brief Sets the boundaries of this view
             *
             * @param x Start X pos
             * @param y Start Y pos
             * @param width Width
             * @param height Height
             */
            void setBoundaries(s32 x, s32 y, s32 width, s32 height) {
                this->m_x = x;
                this->m_y = y;
                this->m_width = width;
                this->m_height = height;
            }

            /**
             * @brief Adds a click listener to the element
             *
             * @param clickListener Click listener called with keys that were pressed last frame. Callback should return true if keys got consumed
             */
            virtual void setClickListener(std::function<bool(u64 keys)> clickListener) {
                this->m_clickListener = clickListener;
            }

            /**
             * @brief Gets the element's X position
             *
             * @return X position
             */
            inline s32 getX() { return this->m_x; }
            /**
             * @brief Gets the element's Y position
             *
             * @return Y position
             */
            inline s32 getY() { return this->m_y; }
            /**
             * @brief Gets the element's Width
             *
             * @return Width
             */
            inline s32 getWidth() { return this->m_width;  }
            /**
             * @brief Gets the element's Height
             *
             * @return Height
             */
            inline s32 getHeight() { return this->m_height; }

            inline s32 getTopBound() { return this->getY(); }
            inline s32 getLeftBound() { return this->getX(); }
            inline s32 getRightBound() { return this->getX() + this->getWidth(); }
            inline s32 getBottomBound() { return this->getY() + this->getHeight(); }

            /**
             * @brief Check if the coordinates are in the elements bounds
             *
             * @return true if coordinates are in bounds, false otherwise
             */
            bool inBounds(s32 touchX, s32 touchY) {
                return touchX >= this->getLeftBound() && touchX <= this->getRightBound() && touchY >= this->getTopBound() && touchY <= this->getBottomBound();
            }

            /**
             * @brief Sets the element's parent
             * @note This is required to handle focus and button downpassing properly
             *
             * @param parent Parent
             */
            inline void setParent(Element *parent) { this->m_parent = parent; }

            /**
             * @brief Get the element's parent
             *
             * @return Parent
             */
            inline Element* getParent() { return this->m_parent; }

            /**
             * @brief Marks this element as focused or unfocused to draw the highlight
             *
             * @param focused Focused
             */
            virtual inline void setFocused(bool focused) {
                this->m_focused = focused;
                this->m_clickAnimationProgress = 0;
            }


            static InputMode getInputMode() { return Element::s_inputMode; }

            static void setInputMode(InputMode mode) { Element::s_inputMode = mode; }

        protected:
            constexpr static inline auto a = &gfx::Renderer::a;
            bool m_focused = false;
            u8 m_clickAnimationProgress = 0;

            // Highlight shake animation
            bool m_highlightShaking = false;
            std::chrono::system_clock::time_point m_highlightShakingStartTime;
            FocusDirection m_highlightShakingDirection;

            static inline InputMode s_inputMode;

            /**
             * @brief Shake animation callculation based on a damped sine wave
             *
             * @param t Passed time
             * @param a Amplitude
             * @return Damped sine wave output
             */
            int shakeAnimation(std::chrono::system_clock::duration t, float a) {
                float w = 0.2F;
                float tau = 0.05F;

                int t_ = t.count() / 1'000'000;

                return roundf(a * exp(-(tau * t_) * sin(w * t_)));
            }

        private:
            friend class Gui;

            s32 m_x = 0, m_y = 0, m_width = 0, m_height = 0;
            Element *m_parent = nullptr;

            std::function<bool(u64 keys)> m_clickListener = [](u64) { return false; };

        };

        /**
         * @brief A Element that exposes the renderer directly to draw custom views easily
         */
        class CustomDrawer : public Element {
        public:
            /**
             * @brief Constructor
             * @note This element should only be used to draw static things the user cannot interact with e.g info text, images, etc.
             *
             * @param renderFunc Callback that will be called once every frame to draw this view
             */
            CustomDrawer(std::function<void(gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h)> renderFunc) : Element(), m_renderFunc(renderFunc) {}
            virtual ~CustomDrawer() {}

            virtual void draw(gfx::Renderer* renderer) override {
                renderer->enableScissoringInside(ELEMENT_BOUNDS(this));
                this->m_renderFunc(renderer, ELEMENT_BOUNDS(this));
                renderer->disableScissoring();
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {

            }

        private:
            std::function<void(gfx::Renderer*, s32 x, s32 y, s32 w, s32 h)> m_renderFunc;
        };


        /**
         * @brief The base frame which can contain another view
         *
         */
        class OverlayFrame : public Element {
        public:
            /**
             * @brief Constructor
             *
             * @param title Name of the Overlay drawn bolt at the top
             * @param subtitle Subtitle drawn bellow the title e.g version number
             */
            OverlayFrame(const std::string& title, const std::string& subtitle) : Element(), m_title(title), m_subtitle(subtitle) {}
            virtual ~OverlayFrame() {
                if (this->m_contentElement != nullptr)
                    delete this->m_contentElement;
            }

            virtual void draw(gfx::Renderer *renderer) override {
                renderer->fillScreen(a(tsl::style::color::ColorFrameBackground));
                renderer->drawRect(tsl::cfg::FramebufferWidth - 1, 0, 1, tsl::cfg::FramebufferHeight, a(0xF222));

                renderer->drawString(this->m_title.c_str(), false, 20, 50, 30, a(tsl::style::color::ColorText));
                renderer->drawString(this->m_subtitle.c_str(), false, 20, 70, 15, a(tsl::style::color::ColorDescription));

                renderer->drawRect(15, tsl::cfg::FramebufferHeight - 73, tsl::cfg::FramebufferWidth - 30, 1, a(tsl::style::color::ColorText));

                renderer->drawString("\uE0E1  Back     \uE0E0  OK", false, 30, 693, 23, a(tsl::style::color::ColorText));

                if (this->m_contentElement != nullptr)
                    this->m_contentElement->frame(renderer);
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                this->setBoundaries(parentX, parentY, parentWidth, parentHeight);

                if (this->m_contentElement != nullptr) {
                    this->m_contentElement->setBoundaries(parentX + 35, parentY + 125, parentWidth - 85, parentHeight - 73 - 125);
                    this->m_contentElement->invalidate();
                }
            }

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) override {
                if (this->m_contentElement != nullptr)
                    return this->m_contentElement->requestFocus(oldFocus, direction);
                else
                    return nullptr;
            }

            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) {
                // Discard touches outside bounds
                if (!this->m_contentElement->inBounds(currX, currY))
                    return false;

                if (this->m_contentElement != nullptr)
                    return this->m_contentElement->onTouch(event, currX, currY, prevX, prevY, initialX, initialY);
                else return false;
            }

            /**
             * @brief Sets the content of the frame
             *
             * @param content Element
             */
            void setContent(Element *content) {
                if (this->m_contentElement != nullptr)
                    delete this->m_contentElement;

                this->m_contentElement = content;

                if (content != nullptr) {
                    this->m_contentElement->setParent(this);
                    this->invalidate();
                }
            }

            /**
             * @brief Changes the title of the menu
             *
             * @param title Title to change to
             */
            void setTitle(const std::string &title) {
                this->m_title = title;
            }

            /**
             * @brief Changes the subtitle of the menu
             *
             * @param title Subtitle to change to
             */
            void setSubtitle(const std::string &subtitle) {
                this->m_subtitle = subtitle;
            }

        protected:
            Element *m_contentElement = nullptr;

            std::string m_title, m_subtitle;
        };

        /**
         * @brief The base frame which can contain another view with a customizable header
         *
         */
        class HeaderOverlayFrame : public Element {
        public:
            HeaderOverlayFrame(u16 headerHeight = 175) : Element(), m_headerHeight(headerHeight) {}
            virtual ~HeaderOverlayFrame() {
                if (this->m_contentElement != nullptr)
                    delete this->m_contentElement;

                if (this->m_header != nullptr)
                    delete this->m_header;
            }

            virtual void draw(gfx::Renderer *renderer) override {
                renderer->fillScreen(a(tsl::style::color::ColorFrameBackground));
                renderer->drawRect(tsl::cfg::FramebufferWidth - 1, 0, 1, tsl::cfg::FramebufferHeight, a(0xF222));

                renderer->drawRect(15, tsl::cfg::FramebufferHeight - 73, tsl::cfg::FramebufferWidth - 30, 1, a(tsl::style::color::ColorText));

                renderer->drawString("\uE0E1  Back     \uE0E0  OK", false, 30, 693, 23, a(tsl::style::color::ColorText));

                if (this->m_header != nullptr)
                    this->m_header->frame(renderer);

                if (this->m_contentElement != nullptr)
                    this->m_contentElement->frame(renderer);
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                this->setBoundaries(parentX, parentY, parentWidth, parentHeight);

                if (this->m_contentElement != nullptr) {
                    this->m_contentElement->setBoundaries(parentX + 35, parentY + this->m_headerHeight, parentWidth - 85, parentHeight - 73 - this->m_headerHeight);
                    this->m_contentElement->invalidate();
                }

                if (this->m_header != nullptr) {
                    this->m_header->setBoundaries(parentX, parentY, parentWidth, this->m_headerHeight);
                    this->m_header->invalidate();
                }
            }

            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) {
                // Discard touches outside bounds
                if (!this->m_contentElement->inBounds(currX, currY))
                    return false;

                if (this->m_contentElement != nullptr)
                    return this->m_contentElement->onTouch(event, currX, currY, prevX, prevY, initialX, initialY);
                else return false;
            }

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) override {
                if (this->m_contentElement != nullptr)
                    return this->m_contentElement->requestFocus(oldFocus, direction);
                else
                    return nullptr;
            }

            /**
             * @brief Sets the content of the frame
             *
             * @param content Element
             */
            void setContent(Element *content) {
                if (this->m_contentElement != nullptr)
                    delete this->m_contentElement;

                this->m_contentElement = content;

                if (content != nullptr) {
                    this->m_contentElement->setParent(this);
                    this->invalidate();
                }
            }

            /**
             * @brief Sets the header of the frame
             *
             * @param header Header custom drawer
             */
            void setHeader(CustomDrawer *header) {
                if (this->m_header != nullptr)
                    delete this->m_header;

                this->m_header = header;

                if (header != nullptr) {
                    this->m_header->setParent(this);
                    this->invalidate();
                }
            }

        protected:
            Element *m_contentElement = nullptr;
            CustomDrawer *m_header = nullptr;

            u16 m_headerHeight;
        };

        /**
         * @brief Single color rectangle element mainly used for debugging to visualize boundaries
         *
         */
        class DebugRectangle : public Element {
        public:
            /**
             * @brief Constructor
             *
             * @param color Color of the rectangle
             */
            DebugRectangle(Color color) : Element(), m_color(color) {}
            virtual ~DebugRectangle() {}

            virtual void draw(gfx::Renderer *renderer) override {
                renderer->drawRect(ELEMENT_BOUNDS(this), a(this->m_color));
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {}

        private:
            Color m_color;
        };


        /**
         * @brief A List containing list items
         *
         */
        class List : public Element {
        public:
            /**
             * @brief Constructor
             *
             */
            List() : Element() {}
            virtual ~List() {
                for (auto& item : this->m_items)
                    delete item;
            }

            virtual void draw(gfx::Renderer *renderer) override {
                if (this->m_clearList) {
                    for (auto& item : this->m_items)
                        delete item;

                    this->m_items.clear();
                    this->m_offset = 0;
                    this->m_focusedIndex = 0;
                    this->invalidate();
                    this->m_clearList = false;
                }

                for (auto [index, element] : this->m_itemsToAdd) {
                    element->invalidate();
                    if (index >= 0 && (this->m_items.size() > static_cast<size_t>(index))) {
                        const auto& it = this->m_items.cbegin() + static_cast<size_t>(index);
                        this->m_items.insert(it, element);
                    } else {
                        this->m_items.push_back(element);
                    }
                    this->invalidate();
                    this->updateScrollOffset();
                }
                this->m_itemsToAdd.clear();

                for (auto element : this->m_itemsToRemove) {
                    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
                        if (*it == element) {
                            this->m_items.erase(it);
                            if (this->m_focusedIndex >= (it - this->m_items.cbegin())) {
                                this->m_focusedIndex--;
                            }
                            this->invalidate();
                            this->updateScrollOffset();
                            delete element;
                            break;
                        }
                    }
                }
                this->m_itemsToRemove.clear();

                renderer->enableScissoring(this->getLeftBound(), this->getTopBound() - 5, this->getWidth(), this->getHeight() + 4);

                for (auto &entry : this->m_items) {
                    if (entry->getBottomBound() > this->getTopBound() && entry->getTopBound() < this->getBottomBound()) {
                        entry->frame(renderer);
                    }
                }

                renderer->disableScissoring();

                if (this->m_listHeight > this->getHeight()) {
                    float scrollbarHeight = static_cast<float>(this->getHeight() * this->getHeight()) / this->m_listHeight;
                    float scrollbarOffset = (static_cast<double>(this->m_offset)) / static_cast<double>(this->m_listHeight - this->getHeight()) * (this->getHeight() - std::ceil(scrollbarHeight));

                    renderer->drawRect(this->getRightBound() + 10, this->getY() + scrollbarOffset, 5, scrollbarHeight - 50, a(tsl::style::color::ColorHandle));
                    renderer->drawCircle(this->getRightBound() + 12, this->getY() + scrollbarOffset, 2, true, a(tsl::style::color::ColorHandle));
                    renderer->drawCircle(this->getRightBound() + 12, this->getY() + scrollbarOffset + scrollbarHeight - 50, 2, true, a(tsl::style::color::ColorHandle));

                    float prevOffset = this->m_offset;

                    if (Element::getInputMode() == InputMode::Controller)
                        this->m_offset += ((this->m_nextOffset) - this->m_offset) * 0.1F;
                    else if (Element::getInputMode() == InputMode::TouchScroll)
                        this->m_offset += ((this->m_nextOffset) - this->m_offset);

                    if (static_cast<u32>(prevOffset) != static_cast<u32>(this->m_offset))
                        this->invalidate();
                }

            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                s32 y = this->getY() - this->m_offset;

                this->m_listHeight = 0;
                for (auto &entry : this->m_items)
                    this->m_listHeight += entry->getHeight();

                for (auto &entry : this->m_items) {
                    entry->setBoundaries(this->getX(), y, this->getWidth(), entry->getHeight());
                    entry->invalidate();
                    y += entry->getHeight();
                }
            }

            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) {
                bool handled = false;

                // Discard touches out of bounds
                if (!this->inBounds(currX, currY))
                    return false;

                // Direct touches to all children
                for (auto &item : this->m_items)
                    handled |= item->onTouch(event, currX, currY, prevX, prevY, initialX, initialY);

                if (handled)
                    return true;

                // Handle scrolling
                if (event != TouchEvent::Release && Element::getInputMode() == InputMode::TouchScroll) {
                    if (prevX != 0 && prevY != 0)
                        this->m_nextOffset += (prevY - currY);

                    if (this->m_nextOffset < 0)
                        this->m_nextOffset = 0;

                    if (this->m_nextOffset > (this->m_listHeight - this->getHeight()) + 50)
                        this->m_nextOffset = (this->m_listHeight - this->getHeight() + 50);

                    return true;
                }

                return false;
            }

            /**
             * @brief Adds a new item to the list before the next frame starts
             *
             * @param element Element to add
             * @param index Index in the list where the item should be inserted. -1 or greater list size will insert it at the end
             * @param height Height of the element. Don't set this parameter for libtesla to try and figure out the size based on the type
             */
            void addItem(Element *element, u16 height = 0, ssize_t index = -1) {
                if (element != nullptr) {
                    if (height != 0)
                        element->setBoundaries(this->getX(), this->getY(), this->getWidth(), height);

                    element->setParent(this);
                    element->invalidate();

                    this->m_itemsToAdd.emplace_back(index, element);
                }
            }

            /**
             * @brief Removes an item form the list and deletes it
             * @note Item will only be deleted if it was found in the list
             *
             * @param element Element to remove from list. Call \ref Gui::removeFocus before.
             */
            virtual void removeItem(Element *element) {
                if (element != nullptr)
                    this->m_itemsToRemove.emplace_back(element);
            }

            /**
             * @brief Try to remove an item from the list
             *
             * @param index Index of element in list. Call \ref Gui::removeFocus before.
             */
            virtual void removeIndex(size_t index) {
                if (index < this->m_items.size())
                    removeItem(this->m_items[index]);
            }

            /**
             * @brief Removes all children from the list later on
             * @warning When clearing a list, make sure none of the its children are focused. Call \ref Gui::removeFocus before.
             */
            void clear() {
                this->m_clearList = true;
            }

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) override {
                Element *newFocus = nullptr;

                if (this->m_clearList || this->m_itemsToAdd.size() > 0)
                    return nullptr;

                if (direction == FocusDirection::None) {
                    u16 i = 0;

                    if (oldFocus == nullptr) {
                        s32 elementHeight = 0;
                        while (elementHeight < this->m_offset && i < this->m_items.size() - 1) {
                            i++;
                            elementHeight += this->m_items[i]->getHeight();
                        }
                    }

                    for (; i < this->m_items.size(); i++) {
                        newFocus = this->m_items[i]->requestFocus(oldFocus, direction);

                        if (newFocus != nullptr) {
                            this->m_focusedIndex = i;

                            this->updateScrollOffset();
                            return newFocus;
                        }
                    }
                } else {
                    if (direction == FocusDirection::Down) {

                        for (u16 i = this->m_focusedIndex + 1; i < this->m_items.size(); i++) {
                            newFocus = this->m_items[i]->requestFocus(oldFocus, direction);

                            if (newFocus != nullptr && newFocus != oldFocus) {
                                this->m_focusedIndex = i;

                                this->updateScrollOffset();
                                return newFocus;
                            }
                        }

                        return oldFocus;
                    } else if (direction == FocusDirection::Up) {
                        if (this->m_focusedIndex > 0) {

                            for (u16 i = this->m_focusedIndex - 1; i >= 0; i--) {
                                if (i > this->m_items.size() || this->m_items[i] == nullptr)
                                    return oldFocus;
                                else
                                    newFocus = this->m_items[i]->requestFocus(oldFocus, direction);

                                if (newFocus != nullptr && newFocus != oldFocus) {
                                    this->m_focusedIndex = i;

                                    this->updateScrollOffset();
                                    return newFocus;
                                }
                            }
                        }

                        return oldFocus;
                    }
                }

                return oldFocus;
            }

            /**
             * @brief Gets the item at the index in the list
             *
             * @param index Index position in list
             * @return Element from list. nullptr for if the index is out of bounds
             */
            virtual Element* getItemAtIndex(u32 index) {
                if (this->m_items.size() <= index)
                    return nullptr;

                return this->m_items[index];
            }

            /**
             * @brief Gets the index in the list of the element passed in
             *
             * @param element Element to check
             * @return Index in list. -1 for if the element isn't a member of the list
             */
            virtual s32 getIndexInList(Element *element) {
                auto it = std::find(this->m_items.begin(), this->m_items.end(), element);

                if (it == this->m_items.end())
                    return -1;

                return it - this->m_items.begin();
            }

            virtual void setFocusedIndex(u32 index) {
                if (this->m_items.size() > index) {
                    m_focusedIndex = index;
                    this->updateScrollOffset();
                }
            }

        protected:
            std::vector<Element*> m_items;
            u16 m_focusedIndex = 0;

            float m_offset = 0, m_nextOffset = 0;
            s32 m_listHeight = 0;

            bool m_clearList = false;
            std::vector<Element *> m_itemsToRemove;
            std::vector<std::pair<ssize_t, Element *>> m_itemsToAdd;

        private:

            virtual void updateScrollOffset() {
                if (this->getInputMode() != InputMode::Controller)
                    return;

                if (this->m_listHeight <= this->getHeight()) {
                    this->m_nextOffset = 0;
                    this->m_offset = 0;

                    return;
                }

                this->m_nextOffset = 0;
                for (u16 i = 0; i < this->m_focusedIndex; i++)
                    this->m_nextOffset += this->m_items[i]->getHeight();

                this->m_nextOffset -= this->getHeight() / 3;

                if (this->m_nextOffset < 0)
                    this->m_nextOffset = 0;

                if (this->m_nextOffset > (this->m_listHeight - this->getHeight()) + 50)
                    this->m_nextOffset = (this->m_listHeight - this->getHeight() + 50);
            }
        };

        /**
         * @brief A item that goes into a list
         *
         */
        class ListItem : public Element {
        public:
            /**
             * @brief Constructor
             *
             * @param text Initial description text
             */
            ListItem(const std::string& text, const std::string& value = "")
                : Element(), m_text(text), m_value(value) {
            }
            virtual ~ListItem() {}

            virtual void draw(gfx::Renderer *renderer) override {
                if (this->m_touched && Element::getInputMode() == InputMode::Touch) {
                    renderer->drawRect(ELEMENT_BOUNDS(this), a(tsl::style::color::ColorClickAnimation));
                }

                if (this->m_maxWidth == 0) {
                    if (this->m_value.length() > 0) {
                        auto [valueWidth, valueHeight] = renderer->drawString(this->m_value.c_str(), false, 0, 0, 20, tsl::style::color::ColorTransparent);
                        this->m_maxWidth = this->getWidth() - valueWidth - 70;
                    } else {
                        this->m_maxWidth = this->getWidth() - 40;
                    }

                    auto [width, height] = renderer->drawString(this->m_text.c_str(), false, 0, 0, 23, tsl::style::color::ColorTransparent);
                    this->m_trunctuated = width > this->m_maxWidth;

                    if (this->m_trunctuated) {
                        this->m_scrollText = this->m_text + "        ";
                        auto [width, height] = renderer->drawString(this->m_scrollText.c_str(), false, 0, 0, 23, tsl::style::color::ColorTransparent);
                        this->m_scrollText += this->m_text;
                        this->m_textWidth = width;
                        this->m_ellipsisText = renderer->limitStringLength(this->m_text, false, 22, this->m_maxWidth);
                    } else {
                        this->m_textWidth = width;
                    }
                }

                renderer->drawRect(this->getX(), this->getY(), this->getWidth(), 1, a(tsl::style::color::ColorFrame));
                renderer->drawRect(this->getX(), this->getTopBound(), this->getWidth(), 1, a(tsl::style::color::ColorFrame));

                if (this->m_trunctuated) {
                    if (this->m_focused) {
                        renderer->enableScissoring(this->getX(), this->getY(), this->m_maxWidth + 40, this->getHeight());
                        renderer->drawString(this->m_scrollText.c_str(), false, this->getX() + 20 - this->m_scrollOffset, this->getY() + 45, 23, tsl::style::color::ColorText);
                        renderer->disableScissoring();
                        if (this->m_scrollAnimationCounter == 90) {
                            if (this->m_scrollOffset == this->m_textWidth) {
                                this->m_scrollOffset = 0;
                                this->m_scrollAnimationCounter = 0;
                            } else {
                                this->m_scrollOffset++;
                            }
                        } else {
                            this->m_scrollAnimationCounter++;
                        }
                    } else {
                        renderer->drawString(this->m_ellipsisText.c_str(), false, this->getX() + 20, this->getY() + 45, 23, a(tsl::style::color::ColorText));
                    }
                } else {
                    renderer->drawString(this->m_text.c_str(), false, this->getX() + 20, this->getY() + 45, 23, a(tsl::style::color::ColorText));
                }

                renderer->drawString(this->m_value.c_str(), false, this->getX() + this->m_maxWidth + 45, this->getY() + 45, 20, this->m_faint ? a(tsl::style::color::ColorDescription) : a(tsl::style::color::ColorHighlight));
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                this->setBoundaries(this->getX(), this->getY(), this->getWidth(), tsl::style::ListItemDefaultHeight);
            }

            virtual bool onClick(u64 keys) override {
                if (keys & HidNpadButton_A)
                    this->triggerClickAnimation();
                else if (keys & (HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight))
                    this->m_clickAnimationProgress = 0;

                return Element::onClick(keys);
            }


            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) override {
                if (event == TouchEvent::Touch)
                    this->m_touched = this->inBounds(currX, currY);

                if (event == TouchEvent::Release && this->m_touched) {
                    this->m_touched = false;

                    if (Element::getInputMode() == InputMode::Touch) {
                        bool handled = this->onClick(HidNpadButton_A);

                        this->m_clickAnimationProgress = 0;
                        return handled;
                    }
                }


                return false;
            }


            virtual void setFocused(bool state) override {
                this->m_scroll = false;
                this->m_scrollOffset = 0;
                this->m_scrollAnimationCounter = 0;
                Element::setFocused(state);
            }

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) override {
                return this;
            }

            /**
             * @brief Sets the left hand description text of the list item
             *
             * @param text Text
             */
            inline void setText(const std::string& text) {
                this->m_text = text;
                this->m_scrollText = "";
                this->m_ellipsisText = "";
                this->m_maxWidth = 0;
            }

            /**
             * @brief Sets the right hand value text of the list item
             *
             * @param value Text
             * @param faint Should the text be drawn in a glowing green or a faint gray
             */
            inline void setValue(const std::string& value, bool faint = false) {
                this->m_value = value;
                this->m_faint = faint;
                this->m_maxWidth = 0;
            }

            /**
             * @brief Gets the left hand description text of the list item
             *
             * @return Text
             */
            inline const std::string& getText() const {
                return this->m_text;
            }

            /**
             * @brief Gets the right hand value text of the list item
             *
             * @return Value
             */
            inline const std::string& getValue() {
                return this->m_value;
            }

        protected:
            std::string m_text;
            std::string m_value = "";
            std::string m_scrollText = "";
            std::string m_ellipsisText = "";

            bool m_scroll = false;
            bool m_trunctuated = false;
            bool m_faint = false;

            bool m_touched = false;

            u16 m_maxScroll = 0;
            u16 m_scrollOffset = 0;
            u32 m_maxWidth = 0;
            u32 m_textWidth = 0;
            u16 m_scrollAnimationCounter = 0;
        };

        /**
         * @brief A toggleable list item that changes the state from On to Off when the A button gets pressed
         *
         */
        class ToggleListItem : public ListItem {
        public:
            /**
             * @brief Constructor
             *
             * @param text Initial description text
             * @param initialState Is the toggle set to On or Off initially
             * @param onValue Value drawn if the toggle is on
             * @param offValue Value drawn if the toggle is off
             */
            ToggleListItem(const std::string& text, bool initialState, const std::string& onValue = "On", const std::string& offValue = "Off")
                : ListItem(text), m_state(initialState), m_onValue(onValue), m_offValue(offValue) {

                this->setState(this->m_state);
            }

            virtual ~ToggleListItem() {}

            virtual bool onClick(u64 keys) override {
                if (keys & HidNpadButton_A) {
                    this->m_state = !this->m_state;

                    this->setState(this->m_state);
                    this->m_stateChangedListener(this->m_state);

                    return ListItem::onClick(keys);
                }

                return false;
            }

            /**
             * @brief Gets the current state of the toggle
             *
             * @return State
             */
            virtual inline bool getState() {
                return this->m_state;
            }

            /**
             * @brief Sets the current state of the toggle. Updates the Value
             *
             * @param state State
             */
            virtual void setState(bool state) {
                this->m_state = state;

                if (state)
                    this->setValue(this->m_onValue, false);
                else
                    this->setValue(this->m_offValue, true);
            }

            /**
             * @brief Adds a listener that gets called whenever the state of the toggle changes
             *
             * @param stateChangedListener Listener with the current state passed in as parameter
             */
            void setStateChangedListener(std::function<void(bool)> stateChangedListener) {
                this->m_stateChangedListener = stateChangedListener;
            }

        protected:
            bool m_state = true;
            std::string m_onValue, m_offValue;

            std::function<void(bool)> m_stateChangedListener = [](bool){};
        };

        class CategoryHeader : public Element {
        public:
            CategoryHeader(const std::string &title, bool hasSeparator = false) : m_text(title), m_hasSeparator(hasSeparator) {}
            virtual ~CategoryHeader() {}

            virtual void draw(gfx::Renderer *renderer) override {
                renderer->drawRect(this->getX() - 2, this->getBottomBound() - 30, 5, 23, a(tsl::style::color::ColorHeaderBar));
                renderer->drawString(this->m_text.c_str(), false, this->getX() + 13, this->getBottomBound() - 12, 15, a(tsl::style::color::ColorText));

                if (this->m_hasSeparator)
                    renderer->drawRect(this->getX(), this->getBottomBound(), this->getWidth(), 1, a(tsl::style::color::ColorFrame));
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                // Check if the CategoryHeader is part of a list and if it's the first entry in it, half it's height
                if (List *list = dynamic_cast<List*>(this->getParent()); list != nullptr) {
                    if (list->getIndexInList(this) == 0) {
                        this->setBoundaries(this->getX(), this->getY(), this->getWidth(), tsl::style::ListItemDefaultHeight / 2);
                        return;
                    }
                }

                this->setBoundaries(this->getX(), this->getY(), this->getWidth(), tsl::style::ListItemDefaultHeight);
            }

            virtual bool onClick(u64 keys) {
                return false;
            }

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) override {
                return nullptr;
            }

            inline void setText(const std::string &text) {
                this->m_text = text;
            }

            inline const std::string& getText() const {
                return this->m_text;
            }

        private:
            std::string m_text;
            bool m_hasSeparator;
        };

        /**
         * @brief A customizable analog trackbar going from 0% to 100% (like the brightness slider)
         *
         */
        class TrackBar : public Element {
        public:
            /**
             * @brief Constructor
             *
             * @param icon Icon shown next to the track bar
             */
            TrackBar(const char icon[3]) : m_icon(icon) { }

            virtual ~TrackBar() {}

            virtual Element* requestFocus(Element *oldFocus, FocusDirection direction) {
                return this;
            }

            virtual bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState &touchPos, HidAnalogStickState leftJoyStick, HidAnalogStickState rightJoyStick) override {
                if (keysHeld & HidNpadButton_AnyLeft && keysHeld & HidNpadButton_AnyRight)
                    return true;

                if (keysHeld & HidNpadButton_AnyLeft) {
                    if (this->m_value > 0) {
                        this->m_value--;
                        this->m_valueChangedListener(this->m_value);
                        return true;
                    }
                }

                if (keysHeld & HidNpadButton_AnyRight) {
                    if (this->m_value < 100) {
                        this->m_value++;
                        this->m_valueChangedListener(this->m_value);
                        return true;
                    }
                }

                return false;
            }

            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) override {
                if (event == TouchEvent::Release) {
                    this->m_interactionLocked = false;
                    return false;
                }


                if (!this->m_interactionLocked && this->inBounds(initialX, initialY)) {
                    if (currX > this->getLeftBound() + 50 && currX < this->getRightBound() && currY > this->getTopBound() && currY < this->getBottomBound()) {
                        s16 newValue = (static_cast<float>(currX - (this->getX() + 60)) / static_cast<float>(this->getWidth() - 95)) * 100;

                        if (newValue < 0) {
                            newValue = 0;
                        } else if (newValue > 100) {
                            newValue = 100;
                        }

                        if (newValue != this->m_value) {
                            this->m_value = newValue;
                            this->m_valueChangedListener(this->getProgress());
                        }

                        return true;
                    }
                }
                else
                    this->m_interactionLocked = true;

                return false;
            }

            virtual void draw(gfx::Renderer *renderer) override {
                renderer->drawRect(this->getX(), this->getY(), this->getWidth(), 1, a(tsl::style::color::ColorFrame));
                renderer->drawRect(this->getX(), this->getBottomBound(), this->getWidth(), 1, a(tsl::style::color::ColorFrame));

                renderer->drawString(this->m_icon, false, this->getX() + 15, this->getY() + 50, 23, a(tsl::style::color::ColorText));

                u16 handlePos = (this->getWidth() - 95) * static_cast<float>(this->m_value) / 100;
                renderer->drawCircle(this->getX() + 60, this->getY() + 42, 2, true, a(tsl::style::color::ColorHighlight));
                renderer->drawCircle(this->getX() + 60 + this->getWidth() - 95, this->getY() + 42, 2, true, a(tsl::style::color::ColorFrame));
                renderer->drawRect(this->getX() + 60 + handlePos, this->getY() + 40, this->getWidth() - 95 - handlePos, 5, a(tsl::style::color::ColorFrame));
                renderer->drawRect(this->getX() + 60, this->getY() + 40, handlePos, 5, a(tsl::style::color::ColorHighlight));

                renderer->drawCircle(this->getX() + 62 + handlePos, this->getY() + 42, 18, true, a(tsl::style::color::ColorHandle));
                renderer->drawCircle(this->getX() + 62 + handlePos, this->getY() + 42, 18, false, a(tsl::style::color::ColorFrame));
            }

            virtual void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
                this->setBoundaries(this->getX(), this->getY(), this->getWidth(), tsl::style::TrackBarDefaultHeight);
            }

            virtual void drawFocusBackground(gfx::Renderer *renderer) {
                // No background drawn here in HOS
            }

            virtual void drawHighlight(gfx::Renderer *renderer) override {
                static float counter = 0;
                const float progress = (std::sin(counter) + 1) / 2;
                Color highlightColor = {   static_cast<u8>((0x2 - 0x8) * progress + 0x8),
                                                static_cast<u8>((0x8 - 0xF) * progress + 0xF),
                                                static_cast<u8>((0xC - 0xF) * progress + 0xF),
                                                static_cast<u8>((0x6 - 0xD) * progress + 0xD) };

                counter += 0.1F;

                u16 handlePos = (this->getWidth() - 95) * static_cast<float>(this->m_value) / 100;

                s32 x = 0;
                s32 y = 0;

                if (Element::m_highlightShaking) {
                    auto t = (std::chrono::system_clock::now() - Element::m_highlightShakingStartTime);
                    if (t >= 100ms)
                        Element::m_highlightShaking = false;
                    else {
                        s32 amplitude = std::rand() % 5 + 5;

                        switch (Element::m_highlightShakingDirection) {
                            case FocusDirection::Up:
                                y -= shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Down:
                                y += shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Left:
                                x -= shakeAnimation(t, amplitude);
                                break;
                            case FocusDirection::Right:
                                x += shakeAnimation(t, amplitude);
                                break;
                            default:
                                break;
                        }

                        x = std::clamp(x, -amplitude, amplitude);
                        y = std::clamp(y, -amplitude, amplitude);
                    }
                }

                for (u8 i = 16; i <= 19; i++) {
                    renderer->drawCircle(this->getX() + 62 + x + handlePos, this->getY() + 42 + y, i, false, a(highlightColor));
                }
            }

            /**
             * @brief Gets the current value of the trackbar
             *
             * @return State
             */
            virtual inline u8 getProgress() {
                return this->m_value;
            }

            /**
             * @brief Sets the current state of the toggle. Updates the Value
             *
             * @param state State
             */
            virtual void setProgress(u8 value) {
                this->m_value = value;
            }

            /**
             * @brief Adds a listener that gets called whenever the state of the toggle changes
             *
             * @param stateChangedListener Listener with the current state passed in as parameter
             */
            void setValueChangedListener(std::function<void(u8)> valueChangedListener) {
                this->m_valueChangedListener = valueChangedListener;
            }

        protected:
            const char *m_icon = nullptr;
            s16 m_value = 0;
            bool m_interactionLocked = false;

            std::function<void(u8)> m_valueChangedListener = [](u8){};
        };


        /**
         * @brief A customizable analog trackbar going from 0% to 100% but using discrete steps (Like the volume slider)
         *
         */
        class StepTrackBar : public TrackBar {
        public:
            /**
             * @brief Constructor
             *
             * @param icon Icon shown next to the track bar
             * @param numSteps Number of steps the track bar has
             */
            StepTrackBar(const char icon[3], size_t numSteps)
                : TrackBar(icon), m_numSteps(numSteps) { }

            virtual ~StepTrackBar() {}

            virtual bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState &touchPos, HidAnalogStickState leftJoyStick, HidAnalogStickState rightJoyStick) override {
                static u32 tick = 0;

                if (keysHeld & HidNpadButton_AnyLeft && keysHeld & HidNpadButton_AnyRight) {
                    tick = 0;
                    return true;
                }

                if (keysHeld & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) {
                    if ((tick == 0 || tick > 20) && (tick % 3) == 0) {
                        if (keysHeld & HidNpadButton_AnyLeft && this->m_value > 0) {
                            this->m_value = std::max(this->m_value - (100 / (this->m_numSteps - 1)), 0);
                        } else if (keysHeld & HidNpadButton_AnyRight && this->m_value < 100) {
                            this->m_value = std::min(this->m_value + (100 / (this->m_numSteps - 1)), 100);
                        } else {
                            return false;
                        }
                        this->m_valueChangedListener(this->getProgress());
                    }
                    tick++;
                    return true;
                } else {
                    tick = 0;
                }

                return false;
            }

            virtual bool onTouch(TouchEvent event, s32 currX, s32 currY, s32 prevX, s32 prevY, s32 initialX, s32 initialY) override {
                if (this->inBounds(initialX, initialY)) {
                    if (currY > this->getTopBound() && currY < this->getBottomBound()) {
                        s16 newValue = (static_cast<float>(currX - (this->getX() + 60)) / static_cast<float>(this->getWidth() - 95)) * 100;

                        if (newValue < 0) {
                            newValue = 0;
                        } else if (newValue > 100) {
                            newValue = 100;
                        } else {
                            newValue = std::round(newValue / (100.0F / (this->m_numSteps - 1))) * (100.0F / (this->m_numSteps - 1));
                        }

                        if (newValue != this->m_value) {
                            this->m_value = newValue;
                            this->m_valueChangedListener(this->getProgress());
                        }

                        return true;
                    }
                }

                return false;
            }

            /**
             * @brief Gets the current value of the trackbar
             *
             * @return State
             */
            virtual inline u8 getProgress() override {
                return this->m_value / (100 / (this->m_numSteps - 1));
            }

            /**
             * @brief Sets the current state of the toggle. Updates the Value
             *
             * @param state State
             */
            virtual void setProgress(u8 value) override {
                value = std::min(value, u8(this->m_numSteps - 1));
                this->m_value = value * (100 / (this->m_numSteps - 1));
            }

        protected:
            u8 m_numSteps = 1;
        };


        /**
         * @brief A customizable trackbar with multiple discrete steps with specific names. Name gets displayed above the bar
         *
         */
        class NamedStepTrackBar : public StepTrackBar {
        public:
            /**
             * @brief Constructor
             *
             * @param icon Icon shown next to the track bar
             * @param stepDescriptions Step names displayed above the track bar
             */
            NamedStepTrackBar(const char icon[3], std::initializer_list<std::string> stepDescriptions)
                : StepTrackBar(icon, stepDescriptions.size()), m_stepDescriptions(stepDescriptions.begin(), stepDescriptions.end()) { }

            virtual ~NamedStepTrackBar() {}

            virtual void draw(gfx::Renderer *renderer) override {

                u16 trackBarWidth = this->getWidth() - 95;
                u16 stepWidth = trackBarWidth / (this->m_numSteps - 1);

                for (u8 i = 0; i < this->m_numSteps; i++) {
                    renderer->drawRect(this->getX() + 60 + stepWidth * i, this->getY() + 50, 1, 10, a(tsl::style::color::ColorFrame));
                }

                u8 currentDescIndex = std::clamp(this->m_value / (100 / (this->m_numSteps - 1)), 0, this->m_numSteps - 1);

                auto [descWidth, descHeight] = renderer->drawString(this->m_stepDescriptions[currentDescIndex].c_str(), false, 0, 0, 15, tsl::style::color::ColorTransparent);
                renderer->drawString(this->m_stepDescriptions[currentDescIndex].c_str(), false, ((this->getX() + 60) + (this->getWidth() - 95) / 2) - (descWidth / 2), this->getY() + 20, 15, a(tsl::style::color::ColorDescription));

                StepTrackBar::draw(renderer);
            }

        protected:
            std::vector<std::string> m_stepDescriptions;
        };

    }

    // GUI

    /**
     * @brief The top level Gui class
     * @note The main menu and every sub menu are a separate Gui. Create your own Gui class that extends from this one to create your own menus
     *
     */
    class Gui {
    public:
        Gui() { }

        virtual ~Gui() {
            if (this->m_topElement != nullptr)
                delete this->m_topElement;
        }

        /**
         * @brief Creates all elements present in this Gui
         * @note Implement this function and let it return a heap allocated element used as the top level element. This is usually some kind of frame e.g \ref OverlayFrame
         *
         * @return Top level element
         */
        virtual elm::Element* createUI() = 0;

        /**
         * @brief Called once per frame to update values
         *
         */
        virtual void update() {}

        /**
         * @brief Called once per frame with the latest HID inputs
         *
         * @param keysDown Buttons pressed in the last frame
         * @param keysHeld Buttons held down longer than one frame
         * @param touchInput Last touch position
         * @param leftJoyStick Left joystick position
         * @param rightJoyStick Right joystick position
         * @return Weather or not the input has been consumed
         */
        virtual bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState &touchPos, HidAnalogStickState leftJoyStick, HidAnalogStickState rightJoyStick) {
            return false;
        }

        /**
         * @brief Gets the top level element
         *
         * @return Top level element
         */
        elm::Element* getTopElement() {
            return this->m_topElement;
        }

        /**
         * @brief Get the currently focused element
         *
         * @return Focused element
         */
        elm::Element* getFocusedElement() {
            return this->m_focusedElement;
        }

        /**
         * @brief Requests focus to a element
         * @note Use this function when focusing a element outside of a element's requestFocus function
         *
         * @param element Element to focus
         * @param direction Focus direction
         */
        void requestFocus(elm::Element *element, FocusDirection direction, bool shake = true) {
            elm::Element *oldFocus = this->m_focusedElement;

            if (element != nullptr) {
                this->m_focusedElement = element->requestFocus(oldFocus, direction);

                if (oldFocus != nullptr)
                    oldFocus->setFocused(false);

                if (this->m_focusedElement != nullptr) {
                    this->m_focusedElement->setFocused(true);
                }
            }

            if (shake && oldFocus == this->m_focusedElement && this->m_focusedElement != nullptr)
                this->m_focusedElement->shakeHighlight(direction);
        }

        /**
         * @brief Removes focus from a element
         *
         * @param element Element to remove focus from. Pass nullptr to remove the focus unconditionally
         */
        void removeFocus(elm::Element* element = nullptr) {
            if (element == nullptr || element == this->m_focusedElement) {
                if (this->m_focusedElement != nullptr) {
                    this->m_focusedElement->setFocused(false);
                    this->m_focusedElement = nullptr;
                }
            }
        }

        void restoreFocus() {
            this->m_initialFocusSet = false;
        }

    protected:
        constexpr static inline auto a = &gfx::Renderer::a;

    private:
        elm::Element *m_focusedElement = nullptr;
        elm::Element *m_topElement = nullptr;

        bool m_initialFocusSet = false;

        friend class Overlay;
        friend class gfx::Renderer;

        /**
         * @brief Draws the Gui
         *
         * @param renderer
         */
        void draw(gfx::Renderer *renderer) {
            if (this->m_topElement != nullptr)
                this->m_topElement->draw(renderer);
        }

        bool initialFocusSet() {
            return this->m_initialFocusSet;
        }

        void markInitialFocusSet() {
            this->m_initialFocusSet = true;
        }

    };


    // Overlay

    /**
     * @brief The top level Overlay class
     * @note Every Tesla overlay should have exactly one Overlay class initializing services and loading the default Gui
     */
    class Overlay {
    protected:
        /**
         * @brief Constructor
         * @note Called once when the Overlay gets loaded
         */
        Overlay() {}
    public:
        /**
         * @brief Deconstructor
         * @note Called once when the Overlay exits
         *
         */
        virtual ~Overlay() {}

        /**
         * @brief Initializes services
         * @note Called once at the start to initializes services. You have a sm session available during this call, no need to initialize sm yourself
         */
        virtual void initServices() {}

        /**
         * @brief Exits services
         * @note Make sure to exit all services you initialized in \ref Overlay::initServices() here to prevent leaking handles
         */
        virtual void exitServices() {}

        /**
         * @brief Called before overlay changes from invisible to visible state
         *
         */
        virtual void onShow() {}

        /**
         * @brief Called before overlay changes from visible to invisible state
         *
         */
        virtual void onHide() {}

        /**
         * @brief Loads the default Gui
         * @note This function should return the initial Gui to load using the \ref Gui::initially<T>(Args.. args) function
         *       e.g `return initially<GuiMain>();`
         *
         * @return Default Gui
         */
        virtual std::unique_ptr<tsl::Gui> loadInitialGui() = 0;

        /**
         * @brief Gets a reference to the current Gui on top of the Gui stack
         *
         * @return Current Gui reference
         */
        std::unique_ptr<tsl::Gui>& getCurrentGui() {
            return this->m_guiStack.top();
        }

        /**
         * @brief Shows the Gui
         *
         */
        void show() {
            if (this->m_disableNextAnimation) {
                this->m_animationCounter = 5;
                this->m_disableNextAnimation = false;
            }
            else {
                this->m_fadeInAnimationPlaying = true;
                this->m_animationCounter = 0;
            }

            this->onShow();

            if (auto& currGui = this->getCurrentGui(); currGui != nullptr)
                currGui->restoreFocus();
        }

        /**
         * @brief Hides the Gui
         *
         */
        void hide() {
            if (this->m_disableNextAnimation) {
                this->m_animationCounter = 0;
                this->m_disableNextAnimation = false;
            }
            else {
                this->m_fadeOutAnimationPlaying = true;
                this->m_animationCounter = 5;
            }

            this->onHide();
        }

        /**
         * @brief Returns whether fade animation is playing
         *
         * @return whether fade animation is playing
         */
        bool fadeAnimationPlaying() {
            return this->m_fadeInAnimationPlaying || this->m_fadeOutAnimationPlaying;
        }

        /**
         * @brief Closes the Gui
         * @note This makes the Tesla overlay exit and return back to the Tesla-Menu
         *
         */
        void close() {
            this->m_shouldClose = true;
        }

        /**
         * @brief Gets the Overlay instance
         *
         * @return Overlay instance
         */
        static inline Overlay* const get() {
            return Overlay::s_overlayInstance;
        }

        /**
         * @brief Creates the initial Gui of an Overlay and moves the object to the Gui stack
         *
         * @tparam T
         * @tparam Args
         * @param args
         * @return constexpr std::unique_ptr<T>
         */
        template<typename T, typename ... Args>
        constexpr inline std::unique_ptr<T> initially(Args&&... args) {
            return std::make_unique<T>(args...);
        }

    private:
        using GuiPtr = std::unique_ptr<tsl::Gui>;
        std::stack<GuiPtr, std::list<GuiPtr>> m_guiStack;
        static inline Overlay *s_overlayInstance = nullptr;

        bool m_fadeInAnimationPlaying = true, m_fadeOutAnimationPlaying = false;
        u8 m_animationCounter = 0;

        bool m_shouldHide = false;
        bool m_shouldClose = false;

        bool m_disableNextAnimation = false;

        bool m_closeOnExit;

        /**
         * @brief Initializes the Renderer
         *
         */
        void initScreen() {
            gfx::Renderer::get().init();
        }

        /**
         * @brief Exits the Renderer
         *
         */
        void exitScreen() {
            gfx::Renderer::get().exit();
        }

        /**
         * @brief Weather or not the Gui should get hidden
         *
         * @return should hide
         */
        bool shouldHide() {
            return this->m_shouldHide;
        }

        /**
         * @brief Weather or not hte Gui should get closed
         *
         * @return should close
         */
        bool shouldClose() {
            return this->m_shouldClose;
        }

        /**
         * @brief Handles fade in and fade out animations of the Overlay
         *
         */
        void animationLoop() {
            if (this->m_fadeInAnimationPlaying) {
                this->m_animationCounter++;

                if (this->m_animationCounter >= 5)
                    this->m_fadeInAnimationPlaying = false;
            }

            if (this->m_fadeOutAnimationPlaying) {
                this->m_animationCounter--;

                if (this->m_animationCounter == 0) {
                    this->m_fadeOutAnimationPlaying = false;
                    this->m_shouldHide = true;
                }
            }

            gfx::Renderer::setOpacity(0.2 * this->m_animationCounter);
        }

        /**
         * @brief Main loop
         *
         */
        void loop() {
            auto& renderer = gfx::Renderer::get();

            // WyldTube: cambio de tamaño pedido por la interfaz.
            if (cfg::PendingFramebufferWidth != 0 && cfg::PendingFramebufferHeight != 0) {
                gfx::Renderer::resize(cfg::PendingFramebufferWidth, cfg::PendingFramebufferHeight);
                cfg::PendingFramebufferWidth = 0;
                cfg::PendingFramebufferHeight = 0;
                // Los menús de Tesla se vuelven a colocar para el tamaño nuevo.
                if (auto& gui = this->getCurrentGui(); gui != nullptr && gui->m_topElement != nullptr)
                    gui->m_topElement->invalidate();
            }

            // WyldTube: un combo pedido con el overlay ya abierto.
            if (const int request = cfg::ComboRequest.exchange(0); request != 0 && cfg::ComboHandler)
                cfg::ComboHandler(request);

            if (cfg::FrameHook) cfg::FrameHook();

            renderer.startFrame();

            cfg::FrameCounter = cfg::FrameCounter + 1;
            this->animationLoop();
            this->getCurrentGui()->update();
            this->getCurrentGui()->draw(&renderer);

            renderer.endFrame();
        }

        /**
         * @brief Called once per frame with the latest HID inputs
         *
         * @param keysDown Buttons pressed in the last frame
         * @param keysHeld Buttons held down longer than one frame
         * @param touchInput Last touch position
         * @param leftJoyStick Left joystick position
         * @param rightJoyStick Right joystick position
         * @return Weather or not the input has been consumed
         */
        void handleInput(u64 keysDown, u64 keysHeld, bool touchDetected, const HidTouchState &touchPos, HidAnalogStickState joyStickPosLeft, HidAnalogStickState joyStickPosRight) {
            static HidTouchState initialTouchPos = { 0 };
            static HidTouchState oldTouchPos = { 0 };
            static bool oldTouchDetected = false;
            static elm::TouchEvent touchEvent;
            static u32 repeatTick = 0;

            if (cfg::Passthrough) {
                // Los botones son del juego; solo se atiende la petición de salir.
                if (cfg::PassthroughExit) {
                    cfg::PassthroughExit = false;
                    cfg::Passthrough = false;
                    hlp::requestForeground(true);
                    this->goBack();
                }
                oldTouchDetected = false;
                return;
            }

            auto& currentGui = this->getCurrentGui();

            if (currentGui == nullptr)
                return;

            auto currentFocus = currentGui->getFocusedElement();
            auto topElement = currentGui->getTopElement();

            if (currentFocus == nullptr) {
                if (keysDown & HidNpadButton_B) {
                    if (!currentGui->handleInput(HidNpadButton_B, 0,{},{},{}))
                        this->goBack();
                    return;
                }

                if (topElement == nullptr)
                    return;
                else if (currentGui != nullptr) {
                    if (!currentGui->initialFocusSet() || keysDown & (HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) {
                        currentGui->requestFocus(topElement, FocusDirection::None);
                        currentGui->markInitialFocusSet();
                        repeatTick = 1;
                    }
                }
            }

            bool handled = false;
            elm::Element *parentElement = currentFocus;

            while (!handled && parentElement != nullptr) {
                handled = parentElement->onClick(keysDown);
                parentElement = parentElement->getParent();
            }

            parentElement = currentFocus;
            while (!handled && parentElement != nullptr) {
                handled = parentElement->handleInput(keysDown, keysHeld, touchPos, joyStickPosLeft, joyStickPosRight);
                parentElement = parentElement->getParent();
            }

            if (currentGui != this->getCurrentGui())
                return;

            handled = handled | currentGui->handleInput(keysDown, keysHeld, touchPos, joyStickPosLeft, joyStickPosRight);

            if (!handled && currentFocus != nullptr) {
                static bool shouldShake = true;

                if ((((keysHeld & HidNpadButton_AnyUp) != 0) + ((keysHeld & HidNpadButton_AnyDown) != 0) + ((keysHeld & HidNpadButton_AnyLeft) != 0) + ((keysHeld & HidNpadButton_AnyRight) != 0)) == 1) {
                    if ((repeatTick == 0 || repeatTick > 20) && (repeatTick % 4) == 0) {
                        if (keysHeld & HidNpadButton_AnyUp)
                            currentGui->requestFocus(currentFocus->getParent(), FocusDirection::Up, shouldShake);
                        else if (keysHeld & HidNpadButton_AnyDown)
                            currentGui->requestFocus(currentFocus->getParent(), FocusDirection::Down, shouldShake);
                        else if (keysHeld & HidNpadButton_AnyLeft)
                            currentGui->requestFocus(currentFocus->getParent(), FocusDirection::Left, shouldShake);
                        else if (keysHeld & HidNpadButton_AnyRight)
                            currentGui->requestFocus(currentFocus->getParent(), FocusDirection::Right, shouldShake);

                        shouldShake = currentGui->getFocusedElement() != currentFocus;
                    }
                    repeatTick++;
                } else {
                    if (keysDown & HidNpadButton_B)
                        this->goBack();
                    repeatTick = 0;
                    shouldShake = true;
                }
            }

            if (!touchDetected && oldTouchDetected) {
                if (currentGui != nullptr && topElement != nullptr)
                    topElement->onTouch(elm::TouchEvent::Release, oldTouchPos.x, oldTouchPos.y, oldTouchPos.x, oldTouchPos.y, initialTouchPos.x, initialTouchPos.y);
            }

            if (touchDetected) {

                u32 xDistance = std::abs(static_cast<s32>(initialTouchPos.x) - static_cast<s32>(touchPos.x));
                u32 yDistance = std::abs(static_cast<s32>(initialTouchPos.y) - static_cast<s32>(touchPos.y));

                xDistance *= xDistance;
                yDistance *= yDistance;

                if ((xDistance + yDistance) > 1000) {
                    elm::Element::setInputMode(InputMode::TouchScroll);
                    touchEvent = elm::TouchEvent::Scroll;
                } else {
                    if (touchEvent != elm::TouchEvent::Scroll)
                        touchEvent = elm::TouchEvent::Hold;
                }

                if (!oldTouchDetected) {
                    initialTouchPos = touchPos;
                    elm::Element::setInputMode(InputMode::Touch);
                    currentGui->removeFocus();
                    touchEvent = elm::TouchEvent::Touch;
                }


                if (currentGui != nullptr && topElement != nullptr)
                    topElement->onTouch(touchEvent, touchPos.x, touchPos.y, oldTouchPos.x, oldTouchPos.y, initialTouchPos.x, initialTouchPos.y);

                oldTouchPos = touchPos;

                // Hide overlay when touching out of bounds
                if (touchPos.x >= cfg::FramebufferWidth && !cfg::CustomTouch) {
                    if (tsl::elm::Element::getInputMode() == tsl::InputMode::Touch) {
                        oldTouchPos = { 0 };
                        initialTouchPos = { 0 };

                        this->hide();
                    }
                }
            } else {
                if (!cfg::CustomTouch && oldTouchPos.x < 150U && oldTouchPos.y > cfg::FramebufferHeight - 73U)
                    if (initialTouchPos.x < 150U && initialTouchPos.y > cfg::FramebufferHeight - 73U)
                        if (!currentGui->handleInput(HidNpadButton_B, 0,{},{},{}))
                            this->goBack();

                elm::Element::setInputMode(InputMode::Controller);

                oldTouchPos = { 0 };
                initialTouchPos = { 0 };
            }

            oldTouchDetected = touchDetected;
        }

        /**
         * @brief Clears the screen
         *
         */
        void clearScreen() {
            auto& renderer = gfx::Renderer::get();

            renderer.startFrame();
            renderer.clearScreen();
            renderer.endFrame();
        }

        /**
         * @brief Reset hide and close flags that were previously set by \ref Overlay::close() or \ref Overlay::hide()
         *
         */
        void resetFlags() {
            this->m_shouldHide = false;
            this->m_shouldClose = false;
        }

        /**
         * @brief Disables the next animation that would play
         *
         */
        void disableNextAnimation() {
            this->m_disableNextAnimation = true;
        }

        /**
         * @brief Changes to a different Gui
         *
         * @param gui Gui to change to
         * @return Reference to the Gui
         */
        std::unique_ptr<tsl::Gui>& changeTo(std::unique_ptr<tsl::Gui>&& gui) {
            if (this->m_guiStack.top() != nullptr && this->m_guiStack.top()->m_focusedElement != nullptr)
                this->m_guiStack.top()->m_focusedElement->resetClickAnimation();

            gui->m_topElement = gui->createUI();

            this->m_guiStack.push(std::move(gui));

            return this->m_guiStack.top();
        }

        /**
         * @brief Creates a new Gui and changes to it
         *
         * @tparam G Gui to create
         * @tparam Args Arguments to pass to the Gui
         * @param args Arguments to pass to the Gui
         * @return Reference to the newly created Gui
         */
        template<typename G, typename ...Args>
        std::unique_ptr<tsl::Gui>& changeTo(Args&&... args) {
            return this->changeTo(std::make_unique<G>(std::forward<Args>(args)...));
        }

        /**
         * @brief Pops the top Gui from the stack and goes back to the last one
         * @note The Overlay gets closes once there are no more Guis on the stack
         */
        void goBack() {
            if (!this->m_closeOnExit && this->m_guiStack.size() == 1) {
                this->hide();
                return;
            }

            if (!this->m_guiStack.empty())
                this->m_guiStack.pop();

            if (this->m_guiStack.empty())
                this->close();
        }

        template<typename G, typename ...Args>
        friend std::unique_ptr<tsl::Gui>& changeTo(Args&&... args);

        friend void goBack();

        template<typename, tsl::impl::LaunchFlags>
        friend int loop(int argc, char** argv);

        friend class tsl::Gui;
    };


    namespace impl {

        /**
         * @brief Data shared between the different threads
         *
         */
        struct SharedThreadData {
            bool running = false;

            Event comboEvent = { 0 };

            bool overlayOpen = false;

            std::mutex dataMutex;
            u64 keysDown = 0;
            u64 keysDownPending = 0;
            u64 keysHeld = 0;
            HidTouchScreenState touchState = { 0 };
            HidAnalogStickState joyStickPosLeft = { 0 }, joyStickPosRight = { 0 };
            // WyldTube: bordes del táctil vistos por el hilo de entrada.
            cfg::TouchEdge touchEdges[cfg::MaxTouchEdges] = {};
            size_t touchEdgeCount = 0;
            s32 touchCountBefore = 0;
            s32 touchLastX = 0, touchLastY = 0;
        };


        // WyldTube: "(a, b)" de Ultrahand (parseIni ya quitó los espacios).
        static std::vector<std::string> splitIniList(std::string value) {
            std::vector<std::string> list;
            if (value.size() < 2 || value.front() != '(' || value.back() != ')')
                return list;
            value = value.substr(1, value.size() - 2);
            std::size_t start = 0;
            while (start <= value.size()) {
                std::size_t comma = value.find(',', start);
                if (comma == std::string::npos) comma = value.size();
                list.push_back(value.substr(start, comma - start));
                start = comma + 1;
            }
            return list;
        }

        // WyldTube: el combo de OverTube (key_combo) y el de la tarjeta (el modo
        // --tarjeta). Si Ultrahand no los tiene, se quedan los de por defecto.
        static void readOverlayCombos() {
            hlp::ini::IniData overlays = hlp::ini::readIniFile("/config/ultrahand/overlays.ini");
            auto section = overlays.find("wyldtube-mini.ovl");
            if (section == overlays.end())
                return;
            auto& values = section->second;
            if (auto it = values.find("key_combo"); it != values.end() && !it->second.empty()) {
                const u64 keys = hlp::comboStringToKeys(it->second);
                if (keys)
                    tsl::cfg::directCombo = keys;
            }
            auto modes = values.find("mode_args");
            if (modes == values.end())
                return;
            const std::vector<std::string> args = splitIniList(modes->second);
            std::vector<std::string> combos;
            if (auto it = values.find("mode_combos"); it != values.end())
                combos = splitIniList(it->second);
            for (std::size_t i = 0; i < args.size(); ++i) {
                if (args[i] != "--tarjeta")
                    continue;
                // Con el modo puesto pero sin combo (quitado en Ultrahand): sin tarjeta por combo.
                tsl::cfg::cardCombo = i < combos.size() ? hlp::comboStringToKeys(combos[i]) : 0;
                return;
            }
        }

        /**
         * @brief Extract values from Tesla settings file
         *
         */
        static void parseOverlaySettings() {
            hlp::ini::IniData parsedConfig = hlp::ini::readOverlaySettings();

            u64 decodedKeys = hlp::comboStringToKeys(parsedConfig["tesla"]["key_combo"]);
            if (decodedKeys)
                tsl::cfg::launchCombo = decodedKeys;

            // WyldTube: los combos que Ultrahand guarda para este overlay.
            readOverlayCombos();
        }

        /**
         * @brief Update and save launch combo keys
         *
         * @param keys the new combo keys
         */
        [[maybe_unused]] static void updateCombo(u64 keys) {
            tsl::cfg::launchCombo = keys;
            hlp::ini::updateOverlaySettings({
                { "tesla", {
                    { "key_combo", tsl::hlp::keysToComboString(keys) }
                }}
            });
        }

        /**
         * @brief Background event polling loop thread
         *
         * @param args Used to pass in a pointer to a \ref SharedThreadData struct
         */
        static void backgroundEventPoller(void *args) {
            SharedThreadData *shData = static_cast<SharedThreadData*>(args);

            // To prevent focus glitchout, close the overlay immediately when the home button gets pressed
            Event homeButtonPressEvent = {};
            hidsysAcquireHomeButtonEventHandle(&homeButtonPressEvent, false);
            eventClear(&homeButtonPressEvent);
            hlp::ScopeGuard homeButtonEventGuard([&] { eventClose(&homeButtonPressEvent); });

            // To prevent focus glitchout, close the overlay immediately when the power button gets pressed
            Event powerButtonPressEvent = {};
            hidsysAcquireSleepButtonEventHandle(&powerButtonPressEvent, false);
            eventClear(&powerButtonPressEvent);
            hlp::ScopeGuard powerButtonEventGuard([&] { eventClose(&powerButtonPressEvent); });

            // Parse Tesla settings
            impl::parseOverlaySettings();

            // Configure input to take all controllers and up to 8
            padConfigureInput(8, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadSystemExt);

            // Initialize pad
            PadState pad;
            padInitializeAny(&pad);

            // Initialize touch screen
            hidInitializeTouchScreen();

            // Drop all inputs from the previous overlay
            padUpdate(&pad);

            enum WaiterObject {
                WaiterObject_HomeButton,
                WaiterObject_PowerButton,

                WaiterObject_Count
            };

            // Construct waiter
            Waiter objects[2] = {
                [WaiterObject_HomeButton] = waiterForEvent(&homeButtonPressEvent),
                [WaiterObject_PowerButton] = waiterForEvent(&powerButtonPressEvent),
            };

            // WyldTube: vigilante. Si el overlay está abierto y deja de dibujar
            // 4 s, suelta el foco para que la consola no se quede sin mandos.
            u32 lastFrame = cfg::FrameCounter;
            u64 lastFrameTick = armGetSystemTick();
            bool watchdogFired = false;

            while (shData->running) {
                {
                    const u32 frame = cfg::FrameCounter;
                    const u64 tick = armGetSystemTick();
                    if (frame != lastFrame || !shData->overlayOpen) {
                        lastFrame = frame;
                        lastFrameTick = tick;
                        watchdogFired = false;
                    } else if (!watchdogFired && armTicksToNs(tick - lastFrameTick) > 4'000'000'000ULL) {
                        watchdogFired = true;
                        hlp::requestForeground(false);
                        gfx::Renderer::resizeLog("vigilante: sin fotogramas desde hace 4 s, se suelta el foco");
                    }
                }

                // Scan for input changes
                padUpdate(&pad);

                // Read in HID values
                {
                    std::scoped_lock lock(shData->dataMutex);

                    shData->keysDown = padGetButtonsDown(&pad);
                    shData->keysHeld = padGetButtons(&pad);
                    shData->joyStickPosLeft  = padGetStickPos(&pad, 0);
                    shData->joyStickPosRight = padGetStickPos(&pad, 1);

                    // Read in touch positions
                    if (hidGetTouchScreenStates(&shData->touchState, 1) == 0)
                        shData->touchState = { 0 };

                    // WyldTube: guardar cuándo se pone y se quita el dedo.
                    {
                        const s32 count = shData->touchState.count;
                        if (count > 0) {
                            shData->touchLastX = static_cast<s32>(shData->touchState.touches[0].x);
                            shData->touchLastY = static_cast<s32>(shData->touchState.touches[0].y);
                        }
                        if ((count > 0) != (shData->touchCountBefore > 0) &&
                            shData->touchEdgeCount < cfg::MaxTouchEdges) {
                            shData->touchEdges[shData->touchEdgeCount++] =
                                { count > 0, shData->touchLastX, shData->touchLastY };
                        }
                        shData->touchCountBefore = count;
                    }

                    const bool launchPressed = ((shData->keysHeld & tsl::cfg::launchCombo) == tsl::cfg::launchCombo) && shData->keysDown & tsl::cfg::launchCombo;
                    // WyldTube: el combo directo hace lo mismo. Este y el de la
                    // tarjeta piden exactamente esos botones (sin las
                    // direcciones de los sticks, bits 16-23), como Ultrahand.
                    const u64 buttonsHeld = shData->keysHeld & 0xFFFFull;
                    auto exactCombo = [&](u64 combo) {
                        return combo != 0 && buttonsHeld == combo && (shData->keysDown & combo);
                    };
                    const bool directPressed = exactCombo(tsl::cfg::directCombo);
                    const bool cardPressed = exactCombo(tsl::cfg::cardCombo);
                    if (cardPressed) {
                        tsl::cfg::ComboRequest = 2;
                        if (!shData->overlayOpen)
                            eventFire(&shData->comboEvent);
                    }
                    else if ((launchPressed || directPressed) && tsl::cfg::CardOpen) {
                        // De la tarjeta a OverTube (o a la ventana que había debajo).
                        tsl::cfg::ComboRequest = 1;
                        if (!shData->overlayOpen)
                            eventFire(&shData->comboEvent);
                    }
                    else if (launchPressed || directPressed) {
                        if (shData->overlayOpen && tsl::cfg::Passthrough) {
                            tsl::cfg::PassthroughExit = true;
                        }
                        else if (shData->overlayOpen) {
                            tsl::Overlay::get()->hide();
                            shData->overlayOpen = false;
                        }
                        else
                            eventFire(&shData->comboEvent);
                    }

                    shData->keysDownPending |= shData->keysDown;
                }

                //20 ms
                s32 idx = 0;
                Result rc = waitObjects(&idx, objects, WaiterObject_Count, 20'000'000ul);
                if (R_SUCCEEDED(rc)) {
                    const bool keepVisible = tsl::cfg::Passthrough && idx == WaiterObject_HomeButton;
                    if (shData->overlayOpen && !keepVisible) {
                        tsl::Overlay::get()->hide();
                        shData->overlayOpen = false;
                    }

                    switch (idx) {
                        case WaiterObject_HomeButton:
                            eventClear(&homeButtonPressEvent);
                            break;
                        case WaiterObject_PowerButton:
                            eventClear(&powerButtonPressEvent);
                            break;
                    }
                } else if (rc != KERNELRESULT(TimedOut)) {
                    ASSERT_FATAL(rc);
                }
            }
        }

    }

    /**
     * @brief Creates a new Gui and changes to it
     *
     * @tparam G Gui to create
     * @tparam Args Arguments to pass to the Gui
     * @param args Arguments to pass to the Gui
     * @return Reference to the newly created Gui
     */
    template<typename G, typename ...Args>
    std::unique_ptr<tsl::Gui>& changeTo(Args&&... args) {
        return Overlay::get()->changeTo<G, Args...>(std::forward<Args>(args)...);
    }

    /**
     * @brief Pops the top Gui from the stack and goes back to the last one
     * @note The Overlay gets closed once there are no more Guis on the stack
     */
    static void goBack() {
        Overlay::get()->goBack();
    }

    static void setNextOverlay(const std::string& ovlPath, std::string origArgs) {

        std::string args = std::filesystem::path(ovlPath).filename();
        args += " " + origArgs + " --skipCombo";

        envSetNextLoad(ovlPath.c_str(), args.c_str());
    }



    /**
     * @brief libtesla's main function
     * @note Call it directly from main passing in argc and argv and returning it e.g `return tsl::loop<OverlayTest>(argc, argv);`
     *
     * @tparam TOverlay Your overlay class
     * @tparam launchFlags \ref LaunchFlags
     * @param argc argc
     * @param argv argv
     * @return int result
     */
    template<typename TOverlay, impl::LaunchFlags launchFlags>
    static inline int loop(int argc, char** argv) {
        static_assert(std::is_base_of_v<tsl::Overlay, TOverlay>, "tsl::loop expects a type derived from tsl::Overlay");

        impl::SharedThreadData shData;

        shData.running = true;

        Thread backgroundThread;
        threadCreate(&backgroundThread, impl::backgroundEventPoller, &shData, nullptr, 0x1000, 0x2c, -2);
        threadStart(&backgroundThread);

        eventCreate(&shData.comboEvent, false);

        auto& overlay = tsl::Overlay::s_overlayInstance;
        overlay = new TOverlay();
        overlay->m_closeOnExit = (u8(launchFlags) & u8(impl::LaunchFlags::CloseOnExit)) == u8(impl::LaunchFlags::CloseOnExit);

        tsl::hlp::doWithSmSession([&overlay]{ overlay->initServices(); });
        overlay->initScreen();
        overlay->changeTo(overlay->loadInitialGui());


        // Argument parsing
        for (u8 arg = 0; arg < argc; arg++) {
            if (strcasecmp(argv[arg], "--skipCombo") == 0) {
                eventFire(&shData.comboEvent);
                overlay->disableNextAnimation();
            }
        }


        while (shData.running) {

            eventWait(&shData.comboEvent, UINT64_MAX);
            eventClear(&shData.comboEvent);
            shData.overlayOpen = true;


            hlp::requestForeground(true);

            overlay->show();
            overlay->clearScreen();


            while (shData.running) {
                overlay->loop();

                {
                    std::scoped_lock lock(shData.dataMutex);
                    // WyldTube: el táctil llega en coordenadas de 1280x720; el lienzo
                    // grande (960x540) se amplía a toda la pantalla, así que se escala.
                    // En la franja (448x720) el factor es 1.
                    const u32 fbH = tsl::cfg::FramebufferHeight ? tsl::cfg::FramebufferHeight : 720;
                    auto toFb = [fbH](s32 v) -> s32 { return fbH == 720 ? v : v * static_cast<s32>(fbH) / 720; };
                    HidTouchScreenState touchState = shData.touchState;
                    for (s32 i = 0; i < touchState.count && i < 16; ++i) {
                        touchState.touches[i].x = toFb(touchState.touches[i].x);
                        touchState.touches[i].y = toFb(touchState.touches[i].y);
                    }
                    tsl::cfg::PassthroughTouch = touchState;  // WyldTube
                    for (size_t i = 0; i < shData.touchEdgeCount; ++i)
                        if (tsl::cfg::TouchEdgeCount < tsl::cfg::MaxTouchEdges) {
                            tsl::cfg::TouchEdge edge = shData.touchEdges[i];
                            edge.x = toFb(edge.x);
                            edge.y = toFb(edge.y);
                            tsl::cfg::TouchEdges[tsl::cfg::TouchEdgeCount++] = edge;
                        }
                    shData.touchEdgeCount = 0;
                    if (!overlay->fadeAnimationPlaying()) {
                        overlay->handleInput(shData.keysDownPending, shData.keysHeld, touchState.count, touchState.touches[0], shData.joyStickPosLeft, shData.joyStickPosRight);
                    }
                    shData.keysDownPending = 0;
                }

                if (overlay->shouldHide())
                    break;

                if (overlay->shouldClose())
                    shData.running = false;
            }

            overlay->clearScreen();
            overlay->resetFlags();

            hlp::requestForeground(false);

            shData.overlayOpen = false;
            eventClear(&shData.comboEvent);
        }

        eventClose(&shData.comboEvent);

        threadWaitForExit(&backgroundThread);
        threadClose(&backgroundThread);

        overlay->exitScreen();
        overlay->exitServices();

        delete overlay;

        return 0;
    }

}


#ifdef TESLA_INIT_IMPL

namespace tsl::cfg {

    u16 LayerWidth  = 0;
    u16 LayerHeight = 0;
    u16 LayerPosX   = 0;
    u16 LayerPosY   = 0;
    u16 FramebufferWidth  = 0;
    u16 FramebufferHeight = 0;
    u16 DesiredFramebufferWidth  = 448;
    u16 DesiredFramebufferHeight = 720;
    u16 PendingFramebufferWidth  = 0;
    u16 PendingFramebufferHeight = 0;
    volatile u32 FrameCounter = 0;
    bool LastResizeFailed = false;
    u64 launchCombo = HidNpadButton_L | HidNpadButton_Down | HidNpadButton_StickR;
    u64 directCombo = HidNpadButton_L | HidNpadButton_R | HidNpadButton_Down;
    u64 cardCombo = HidNpadButton_StickL | HidNpadButton_StickR;
    std::atomic<int> ComboRequest{0};
    void (*ComboHandler)(int request) = nullptr;
    std::atomic<bool> CardOpen{false};
    void (*FrameHook)() = nullptr;
    bool CustomTouch = false;
    bool Passthrough = false;
    bool PassthroughExit = false;
    HidTouchScreenState PassthroughTouch = {};
    TouchEdge TouchEdges[MaxTouchEdges] = {};
    size_t TouchEdgeCount = 0;
}

extern "C" {

    u32 __nx_applet_type = AppletType_None;
    u32 __nx_fs_num_sessions = 1;
    u32  __nx_nv_transfermem_size = 0x40000;
    ViLayerFlags __nx_vi_stray_layer_flags = (ViLayerFlags)0;

    /**
     * @brief libtesla service initializing function to override libnx's
     *
     */
    void __appInit(void) {
        tsl::hlp::doWithSmSession([]{
            ASSERT_FATAL(fsInitialize());
            ASSERT_FATAL(hidInitialize());                          // Controller inputs and Touch
            if (hosversionAtLeast(16,0,0)) {
                ASSERT_FATAL(plInitialize(PlServiceType_User));     // Font data. Use pl:u for 16.0.0+
            } else {
                ASSERT_FATAL(plInitialize(PlServiceType_System));   // Use pl:s for 15.0.1 and below to prevent qlaunch/overlaydisp session exhaustion
            }
            ASSERT_FATAL(pmdmntInitialize());                       // PID querying
            ASSERT_FATAL(hidsysInitialize());                       // Focus control
            ASSERT_FATAL(setsysInitialize());                       // Settings querying
        });
    }

    /**
     * @brief libtesla service exiting function to override libnx's
     *
     */
    void __appExit(void) {
        fsExit();
        hidExit();
        plExit();
        pmdmntExit();
        hidsysExit();
        setsysExit();
    }

}

#endif
