// Pantalla de YouTube del overlay (desde la 1.6.0): inicio con categorías,
// buscador con teclado en pantalla, resultados, página del vídeo con
// "A continuación" y un minirreproductor abajo, como la app de YouTube.
//
// Dos tamaños: la franja de la izquierda (448x720, en filas, para jugar a la
// vez) y la pantalla completa (lienzo de 960x540 ampliado, en cuadrícula, con el vídeo grande y
// "A continuación" al lado), que se cambian con el botón de la cabecera.
//
// Las listas las prepara el Mini (results.txt y results.rgba, ver
// wyldtube_mini.hpp); este archivo solo las pide y las dibuja. Se incluye
// desde main.cpp, después de PipGui y MiniGui.
//
// Mandos: cruceta y A; B atrás; X buscar; Y pausa (en el teclado, borrar);
// L/R -10/+10 s; + ajustes (en el teclado, buscar). También con el táctil:
// toca para elegir y arrastra para desplazar.

#include <deque>
#include <functional>

namespace yt {
    constexpr int kSlop = 12;
    constexpr u64 kMs = 1'000'000ULL;

    // Medidas según el tamaño de la capa (se fijan al crear la pantalla).
    struct Geometry {
        bool full = false;
        int W = 448, H = 720;
        int thumb_w = 128, thumb_h = 72;   // miniaturas que se piden al Mini
        int header_h = 56, chips_h = 48, bar_h = 64;
        int row_h = 90;                    // filas (franja)
        int cols = 1, margin = 24, gap = 16, card_w = 0, card_thumb_h = 0, card_h = 0;  // cuadrícula
        int video_x = 0, video_y = 0, video_w = 448, video_h = 252;  // página del vídeo
        int side_x = 0, side_w = 0, side_top = 0, side_row_h = 100;   // "A continuación" al lado
        int key_w = 43, key_pitch = 46, key_x0 = 9, key_y0 = 440;     // teclado

        std::size_t ThumbPixels() const { return static_cast<std::size_t>(thumb_w) * thumb_h; }

        void Init(int width, int height) {
            *this = Geometry();  // las medidas de la franja, por si se vuelve de la pantalla completa
            W = width;
            H = height;
            // Pantalla completa: lienzo de 960x540 que el sistema amplía a toda
            // la pantalla (a 1280x720 no cabe en los 6 MB del cargador de overlays).
            full = width >= 900;
            if (full) {
                thumb_w = 192;
                thumb_h = 108;
                header_h = 48;
                chips_h = 44;
                bar_h = 56;
                cols = 4;
                margin = 18;
                gap = 12;
                card_w = (W - 2 * margin - (cols - 1) * gap) / cols;
                card_thumb_h = card_w * 9 / 16;
                card_h = card_thumb_h + 74;
                video_x = 18;
                video_y = 12;
                video_w = 624;
                video_h = 351;
                side_x = video_x + video_w + 14;
                side_w = W - side_x - 12;
                side_top = 44;
                side_row_h = 76;
                // Teclado a todo el ancho y más alto: con el táctil, las teclas
                // de 66x40 se quedaban pequeñas.
                key_w = (W - 24) / 10;
                key_pitch = 48;
            } else {
                thumb_w = WYLDTUBE_LIST_THUMB_WIDTH;
                thumb_h = WYLDTUBE_LIST_THUMB_HEIGHT;
                video_w = W;
                video_h = W * 9 / 16;
                key_w = 43;
                key_pitch = 50;
            }
            key_x0 = (W - key_w * 10) / 2;
            key_y0 = H - 6 * key_pitch - 4;
        }
    };
    Geometry G;

    const tsl::Color kBg(0x1, 0x1, 0x1, 0xF);
    const tsl::Color kBgSolid(0x1, 0x1, 0x1, 0xF);

    // Repinta un trozo de fondo sustituyendo lo que haya (drawRect mezcla, y
    // con un fondo transparente las franjas repintadas saldrían más opacas).
    inline void FillBg(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
        const tsl::Color color = r->a(kBg);
        for (s32 py = y; py < y + h; ++py)
            for (s32 px = x; px < x + w; ++px)
                r->setPixel(px, py, color);
    }
    const tsl::Color kSurface(0x2, 0x2, 0x2, 0xF);
    const tsl::Color kFocus(0x3, 0x3, 0x3, 0xF);
    const tsl::Color kText(0xF, 0xF, 0xF, 0xF);
    const tsl::Color kText2(0xA, 0xA, 0xA, 0xF);
    const tsl::Color kRed(0xF, 0x0, 0x0, 0xF);
    const tsl::Color kBlack(0x0, 0x0, 0x0, 0xF);

    const char* const kSearchesPath = WYLDTUBE_DIR "/searches.txt";

    // --- Texto ----------------------------------------------------------------

    int TextWidth(tsl::gfx::Renderer* r, const std::string& text, int size) {
        if (text.empty()) return 0;
        return static_cast<int>(
            r->drawString(text.c_str(), false, 0, 0, size, tsl::style::color::ColorTransparent).first);
    }

    // Posiciones donde empieza cada carácter UTF-8 (y el final).
    std::vector<std::size_t> CharStarts(const std::string& text) {
        std::vector<std::size_t> starts;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) starts.push_back(i);
        }
        starts.push_back(text.size());
        return starts;
    }

    // El texto si cabe; si no, cortado con "..." (búsqueda binaria).
    std::string Ellipsize(tsl::gfx::Renderer* r, const std::string& text, int size, int max_w) {
        if (TextWidth(r, text, size) <= max_w) return text;
        const std::vector<std::size_t> starts = CharStarts(text);
        std::size_t low = 0, high = starts.size() - 1;
        while (low < high) {
            const std::size_t mid = (low + high + 1) / 2;
            if (TextWidth(r, text.substr(0, starts[mid]) + "...", size) <= max_w) low = mid;
            else high = mid - 1;
        }
        std::string cut = text.substr(0, starts[low]);
        while (!cut.empty() && cut.back() == ' ') cut.pop_back();
        return cut + "...";
    }

    // Reparte el texto en hasta max_lines líneas; la última, con "..." si no cabe.
    std::vector<std::string> Wrap(tsl::gfx::Renderer* r, const std::string& text, int size,
                                  int max_w, int max_lines) {
        std::vector<std::string> lines;
        std::string current;
        std::size_t pos = 0;
        while (pos < text.size()) {
            std::size_t end = text.find(' ', pos);
            if (end == std::string::npos) end = text.size();
            const std::string word = text.substr(pos, end - pos);
            pos = end + 1;
            if (word.empty()) continue;
            const std::string candidate = current.empty() ? word : current + " " + word;
            if (current.empty() || TextWidth(r, candidate, size) <= max_w) {
                current = candidate;
                continue;
            }
            if (static_cast<int>(lines.size()) == max_lines - 1) {
                current = candidate + " " + (pos < text.size() ? text.substr(pos) : "");
                break;
            }
            lines.push_back(Ellipsize(r, current, size, max_w));
            current = word;
        }
        if (!current.empty()) lines.push_back(Ellipsize(r, current, size, max_w));
        return lines;
    }

    // Letras vietnamitas (U+1EA0-U+1EF9), que no trae ninguna fuente de la
    // consola: la misma letra con un solo acento de los que sí trae (o sin él).
    constexpr u16 kVietnamese[90] = {
        0x0041, 0x0061, 0x0041, 0x0061, 0x00C1, 0x00E1, 0x00C0, 0x00E0, 0x00C2, 0x00E2,
        0x00C3, 0x00E3, 0x00C2, 0x00E2, 0x00C1, 0x00E1, 0x00C0, 0x00E0, 0x0102, 0x0103,
        0x00C3, 0x00E3, 0x0102, 0x0103, 0x0045, 0x0065, 0x0045, 0x0065, 0x0045, 0x0065,
        0x00C9, 0x00E9, 0x00C8, 0x00E8, 0x00CA, 0x00EA, 0x00CA, 0x00EA, 0x00CA, 0x00EA,
        0x0049, 0x0069, 0x0049, 0x0069, 0x004F, 0x006F, 0x004F, 0x006F, 0x00D3, 0x00F3,
        0x00D2, 0x00F2, 0x00D4, 0x00F4, 0x00D5, 0x00F5, 0x00D4, 0x00F4, 0x00D3, 0x00F3,
        0x00D2, 0x00F2, 0x004F, 0x006F, 0x00D5, 0x00F5, 0x004F, 0x006F, 0x0055, 0x0075,
        0x0055, 0x0075, 0x00DA, 0x00FA, 0x00D9, 0x00F9, 0x0055, 0x0075, 0x0168, 0x0169,
        0x0055, 0x0075, 0x0059, 0x0079, 0x0059, 0x0079, 0x0059, 0x0079, 0x0059, 0x0079,
    };

    void AppendUtf8(std::string& out, u32 cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    // Lo que la fuente de la consola no tiene (emojis y símbolos) fuera; las
    // letras "decoradas" (negritas matemáticas, de ancho completo), a letras
    // normales.
    std::string FontSafe(const std::string& text) {
        std::string out;
        out.reserve(text.size());
        std::size_t i = 0;
        while (i < text.size()) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            int length = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
            if (i + length > text.size()) length = 1;
            u32 cp = c;
            if (length == 2) cp = ((c & 0x1F) << 6) | (text[i + 1] & 0x3F);
            if (length == 3) cp = ((c & 0x0F) << 12) | ((text[i + 1] & 0x3F) << 6) | (text[i + 2] & 0x3F);
            if (length == 4) cp = ((c & 0x07) << 18) | ((text[i + 1] & 0x3F) << 12) |
                                  ((text[i + 2] & 0x3F) << 6) | (text[i + 3] & 0x3F);
            char ascii = 0;
            bool drop = false;
            if (cp >= 0x1D400 && cp <= 0x1D6A3) {
                const u32 index = (cp - 0x1D400) % 52;
                ascii = static_cast<char>(index < 26 ? 'A' + index : 'a' + index - 26);
            } else if (cp >= 0x1D7CE && cp <= 0x1D7FF) {
                ascii = static_cast<char>('0' + (cp - 0x1D7CE) % 10);
            } else if (cp >= 0xFF01 && cp <= 0xFF5E) {
                ascii = static_cast<char>(cp - 0xFEE0);
            } else if (cp == 0x3000) {
                ascii = ' ';
            } else if ((cp >= 0x1F000 && cp <= 0x1FFFF) || (cp >= 0x2600 && cp <= 0x27BF) ||
                       (cp >= 0x2B00 && cp <= 0x2BFF) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
                       (cp >= 0xE0000 && cp <= 0xE007F) || cp == 0x200D || cp == 0x20E3 ||
                       (cp >= 0x2190 && cp <= 0x21FF && cp != 0x2192) || (cp >= 0x2300 && cp <= 0x23FF) ||
                       (cp >= 0x25A0 && cp <= 0x25FF) || cp >= 0x10000) {
                drop = true;
            }
            u32 replacement = 0;
            if (!ascii && !drop && cp >= 0x80) {
                if (cp >= 0x1EA0 && cp <= 0x1EF9) {
                    replacement = kVietnamese[cp - 0x1EA0];
                } else if (cp == 0x01A0 || cp == 0x01A1 || cp == 0x01AF || cp == 0x01B0) {
                    if (!tsl::gfx::Renderer::hasGlyph(cp)) replacement = cp == 0x01A0 ? 'O' : cp == 0x01A1 ? 'o' : cp == 0x01AF ? 'U' : 'u';
                } else if (!tsl::gfx::Renderer::hasGlyph(cp)) {
                    drop = true;  // saldría un cuadro
                }
            }
            if (ascii) {
                out += ascii;
            } else if (replacement) {
                AppendUtf8(out, replacement);
            } else if (!drop) {
                out.append(text, i, length);
            }
            i += length;
        }
        // Sin espacios dobles ni separadores sueltos que dejan los emojis.
        std::string clean;
        for (char ch : out) {
            if (ch == ' ' && (clean.empty() || clean.back() == ' ')) continue;
            clean += ch;
        }
        while (!clean.empty() && clean.back() == ' ') clean.pop_back();
        return clean;
    }

    // Quita el último carácter UTF-8.
    void PopChar(std::string& text) {
        while (!text.empty()) {
            const unsigned char c = static_cast<unsigned char>(text.back());
            text.pop_back();
            if ((c & 0xC0) != 0x80) break;
        }
    }

    std::string Lower(const std::string& text) {
        std::string out = text;
        for (char& c : out) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return out;
    }

    // --- Iconos ---------------------------------------------------------------

    void DrawLogo(tsl::gfx::Renderer* r, s32 x, s32 y) {
        FillRoundRect(r, x, y, 30, 21, 6, r->a(kRed));
        FillTriangle(r, x + 16, y + 10, 10, 1, r->a(kText));
        r->drawString("OverTube", false, x + 36, y + 18, 21, r->a(kText));
    }

    void DrawSearchIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color) {
        r->drawCircle(cx - 3, cy - 3, 8, false, color);
        r->drawCircle(cx - 3, cy - 3, 7, false, color);
        DrawThickLine(r, cx + 3, cy + 3, cx + 9, cy + 9, 3, color);
    }

    void DrawGearIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color, tsl::Color hole) {
        for (int i = 0; i < 8; ++i) {
            const float angle = i * 0.785398f;
            const s32 px = cx + static_cast<s32>(std::cos(angle) * 9.5f);
            const s32 py = cy + static_cast<s32>(std::sin(angle) * 9.5f);
            r->drawRect(px - 2, py - 2, 5, 5, color);
        }
        FillCircle(r, cx, cy, 8, color);
        FillCircle(r, cx, cy, 3, hole);
    }

    void DrawBackIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color) {
        DrawThickLine(r, cx - 8, cy, cx + 8, cy, 3, color);
        DrawThickLine(r, cx - 8, cy, cx - 1, cy - 7, 3, color);
        DrawThickLine(r, cx - 8, cy, cx - 1, cy + 7, 3, color);
    }

    void DrawClockIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color) {
        r->drawCircle(cx, cy, 8, false, color);
        r->drawRect(cx, cy - 5, 2, 6, color);
        r->drawRect(cx, cy, 5, 2, color);
    }

    // --- Datos -----------------------------------------------------------------

    struct ListVideo {
        std::string id;
        std::string title;
        std::string channel;
        std::string duration;
        std::string info;
        std::vector<u16> thumb;  // G.thumb_w x G.thumb_h, vacío si aún no está
        // El Mini ya terminó y su casilla de results.rgba sigue a ceros (no la
        // pudo bajar): no se vuelve a leer.
        bool thumb_missing = false;
        // Texto ya repartido para la fila (se calcula al dibujarla).
        std::vector<std::string> lines;
        std::string channel_line;
        std::string info_line;
        int layout_w = 0;  // ancho para el que se repartió el texto
    };

    struct VideoList {
        enum class Status { None, Loading, Ok, Error };
        std::string kind;
        std::string arg;
        Status status = Status::None;
        std::string error;
        std::vector<ListVideo> items;
        // Miniaturas que el Mini ya bajó a results.rgba (en cualquier orden).
        // En memoria solo están las de alrededor de lo que se ve.
        std::size_t thumbs = 0;
        u64 sent_at = 0;          // cuándo se pidió (o se espera que el Mini lo haga solo)
        u64 timeout = 0;          // a partir de cuándo volver a pedirla
        int attempts = 0;
        int sent_w = -1;          // ancho de miniatura con que se pidió (-1: no se pidió)
        int scroll = 0;
        int focus = 0;
        // Cargar más al llegar al final.
        std::string more;          // lo que dice el Mini: "1" hay más, "0" no, "loading", "error"
        bool more_wanted = false;  // se pidieron más y aún no llegaron
        u64 more_sent_at = 0;
        u64 more_retry_at = 0;     // tras un fallo, no volver a pedir antes de esto
        std::string applied;       // cabecera de results.txt ya aplicada (para no releerlo entero)
        u64 ignore_until = 0;      // recargando: lo de antes del Mini no vale hasta entonces

        bool Is(const std::string& k, const std::string& a) const {
            return status != Status::None && kind == k && arg == a;
        }
        void Reset(const std::string& k, const std::string& a) {
            kind = k;
            arg = a;
            status = Status::Loading;
            error.clear();
            items.clear();
            thumbs = 0;
            sent_at = 0;
            timeout = 0;
            sent_w = -1;
            attempts = 0;
            scroll = 0;
            focus = 0;
            more.clear();
            more_wanted = false;
            more_sent_at = 0;
            more_retry_at = 0;
            applied.clear();
            ignore_until = 0;
        }
    };

    // Como en el Mini (browse.cpp): una lista no pasa de tantos vídeos.
    constexpr std::size_t kMaxListItems = 200;

    // Órdenes al Mini, espaciadas: cmd.txt solo guarda la última, así que dos
    // seguidas muy juntas podrían pisarse.
    struct QueuedCommand {
        std::string text;
        std::string query;  // para "search": se escribe en query.txt justo antes
    };
    std::deque<QueuedCommand> g_commands;
    u64 g_last_command_at = 0;

    void QueueCommand(const std::string& text, const std::string& query = "") {
        g_commands.push_back({text, query});
    }

    void PumpCommands(u64 now) {
        if (g_commands.empty() || now - g_last_command_at < 350 * kMs) return;
        const QueuedCommand command = g_commands.front();
        g_commands.pop_front();
        if (!command.query.empty()) {
            WriteFileAtomic(WYLDTUBE_QUERY_PATH, command.query);
        }
        SendCommand(command.text.c_str());
        g_last_command_at = now;
    }

    std::vector<std::string> SplitTabs(const std::string& line) {
        std::vector<std::string> parts;
        std::size_t pos = 0;
        for (;;) {
            const std::size_t tab = line.find('\t', pos);
            parts.push_back(line.substr(pos, tab == std::string::npos ? std::string::npos : tab - pos));
            if (tab == std::string::npos) break;
            pos = tab + 1;
        }
        return parts;
    }

    std::vector<std::string> ReadLines(const char* path, std::size_t max_lines) {
        std::vector<std::string> lines;
        std::string text;
        if (!ReadFile(path, text, 64 * 1024)) return lines;
        std::size_t pos = 0;
        while (pos < text.size() && lines.size() < max_lines) {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) lines.push_back(line);
            pos = end + 1;
        }
        return lines;
    }

    std::string LastWatchedId() {
        const std::vector<std::string> lines = ReadLines(WYLDTUBE_HISTORY_PATH, 1);
        if (lines.empty()) return "";
        const std::size_t tab = lines[0].find('\t');
        return lines[0].substr(0, tab);
    }

    void SaveSearch(const std::string& query) {
        std::vector<std::string> lines = ReadLines(kSearchesPath, 20);
        std::string text = query + "\n";
        std::size_t kept = 1;
        for (const std::string& line : lines) {
            if (Lower(line) == Lower(query) || kept >= 12) continue;
            text += line + "\n";
            ++kept;
        }
        WriteFileAtomic(kSearchesPath, text);
    }

    // --- Teclado ---------------------------------------------------------------

    const char* const kKeyRows[5][10] = {
        {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
        {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
        {"a", "s", "d", "f", "g", "h", "j", "k", "l", "ñ"},
        {"z", "x", "c", "v", "b", "n", "m", ",", ".", "-"},
        {"á", "é", "í", "ó", "ú", "ü", "'", "?", "!", "&"},
    };
    // Última fila: Espacio (columnas 0-3), Borrar (4-6), Buscar (7-9).
    int SpecialKey(int column) { return column <= 3 ? 0 : column <= 6 ? 1 : 2; }
    int SpecialFirst(int key) { return key == 0 ? 0 : key == 1 ? 4 : 7; }
    int SpecialSpan(int key) { return key == 0 ? 4 : 3; }

    // Icono de "franja" (volver del modo pantalla completa).
    void DrawStripIcon(tsl::gfx::Renderer* r, s32 cx, s32 cy, tsl::Color color) {
        r->drawRect(cx - 11, cy - 8, 22, 2, color);
        r->drawRect(cx - 11, cy + 7, 22, 2, color);
        r->drawRect(cx - 11, cy - 8, 2, 17, color);
        r->drawRect(cx + 10, cy - 8, 2, 17, color);
        r->drawRect(cx - 9, cy - 6, 7, 13, color);
    }
}

class YouTubeGui;

class YouTubeElement : public tsl::elm::Element {
public:
    explicit YouTubeElement(YouTubeGui* gui) : m_gui(gui) {}
    void draw(tsl::gfx::Renderer* renderer) override;
    void layout(u16 parentX, u16 parentY, u16 parentWidth, u16 parentHeight) override {
        this->setBoundaries(parentX, parentY, parentWidth, parentHeight);
    }

private:
    YouTubeGui* m_gui;
};

class YouTubeGui : public tsl::Gui {
public:
    YouTubeGui() {
        yt::G.Init(tsl::cfg::FramebufferWidth, tsl::cfg::FramebufferHeight);
        s_instance = this;
        g_before_resize = &YouTubeGui::BeforeResizeHook;
        wyld_memory::g_low_memory_hook = &YouTubeGui::LowMemoryHook;
        // El Mini lee la calidad de overlay.txt al arrancar; se le recuerda
        // por si se cambió después.
        yt::QueueCommand(g_quality360 ? "calidad 360" : "calidad 240");
        SelectChip(0);
    }
    ~YouTubeGui() {
        if (s_instance == this) {
            s_instance = nullptr;
            g_before_resize = nullptr;
            wyld_memory::g_low_memory_hook = nullptr;
        }
    }

    tsl::elm::Element* createUI() override {
        return new YouTubeElement(this);
    }

    void update() override;
    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState& touch,
                     HidAnalogStickState, HidAnalogStickState) override;
    void Draw(tsl::gfx::Renderer* r);

private:
    using VideoList = yt::VideoList;
    using ListVideo = yt::ListVideo;
    using Status = yt::VideoList::Status;

    enum class Screen { Home, Search, Results, Watch };
    // Zonas que se pueden elegir con la cruceta.
    enum class Zone { Header, Chips, List, Actions, Keys, Suggestions };
    // Cómo se dibuja una lista: filas, cuadrícula o columna junto al vídeo.
    enum class Style { Rows, Grid, Side };

    struct Rect {
        int x, y, w, h;
        bool Contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    };

    Screen Current() const { return m_stack.back(); }

    // --- Navegación ----------------------------------------------------------
    void Push(Screen screen) {
        // Sin límite, saltar de vídeo en vídeo apilaría pantallas para siempre.
        if (m_stack.size() >= 24) m_stack.erase(m_stack.begin() + 1);
        m_stack.push_back(screen);
        EnterScreen();
    }
    bool Pop() {
        if (m_stack.size() <= 1) return false;
        m_stack.pop_back();
        EnterScreen();
        return true;
    }
    void EnterScreen() {
        switch (Current()) {
        case Screen::Home: m_zone = m_home.items.empty() ? Zone::Chips : Zone::List; break;
        case Screen::Search: m_zone = Zone::Keys; break;
        case Screen::Results: m_zone = Zone::List; break;
        case Screen::Watch: m_zone = Zone::Actions; break;
        }
        m_controls_until = 0;
    }

    // La capa cambió de tamaño (franja <-> pantalla completa): nueva geometría,
    // y las miniaturas se vuelven a pedir con el tamaño nuevo.
    // Devuelve de verdad la memoria de las miniaturas (clear() no la suelta):
    // la capa grande necesita un bloque de casi 4 MB.
    void FreeImages(bool release_frames = false) {
        // (Las de la lista que se ve se vuelven a leer solas de results.rgba.)
        for (VideoList* list : {&m_home, &m_search, &m_related}) {
            for (ListVideo& item : list->items) std::vector<u16>().swap(item.thumb);
        }
        std::vector<u16>().swap(m_watch.thumb);
        std::vector<u16>().swap(m_bar_thumb);
        m_bar_thumb_id.clear();
        if (release_frames) m_frames.ReleaseBuffer();
    }
    // Antes de cambiar el tamaño de la capa: las miniaturas (cambian de tamaño).
    // El búfer del vídeo se queda: el framebuffer ya tiene su memoria apartada
    // y soltarlo y volver a pedirlo solo trocearía el heap.
    static void BeforeResizeHook() {
        if (s_instance) s_instance->FreeImages(false);
    }
    // Sin memoria (desde operator new, en cualquier momento): solo miniaturas.
    static void LowMemoryHook() {
        if (s_instance) s_instance->FreeImages(false);
    }
    static inline YouTubeGui* s_instance = nullptr;

    void Relayout() {
        yt::G.Init(tsl::cfg::FramebufferWidth, tsl::cfg::FramebufferHeight);
        FreeImages();
        for (VideoList* list : {&m_home, &m_search, &m_related}) {
            for (ListVideo& item : list->items) {
                item.lines.clear();
                item.layout_w = 0;
                item.thumb_missing = false;  // con el otro tamaño se vuelven a pedir
            }
            list->attempts = 0;
            list->timeout = 0;
            list->scroll = 0;
        }
        m_watch.lines.clear();
        m_watch.layout_w = 0;
        m_watch_scroll = 0;
        m_chip_scroll = 0;
        m_action_scroll = 0;
        m_header_rects.clear();
        m_chip_rects.clear();
        m_action_rects.clear();
    }

    // --- Listas --------------------------------------------------------------
    bool MiniHas(const VideoList& list) const {
        return m_results_kind == list.kind && m_results_arg == list.arg &&
               m_results_thumb_w == yt::G.thumb_w;
    }
    void Request(VideoList& list, const std::string& kind, const std::string& arg,
                 u64 wait_ns = 0) {
        list.Reset(kind, arg);
        const u64 now = NowNs();
        list.sent_at = now;
        if (m_force_fresh) {
            // Recargar: pedirla otra vez a YouTube aunque el Mini ya la tenga;
            // lo de antes en results.txt no vale hasta que el Mini empiece.
            Send(list);
            list.ignore_until = now + 1200 * yt::kMs;
        } else if (MiniHas(list)) {
            list.timeout = now + 1500 * yt::kMs;  // el Mini ya la tiene: se aplica sola
        } else if (wait_ns > 0) {
            list.timeout = now + wait_ns;  // la pide el Mini solo (al cargar un vídeo)
        } else {
            Send(list);
        }
    }
    // keep: la misma lista de antes (el Mini la guarda; si no, la pide otra
    // vez), con las miniaturas a partir de lo que se ve.
    void Send(VideoList& list, bool keep = false) {
        const u64 now = NowNs();
        list.sent_at = now;
        list.timeout = now + (keep ? 6000 : list.kind == "history" || list.kind == "cola" ? 4000 : 9000) * yt::kMs;
        ++list.attempts;
        list.sent_w = yt::G.thumb_w;
        std::string size = yt::G.full || keep ? " " + std::to_string(yt::G.thumb_w) : "";
        if (keep) size += " k" + std::to_string(FirstVisible(list));
        if (list.kind == "search" || list.kind == "shorts") {
            yt::QueueCommand(list.kind + size, list.arg);
        } else if (list.kind == "related" || list.kind == "inicio") {
            yt::QueueCommand(list.kind + " " + list.arg + size);
        } else if (list.kind == "feed") {
            yt::QueueCommand("feed " + list.arg + size);
        } else if (list.kind == "cola") {
            yt::QueueCommand("cola" + size);
        } else {
            yt::QueueCommand("history" + size);
        }
    }
    void Ensure(VideoList& list, u64 now) {
        const bool mini_has_it = MiniHas(list);
        if (mini_has_it && list.status == Status::Ok) list.attempts = 0;
        // Se pidió con otro tamaño de miniatura (p. ej. al volver de la ventana
        // flotante, que abre la franja y luego amplía): pedirla ya con el bueno.
        if (!mini_has_it && list.sent_w >= 0 && list.sent_w != yt::G.thumb_w && !m_results_busy &&
            list.status == Status::Loading) {
            list.attempts = 0;
            Send(list);
            return;
        }
        if (list.status == Status::Loading && !mini_has_it && now > list.timeout) {
            if (list.attempts < 3) {
                Send(list);
            } else {
                list.status = Status::Error;
                list.error = m_mini_running ? "YouTube no responde" : "OverTube Mini no está en marcha";
            }
        } else if (list.status == Status::Ok && !mini_has_it && list.attempts < 3 &&
                   (now > list.timeout || list.sent_w != yt::G.thumb_w) && WindowNeedsThumbs(list)) {
            // results.rgba es ya de otra lista (o de otro tamaño) y faltan
            // miniaturas de lo que se ve: la misma lista otra vez, sin
            // pedirla de nuevo a YouTube.
            Send(list, true);
        }
    }

    // --- Miniaturas de lo que se ve ------------------------------------------
    // Vídeos entre dos alturas de la lista (en píxeles del contenido).
    void RangeOf(const VideoList& list, int from_y, int to_y, int& first, int& last) const {
        first = static_cast<int>(list.items.size());
        last = -1;
        for (int i = 0; i < static_cast<int>(list.items.size()); ++i) {
            const Rect rect = ItemRect(i);
            if (rect.y + rect.h < from_y) continue;
            if (rect.y > to_y) break;
            first = std::min(first, i);
            last = i;
        }
    }
    int ListScroll(const VideoList& list) const {
        return Current() == Screen::Watch && &list == &m_related ? m_watch_scroll : list.scroll;
    }
    // Lo que se ve, con un poco de margen arriba y abajo: lo que se carga.
    void LoadRange(const VideoList& list, int& first, int& last) const {
        const int view = ListBottom() - ListTop();
        const int top = ListScroll(list) - ListBase();
        RangeOf(list, top - view / 4, top + view + view / 2, first, last);
    }
    int FirstVisible(const VideoList& list) const {
        const int top = ListScroll(list) - ListBase();
        int first = 0, last = -1;
        RangeOf(list, top, top + 1, first, last);
        return last < 0 ? 0 : first;
    }
    bool WindowNeedsThumbs(const VideoList& list) {
        if (&list != ActiveList()) return false;
        int first = 0, last = -1;
        LoadRange(list, first, last);
        for (int i = first; i <= last; ++i) {
            const ListVideo& item = list.items[i];
            if (item.thumb.empty() && !item.thumb_missing) return true;
        }
        return false;
    }
    void LoadWindowThumbs(VideoList& list);

    // --- Cargar más al llegar al final ---------------------------------------
    bool NearEnd(VideoList& list) {
        const int count = static_cast<int>(list.items.size());
        const int cols = ListStyle() == Style::Grid ? yt::G.cols : 1;
        if (m_zone == Zone::List && list.focus >= count - cols * 3) return true;
        const int view = ListBottom() - ListTop();
        return ListScroll(list) >= MaxScroll() - view / 2;
    }
    bool MoreLoading(const VideoList& list) const {
        return list.status == Status::Ok && (list.more_wanted || list.more == "loading");
    }
    void MaybeLoadMore(VideoList& list, u64 now) {
        if (list.more_wanted && now - list.more_sent_at > 20000 * yt::kMs) {
            list.more_wanted = false;  // no llegó: otra vez dentro de un rato
            list.more_retry_at = now + 3000 * yt::kMs;
        }
        if (list.status != Status::Ok || list.items.empty() || list.more_wanted ||
            (list.more != "1" && list.more != "error") || now < list.more_retry_at ||
            list.items.size() >= yt::kMaxListItems || !NearEnd(list)) {
            return;
        }
        if (!MiniHas(list)) {
            // El Mini está con otra lista: primero que vuelva a esta.
            if (now > list.timeout && list.attempts < 3) Send(list, true);
            return;
        }
        list.more_wanted = true;
        list.more_sent_at = now;
        yt::QueueCommand("mas " + std::to_string(list.items.size()) + " " + std::to_string(yt::G.thumb_w));
    }

    // --- Deslizar hacia abajo arriba del todo: recargar ------------------------
    static constexpr int kPullToRefresh = 80;  // píxeles que hay que tirar
    int m_pull = 0;             // cuánto se ha tirado (píxeles)
    bool m_pull_armed = false;  // el arrastre empezó arriba del todo
    void Refresh() {
        m_force_fresh = true;
        switch (Current()) {
        case Screen::Home: SelectChip(m_chip); break;
        case Screen::Results: Request(m_search, m_search.kind, m_search.arg); break;
        default: break;
        }
        m_force_fresh = false;
    }
    bool m_force_fresh = false;

    // ¿Cabe un bloque de este tamaño dejando margen para lo demás?
    static bool HasRoomFor(std::size_t bytes) {
        constexpr std::size_t kReserve = 900 * 1024;
        return tsl::hlp::heapFreeBytes() > bytes + kReserve;
    }

    void PollResults();
    // Falso si results.txt estaba a medias (se vuelve a mirar en la siguiente vuelta).
    bool Apply(VideoList& list, const std::string& status, const std::string& error,
               const std::string& body, std::size_t count, const std::string& more);

    VideoList* ActiveList() {
        switch (Current()) {
        case Screen::Home: return &m_home;
        case Screen::Results: return &m_search;
        case Screen::Watch: return &m_related;
        default: return nullptr;
        }
    }

    // --- Inicio ----------------------------------------------------------------
    static constexpr int kChipCount = 9;
    static constexpr int kQueueChip = 4;
    std::string ChipName(int chip) const {
        // Con sesión de YouTube, "Todo" son las recomendaciones de la cuenta.
        static const char* const names[kChipCount] = {"Todo", "Shorts", "Suscripciones",
                                                      "Historial", "Cola", "Música",
                                                      "Videojuegos", "Noticias", "En directo"};
        if (chip == 0 && m_signed_in) return "Para ti";
        if (chip == kQueueChip && m_state.queue > 0) return "Cola (" + std::to_string(m_state.queue) + ")";
        return names[chip];
    }
    void SelectChip(int chip) {
        m_chip = chip;
        m_signed_in = SignedIn();
        switch (chip) {
        case 0: {
            const std::string last = yt::LastWatchedId();
            if (m_signed_in) Request(m_home, "feed", "home");
            else if (last.empty()) Request(m_home, "search", "tendencias");
            else Request(m_home, "inicio", last);  // sin Shorts (tienen su pestaña)
            break;
        }
        // Shorts: los populares (al abrir uno, le siguen los demás de la lista).
        case 1: Request(m_home, "shorts", "shorts"); break;
        case 2: Request(m_home, "feed", "subs"); break;
        case 3: Request(m_home, "history", ""); break;
        case kQueueChip: ReloadQueue(); break;
        case 5: Request(m_home, "search", "música"); break;
        case 6: Request(m_home, "search", "videojuegos"); break;
        case 7: Request(m_home, "search", "noticias"); break;
        default: Request(m_home, "search", "en directo"); break;
        }
    }
    bool m_signed_in = false;

    // --- Buscador ----------------------------------------------------------------
    int MaxSuggestions() const { return std::max(1, (yt::G.key_y0 - 76) / 44); }
    void OpenSearch(bool keep_text) {
        if (!keep_text) m_query.clear();
        m_key_row = 1;
        m_key_col = 0;
        LoadSuggestions();
        Push(Screen::Search);
    }
    void LoadSuggestions() {
        m_suggestions.clear();
        const std::string typed = yt::Lower(m_query);
        for (const std::string& line : yt::ReadLines(yt::kSearchesPath, 20)) {
            if (typed.empty() || yt::Lower(line).find(typed) != std::string::npos) {
                m_suggestions.push_back(line);
            }
            if (static_cast<int>(m_suggestions.size()) >= MaxSuggestions()) break;
        }
        m_suggestion = m_suggestions.empty() ? 0 :
            std::min<int>(m_suggestion, static_cast<int>(m_suggestions.size()) - 1);
    }
    void TypeKey(const std::string& text) {
        if (m_query.size() < 120) m_query += text;
        LoadSuggestions();
    }
    void Backspace() {
        yt::PopChar(m_query);
        LoadSuggestions();
    }
    void RunSearch(const std::string& query) {
        std::string clean = query;
        while (!clean.empty() && clean.back() == ' ') clean.pop_back();
        while (!clean.empty() && clean.front() == ' ') clean.erase(0, 1);
        if (clean.empty()) return;
        m_query = clean;
        yt::SaveSearch(clean);
        Request(m_search, "search", clean);
        // El buscador se sustituye por los resultados (atrás vuelve a lo de antes).
        if (Current() == Screen::Search) m_stack.pop_back();
        if (Current() == Screen::Results) m_stack.pop_back();
        Push(Screen::Results);
    }
    void PressKey(int row, int col) {
        if (row < 5) {
            TypeKey(yt::kKeyRows[row][col]);
            return;
        }
        switch (yt::SpecialKey(col)) {
        case 0: TypeKey(" "); break;
        case 1: Backspace(); break;
        default: RunSearch(m_query); break;
        }
    }
    // Tecla bajo un punto (fila 5: Espacio, Borrar y Buscar). Falso si no hay.
    static bool KeyAt(int x, int y, int& row, int& col) {
        const yt::Geometry& g = yt::G;
        if (y < g.key_y0 || x < g.key_x0 || x >= g.key_x0 + 10 * g.key_w) return false;
        row = (y - g.key_y0) / g.key_pitch;
        col = Clamp((x - g.key_x0) / g.key_w, 0, 9);
        return row >= 0 && row <= 5;
    }
    // Caja de búsqueda (la "x" de vaciar está en su extremo derecho).
    static Rect SearchBox() {
        const yt::Geometry& g = yt::G;
        return g.full ? Rect{120, 8, g.W - 240, 40} : Rect{48, 8, g.W - 60, 40};
    }

    // --- Vídeo -------------------------------------------------------------------
    bool VideoActive() const {
        return m_state.state == "playing" || m_state.state == "paused" || m_state.state == "loading";
    }
    void OpenWatch(const ListVideo& video) {
        m_watch = video;
        m_watch.lines.clear();
        m_watch.layout_w = 0;
        const bool already = m_state.video_id == video.id && VideoActive();
        m_watch_confirmed = already;
        if (!already) {
            yt::QueueCommand("play " + video.id);  // sin segundo: donde se dejó
            m_state.state = "loading";
        }
        // Al cargar el vídeo, el Mini pide solo su "a continuación".
        Request(m_related, "related", video.id, already ? 0 : 15000 * yt::kMs);
        if (Current() == Screen::Watch) m_stack.pop_back();
        Push(Screen::Watch);
        m_action = 1;
        m_watch_scroll = 0;
    }
    void OpenCurrentVideo() {
        if (m_state.video_id.empty()) return;
        ListVideo video;
        video.id = m_state.video_id;
        video.title = m_state.title;
        video.channel = m_state.author;
        if (!LoadThumbnail(yt::G.thumb_w, yt::G.thumb_h, video.thumb)) video.thumb.clear();
        OpenWatch(video);
    }
    void FollowAutoplay();
    void TogglePlay() {
        if (!VideoActive() && m_state.video_id.empty()) return;
        SendCommand("toggle");
        m_state.state = m_state.state == "playing" ? "paused" : "playing";
    }
    void Seek(int seconds) {
        if (!VideoActive()) return;
        char command[24];
        std::snprintf(command, sizeof(command), "seek %d", seconds);
        yt::QueueCommand(command);
    }
    void OpenPip() {
        g_pip_wanted = true;
        tsl::changeTo<PipGui>();
    }

    static constexpr int kActionCount = 7;
    std::string ActionName(int action) const {
        switch (action) {
        case 0: return "-10 s";
        case 1: return m_state.state == "playing" ? "Pausar" : "Reproducir";
        case 2: return "+10 s";
        case 3: return m_state.queue > 0 ? "Siguiente (cola)" : "Siguiente";
        case 4: return "Ventana flotante";
        case 5: return "Velocidad: " + SpeedName(m_state.speed);
        default: return m_state_autoplay ? "Automática: sí" : "Automática: no";
        }
    }
    void RunAction(int action) {
        switch (action) {
        case 0: Seek(-10); break;
        case 1: TogglePlay(); break;
        case 2: Seek(10); break;
        case 3: {
            // Primero la cola; si no hay, lo primero de "A continuación".
            ListVideo queued;
            if (FirstInQueue(queued)) OpenWatch(queued);
            else if (!m_related.items.empty()) OpenWatch(m_related.items.front());
            break;
        }
        case 4: OpenPip(); break;
        case 5:
            m_state.speed = NextSpeed(m_state.speed);
            yt::QueueCommand("speed " + std::to_string(m_state.speed));
            ShowToast("Velocidad: " + SpeedName(m_state.speed));
            break;
        default:
            m_state_autoplay = !m_state_autoplay;
            yt::QueueCommand(m_state_autoplay ? "autoplay 1" : "autoplay 0");
            break;
        }
    }
    void HeaderAction(int item) {
        if (item == 0) OpenSearch(Current() == Screen::Results);
        else if (item == 1) SetFullscreen(!yt::G.full);
        else tsl::changeTo<MiniGui>();
    }

    // --- Cola -------------------------------------------------------------------
    // El primero de la cola (cola.txt, lo escribe el Mini).
    bool FirstInQueue(ListVideo& video) const {
        const std::vector<std::string> lines = yt::ReadLines(WYLDTUBE_QUEUE_PATH, 1);
        if (lines.empty()) return false;
        const std::vector<std::string> parts = yt::SplitTabs(lines[0]);
        if (parts.empty() || parts[0].size() != 11) return false;
        video = ListVideo();
        video.id = parts[0];
        if (parts.size() > 1) video.title = yt::FontSafe(parts[1]);
        if (parts.size() > 2) video.channel = yt::FontSafe(parts[2]);
        return true;
    }
    // La pestaña Cola, pedida otra vez al Mini (tras añadir o quitar).
    void ReloadQueue() {
        m_home.Reset("cola", "");
        Send(m_home);
    }
    // Añade un vídeo a la cola o, en la pestaña Cola, lo quita.
    void ToggleQueue(VideoList& list, int index) {
        if (index < 0 || index >= static_cast<int>(list.items.size())) return;
        const ListVideo& item = list.items[index];
        if (list.kind == "cola") {
            yt::QueueCommand("cola-del " + item.id);
            m_state.queue = std::max(0, m_state.queue - 1);
            ShowToast("Quitado de la cola");
            if (&list == &m_home) ReloadQueue();
            return;
        }
        std::string line = item.id + "\t" + item.title + "\t" + item.channel + "\t" + item.duration;
        for (char& c : line) if (c == '\n' || c == '\r') c = ' ';
        yt::QueueCommand("cola-add", line);
        ++m_state.queue;
        ShowToast("Añadido a la cola (" + std::to_string(m_state.queue) + ")");
    }
    void QueueFocused() {
        VideoList* list = ActiveList();
        if (!list || m_zone != Zone::List) return;
        ToggleQueue(*list, list->focus);
    }

    // --- Aviso breve abajo (cola, velocidad) ---------------------------------------
    void ShowToast(const std::string& text) {
        m_toast = text;
        m_toast_until = NowNs() + 2000 * yt::kMs;
    }
    void DrawToast(tsl::gfx::Renderer* r);

    // --- Lo ya visto de cada vídeo (posiciones.txt, lo escribe el Mini) ----------
    struct Watched {
        std::string id;
        long long ms = 0;
        long long duration = 0;
    };
    void LoadWatched() {
        m_watched.clear();
        for (const std::string& line : yt::ReadLines(WYLDTUBE_POSITIONS_PATH, 200)) {
            const std::vector<std::string> parts = yt::SplitTabs(line);
            if (parts.size() < 3 || parts[0].size() != 11) continue;
            m_watched.push_back({parts[0], std::atoll(parts[1].c_str()), std::atoll(parts[2].c_str())});
        }
    }
    // Parte vista (0 a 1) de un vídeo a medias, o 0.
    float WatchedFraction(const std::string& id) const {
        for (const Watched& item : m_watched) {
            if (item.id == id) {
                return item.duration > 0 ? std::min(1.0f, static_cast<float>(item.ms) / item.duration) : 0.0f;
            }
        }
        return 0.0f;
    }

    // --- Geometría de las listas -------------------------------------------------
    Style ListStyle() const {
        if (Current() == Screen::Watch) return yt::G.full ? Style::Side : Style::Rows;
        return yt::G.full ? Style::Grid : Style::Rows;
    }
    // Posición de un vídeo dentro de la lista (sin desplazamiento).
    Rect ItemRect(int index) const {
        const yt::Geometry& g = yt::G;
        switch (ListStyle()) {
        case Style::Grid: {
            const int col = index % g.cols;
            const int row = index / g.cols;
            return {g.margin + col * (g.card_w + g.gap), row * g.card_h, g.card_w, g.card_h};
        }
        case Style::Side: return {g.side_x, index * g.side_row_h, g.side_w, g.side_row_h};
        default: return {0, index * g.row_h, g.W, g.row_h};
        }
    }
    int ContentHeight(int count) const {
        if (count <= 0) return 140;
        const Rect last = ItemRect(count - 1);
        return last.y + last.h + 8;
    }
    bool MiniBarVisible() const {
        return (Current() == Screen::Home || Current() == Screen::Results) &&
               !m_state.video_id.empty() && VideoActive();
    }
    int ListTop() const {
        const yt::Geometry& g = yt::G;
        switch (Current()) {
        case Screen::Home: return g.header_h + g.chips_h;
        case Screen::Results: return g.header_h;
        case Screen::Watch: return g.full ? g.side_top : g.video_h;
        default: return 0;
        }
    }
    int ListBottom() const {
        return MiniBarVisible() ? yt::G.H - yt::G.bar_h : yt::G.H;
    }
    // En la franja, "A continuación" va debajo de los datos del vídeo.
    int ListBase() const {
        return Current() == Screen::Watch && !yt::G.full ? m_watch_info_h : 0;
    }
    int& Scroll() {
        if (Current() == Screen::Watch) return m_watch_scroll;
        VideoList* list = ActiveList();
        static int none = 0;
        return list ? list->scroll : none;
    }
    // Debajo del último vídeo, sitio para el circulito de "cargando más".
    int FooterHeight(const VideoList& list) const {
        return list.status == Status::Ok && !list.items.empty() &&
               (list.more == "1" || list.more == "error" || MoreLoading(list)) ? 64 : 0;
    }
    int MaxScroll() {
        VideoList* list = ActiveList();
        const int count = list ? static_cast<int>(list->items.size()) : 0;
        const int footer = list ? FooterHeight(*list) : 0;
        return std::max(0, ListBase() + ContentHeight(count) + footer - (ListBottom() - ListTop()));
    }
    void KeepFocusVisible();
    // Vídeo de la lista bajo un punto de la pantalla (-1 = ninguno).
    int ItemAt(int x, int y) {
        VideoList* list = ActiveList();
        if (!list || y < ListTop() || y >= ListBottom()) return -1;
        const int content_y = y - ListTop() + Scroll() - ListBase();
        for (int i = 0; i < static_cast<int>(list->items.size()); ++i) {
            if (ItemRect(i).Contains(x, content_y)) return i;
        }
        return -1;
    }

    // --- Entrada -------------------------------------------------------------
    void Move(int dx, int dy);
    void Activate();
    bool Back();
    // Zona de la flecha de minimizar (arriba a la izquierda del vídeo).
    Rect MinimizeRect() const {
        return {yt::G.video_x, yt::G.video_y, 56, 50};
    }
    void HandleTouch(u64 now);
    void Tap(int x, int y);

    // --- Dibujo --------------------------------------------------------------
    void DrawItem(tsl::gfx::Renderer* r, ListVideo& item, const Rect& rect, bool focused);
    void DrawList(tsl::gfx::Renderer* r, VideoList& list);
    void DrawListStatus(tsl::gfx::Renderer* r, VideoList& list, s32 x, s32 y);
    void DrawHeader(tsl::gfx::Renderer* r, bool results);
    void DrawChips(tsl::gfx::Renderer* r, s32 y);
    void DrawMiniBar(tsl::gfx::Renderer* r);
    void DrawSearch(tsl::gfx::Renderer* r);
    void DrawWatch(tsl::gfx::Renderer* r);
    void DrawWatchInfo(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w);
    void DrawVideo(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h);
    s32 DrawPill(tsl::gfx::Renderer* r, s32 x, s32 y, const std::string& text, bool selected,
                 bool focused);
    // Fila de pastillas que se desplaza para que se vea la elegida. Guarda
    // dónde quedó cada una (para el táctil).
    void DrawPillRow(tsl::gfx::Renderer* r, s32 x0, s32 y, s32 right, int count, int chosen,
                     bool focused, int selected, int& scroll, std::vector<Rect>& rects,
                     const std::function<std::string(int)>& name);

    std::vector<Screen> m_stack{Screen::Home};
    Zone m_zone = Zone::Chips;
    int m_header_item = 0;  // 0 buscar, 1 tamaño de la pantalla, 2 ajustes
    std::vector<Rect> m_header_rects;

    VideoList m_home;
    VideoList m_search;
    VideoList m_related;
    int m_chip = 0;
    int m_chip_scroll = 0;
    std::vector<Rect> m_chip_rects;
    int m_action_scroll = 0;
    std::vector<Rect> m_action_rects;

    std::string m_query;
    std::vector<std::string> m_suggestions;
    int m_suggestion = 0;
    int m_key_row = 1;
    int m_key_col = 0;

    ListVideo m_watch;
    bool m_watch_confirmed = false;
    int m_action = 1;
    int m_watch_scroll = 0;
    int m_watch_info_h = 150;
    u64 m_controls_until = 0;

    // Estado del Mini.
    MiniState m_state;
    bool m_state_autoplay = true;
    bool m_mini_running = true;
    int m_auto_launches = 0;
    std::string m_watch_src_title;  // con qué título y canal se colocó la página del vídeo
    std::string m_watch_src_meta;  // relanzamientos del Mini en esta sesión del overlay
    u64 m_next_state = 0;
    u64 m_next_running = 0;
    u64 m_next_results = 0;
    std::string m_results_kind;
    std::string m_results_arg;
    int m_results_thumb_w = 0;
    bool m_results_busy = false;
    FrameClient& m_frames = SharedFrames();
    std::string m_bar_thumb_id;
    std::vector<u16> m_bar_thumb;
    VideoList* m_last_active = nullptr;
    u64 m_next_replenish = 0;
    u64 m_next_window = 0;

    // Táctil y cruceta.
    u64 m_last_update = 0;
    bool m_touch_down = false;
    bool m_touch_moved = false;
    int m_touch_x = 0, m_touch_y = 0;
    int m_touch_scroll = 0;
    int m_touch_row = 0;  // 0 lista, 1 pastillas de inicio, 2 acciones del vídeo
    // Se usa el táctil: sin recuadro de la cruceta y sin recolocar las filas de
    // pastillas para que se vea el foco (eso deshacía el arrastre con el dedo).
    bool m_keys_by_touch = false;
    u64 m_erase_next = 0;         // Borrar mantenido: cuándo borrar otra letra
    bool m_erase_repeated = false;  // ya borró mientras se mantenía (al soltar, nada más)
    u64 m_shoulder = 0;  // L o R pulsado solo: salta al soltarlo si no fue parte de un combo
    u64 m_repeat_at = 0;
    u64 m_held_dir = 0;
    u64 m_touch_down_at = 0;
    bool m_long_fired = false;  // mantener pulsado ya añadió a la cola (al soltar, nada más)
    std::string m_toast;
    u64 m_toast_until = 0;
    std::vector<Watched> m_watched;
    u64 m_next_watched = 0;
    int m_mini_queue = -1;  // lo último que dijo el Mini de la cola
};

// -------------------------------------------------------------------------
// Actualización
// -------------------------------------------------------------------------

void YouTubeGui::update() {
    const u64 now = NowNs();
    UpdateCanvas(true);
    if (yt::G.W != tsl::cfg::FramebufferWidth || yt::G.H != tsl::cfg::FramebufferHeight) {
        Relayout();
    }
    if (g_hide_overlay) {
        g_hide_overlay = false;
        tsl::Overlay::get()->hide();
        return;
    }
    g_to_youtube = false;  // ya está en YouTube
    if (g_open_settings) {  // la rueda de la ventana flotante
        g_open_settings = false;
        tsl::changeTo<MiniGui>();
        return;
    }
    if (now >= m_next_state) {
        m_next_state = now + 500 * yt::kMs;
        m_state = ReadState();
        // La cola cambió en el Mini (sonó el primero, por ejemplo): la pestaña Cola se pone al día.
        if (m_state.queue != m_mini_queue) {
            m_mini_queue = m_state.queue;
            if (Current() == Screen::Home && m_chip == kQueueChip && m_home.kind == "cola" &&
                m_home.status != Status::Loading) {
                ReloadQueue();
            }
        }
        m_state.title = yt::FontSafe(m_state.title);
        m_state.author = yt::FontSafe(m_state.author);
        std::string text;
        if (ReadFile(WYLDTUBE_STATE_PATH, text, 8192)) {
            m_state_autoplay = FindValue(text, "autoplay") != "0";
        }
        if (m_state.thumb != m_bar_thumb_id) {
            m_bar_thumb_id = m_state.thumb;
            const int bar_w = (yt::G.bar_h - 1) * 16 / 9;
            if (m_bar_thumb_id.empty() || !LoadThumbnail(bar_w, yt::G.bar_h - 1, m_bar_thumb)) {
                m_bar_thumb.clear();
            }
        }
        FollowAutoplay();
    }
    if (now >= m_next_running) {
        m_next_running = now + 2000 * yt::kMs;
        m_mini_running = MiniRunning();
        // Si el Mini se ha caído, se vuelve a lanzar (pocas veces por sesión
        // del overlay, por si cayera en bucle). Después «Volver a poner el
        // último vídeo» lo retoma donde iba.
        if (!m_mini_running && m_auto_launches < 2) {
            ++m_auto_launches;
            m_mini_running = LaunchMini();
            m_next_running = now + 4000 * yt::kMs;
        }
    }
    if (now >= m_next_results) {
        m_next_results = now + 250 * yt::kMs;
        PollResults();
    }
    if (now >= m_next_watched) {
        m_next_watched = now + 3000 * yt::kMs;
        LoadWatched();
        // Se inició (o cerró) sesión mientras tanto: "Todo" pasa a ser
        // "Para ti" con las recomendaciones de la cuenta, y al revés.
        const bool signed_in = SignedIn();
        if (signed_in != m_signed_in) {
            m_signed_in = signed_in;
            if (Current() == Screen::Home && m_chip == 0) SelectChip(0);
        }
    }
    if (VideoActive() || Current() == Screen::Watch) {
        m_frames.Update();
    }
    if (VideoList* list = ActiveList()) {
        if (list != m_last_active) {
            // En pantalla completa cada lista con miniaturas ocupa ~1,2 MB: solo
            // se guardan las de la que se ve (las otras se vuelven a pedir).
            if (yt::G.full) {
                for (VideoList* other : {&m_home, &m_search, &m_related}) {
                    if (other == list) continue;
                    for (ListVideo& item : other->items) std::vector<u16>().swap(item.thumb);
                    other->attempts = 0;
                    other->timeout = 0;
                }
            }
            m_last_active = list;
        }
        Ensure(*list, now);
        if (now >= m_next_window) {
            m_next_window = now + 150 * yt::kMs;
            LoadWindowThumbs(*list);
        }
        MaybeLoadMore(*list, now);
    }
    if (now >= m_next_replenish) {
        m_next_replenish = now + 2000 * yt::kMs;
        wyld_memory::Replenish();
    }
    yt::PumpCommands(now);
    HandleTouch(now);
    m_last_update = now;
}

// Si el vídeo de la página cambió solo (reproducción automática), seguirlo.
void YouTubeGui::FollowAutoplay() {
    if (Current() != Screen::Watch) return;
    if (m_state.video_id == m_watch.id) {
        m_watch_confirmed = true;
        return;
    }
    if (!m_watch_confirmed || m_state.video_id.empty() || !VideoActive()) return;
    ListVideo next;
    for (const ListVideo& item : m_related.items) {
        if (item.id == m_state.video_id) next = item;
    }
    next.id = m_state.video_id;
    // Si no está en la lista, título y canal se quedan vacíos: DrawWatchInfo
    // usa los del Mini (aún pueden ser los del vídeo anterior un momento).
    next.lines.clear();
    next.layout_w = 0;
    m_watch = next;
    m_watch_scroll = 0;
    Request(m_related, "related", next.id, 15000 * yt::kMs);
}

void YouTubeGui::PollResults() {
    // Primero solo la cabecera: con listas largas, results.txt pasa de 30 KB
    // y no hace falta releerlo entero si solo cambiaron las miniaturas.
    std::string text;
    if (!ReadFile(WYLDTUBE_RESULTS_PATH, text, 1024)) return;
    std::size_t separator = text.find("---\n");
    if (separator == std::string::npos) return;
    std::string header = text.substr(0, separator);
    const std::string kind = FindValue(header, "kind");
    const std::string arg = FindValue(header, "arg");
    const std::string status = FindValue(header, "status");
    const std::size_t count = std::strtoul(FindValue(header, "count").c_str(), nullptr, 10);
    const std::size_t thumbs = std::strtoul(FindValue(header, "thumbs").c_str(), nullptr, 10);
    const std::string thumb_w = FindValue(header, "thumbw");
    const std::string more = FindValue(header, "more");
    m_results_kind = kind;
    m_results_arg = arg;
    m_results_thumb_w = thumb_w.empty() ? WYLDTUBE_LIST_THUMB_WIDTH : std::atoi(thumb_w.c_str());
    m_results_busy = status == "loading" || (status == "ok" && thumbs < count);
    if (m_results_thumb_w != yt::G.thumb_w) return;  // otro tamaño: es de antes del cambio
    // Lo que cuenta para la lista (las miniaturas bajadas no: se miran aparte).
    const std::string signature = kind + "\n" + arg + "\n" + status + "\n" + std::to_string(count) +
                                  "\n" + more + "\n" + FindValue(header, "error");
    for (VideoList* list : {&m_home, &m_search, &m_related}) {
        if (!list->Is(kind, arg)) continue;
        if (list->ignore_until != 0) {
            if (status != "loading" && NowNs() < list->ignore_until) continue;  // aún es la de antes
            list->ignore_until = 0;
        }
        list->thumbs = thumbs;
        if (list->applied == signature && list->items.size() == count) continue;
        if (text.size() >= 1024 || separator + 4 > text.size()) {
            // Entero (una vez para todas las listas que coincidan).
            if (!ReadFile(WYLDTUBE_RESULTS_PATH, text, 160 * 1024)) return;
            separator = text.find("---\n");
            if (separator == std::string::npos) return;
            header = text.substr(0, separator);
            // Cambió entre las dos lecturas: en la siguiente vuelta.
            if (FindValue(header, "count") != std::to_string(count) || FindValue(header, "kind") != kind ||
                FindValue(header, "arg") != arg) {
                return;
            }
        }
        if (Apply(*list, status, FindValue(header, "error"), text.substr(separator + 4), count, more)) {
            list->applied = signature;
        }
    }
}

bool YouTubeGui::Apply(VideoList& list, const std::string& status, const std::string& error,
                       const std::string& body, std::size_t count, const std::string& more) {
    if (status == "loading") {
        if (list.status != Status::Ok) list.status = Status::Loading;
        return true;
    }
    if (status == "error") {
        list.status = Status::Error;
        list.error = error.empty() ? "No se pudo cargar" : error;
        return true;
    }
    if (status != "ok") return true;

    std::vector<ListVideo> parsed;
    parsed.reserve(count);
    std::size_t pos = 0;
    while (pos < body.size()) {
        std::size_t end = body.find('\n', pos);
        if (end == std::string::npos) break;  // línea a medias
        const std::vector<std::string> parts = yt::SplitTabs(body.substr(pos, end - pos));
        pos = end + 1;
        if (parts.size() < 5 || parts[0].size() != 11) continue;
        ListVideo item;
        item.id = parts[0];
        item.title = yt::FontSafe(parts[1]);
        item.channel = yt::FontSafe(parts[2]);
        item.duration = parts[3];
        item.info = yt::FontSafe(parts[4]);
        parsed.push_back(std::move(item));
    }
    if (parsed.size() != count) return false;  // el archivo se estaba escribiendo
    // Lo que ya había se queda (con sus miniaturas y su texto repartido): lo
    // normal es que la lista solo crezca por el final.
    const std::size_t before = list.items.size();
    std::size_t common = 0;
    while (common < before && common < parsed.size() && list.items[common].id == parsed[common].id) {
        ++common;
    }
    if (common == before) {
        for (std::size_t i = before; i < parsed.size(); ++i) list.items.push_back(std::move(parsed[i]));
    } else if (common == parsed.size()) {
        list.items.resize(common);  // el Mini tiene menos (se reinició): se queda en lo suyo
    } else {
        list.items = std::move(parsed);
        list.scroll = 0;
    }
    if (list.focus >= static_cast<int>(list.items.size())) {
        list.focus = std::max(0, static_cast<int>(list.items.size()) - 1);
    }
    list.status = Status::Ok;
    const bool grew = list.items.size() > before;
    if (list.more_wanted && (grew || more == "0" || more == "error")) {
        list.more_wanted = false;
        if (!grew && more == "error") {
            ShowToast("No se pudieron cargar más vídeos");
            list.more_retry_at = NowNs() + 5000 * yt::kMs;
        }
    }
    list.more = more;
    return true;
}

// Las miniaturas de lo que se ve (y un poco más) se leen de results.rgba; las
// de lejos se sueltan. Así una lista de 200 vídeos ocupa lo mismo que una de 30.
void YouTubeGui::LoadWindowThumbs(VideoList& list) {
    if (list.items.empty()) return;
    int first = 0, last = -1;
    LoadRange(list, first, last);
    // Se guardan las de una pantalla más arriba y abajo.
    const int view = ListBottom() - ListTop();
    const int top = ListScroll(list) - ListBase();
    int keep_first = 0, keep_last = -1;
    RangeOf(list, top - view, top + 2 * view, keep_first, keep_last);
    for (int i = 0; i < static_cast<int>(list.items.size()); ++i) {
        if ((i < keep_first || i > keep_last) && !list.items[i].thumb.empty()) {
            std::vector<u16>().swap(list.items[i].thumb);
        }
    }
    if (!MiniHas(list) || list.status != Status::Ok || last < first) return;
    const std::size_t pixels = yt::G.ThumbPixels();
    FILE* file = nullptr;
    int loaded = 0;
    // Primero las de arriba de lo que se ve.
    for (int i = first; i <= last && loaded < 8; ++i) {
        ListVideo& item = list.items[i];
        if (!item.thumb.empty() || item.thumb_missing) continue;
        // El overlay tiene solo ~6 MB de heap y sin excepciones: quedarse sin
        // memoria lo cerraría (y tumbaría el cargador). Si queda poca, se sueltan
        // las miniaturas de las otras listas y, si aún no basta, se dejan sin cargar.
        if (!HasRoomFor(pixels * 2)) {
            for (VideoList* other : {&m_home, &m_search, &m_related}) {
                if (other == &list) continue;
                for (ListVideo& video : other->items) std::vector<u16>().swap(video.thumb);
            }
            if (!HasRoomFor(pixels * 2)) break;
        }
        if (!file) {
            file = std::fopen(WYLDTUBE_RESULTS_THUMBS_PATH, "rb");
            if (!file) return;
        }
        item.thumb.resize(pixels);
        std::fseek(file, static_cast<long>(static_cast<std::size_t>(i) * pixels * 2), SEEK_SET);
        // Por bajar, la casilla está a ceros (las bajadas llevan alfa).
        if (std::fread(item.thumb.data(), 2, pixels, file) != pixels || item.thumb[0] == 0 ||
            item.thumb[pixels - 1] == 0) {
            std::vector<u16>().swap(item.thumb);
            // El Mini ya bajó todas y esta sigue vacía: no la pudo bajar.
            if (list.thumbs >= list.items.size() && !m_results_busy) item.thumb_missing = true;
            continue;
        }
        for (u16& px : item.thumb) px |= 0xF000;  // opaca siempre
        ++loaded;
    }
    if (file) std::fclose(file);
    if (loaded == 0) return;
    // Si mientras tanto el Mini empezó otra lista, esas miniaturas no valen.
    std::string again;
    if (ReadFile(WYLDTUBE_RESULTS_PATH, again, 1024) &&
        (FindValue(again, "kind") != list.kind || FindValue(again, "arg") != list.arg)) {
        for (int i = first; i <= last; ++i) std::vector<u16>().swap(list.items[i].thumb);
    }
}

// -------------------------------------------------------------------------
// Entrada
// -------------------------------------------------------------------------

bool YouTubeGui::handleInput(u64 keysDown, u64 keysHeld, const HidTouchState&,
                             HidAnalogStickState, HidAnalogStickState) {
    const u64 now = NowNs();
    if (keysDown & (HidNpadButton_A | HidNpadButton_X | HidNpadButton_Y | HidNpadButton_Plus | HidNpadButton_ZR |
                    HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) {
        m_keys_by_touch = false;  // vuelve la cruceta: se ve otra vez su recuadro
    }
    if (keysDown == HidNpadButton_B && keysHeld == 0) {
        // Tesla también manda B al soltar un toque abajo a la izquierda: ahí
        // está el minirreproductor, que ya se maneja con el táctil.
        if (tsl::cfg::TouchEdgeCount > 0 && !tsl::cfg::TouchEdges[tsl::cfg::TouchEdgeCount - 1].down &&
            tsl::cfg::PassthroughTouch.count == 0) {
            return true;
        }
        return Back();
    }

    const bool search = Current() == Screen::Search;
    if (keysDown & HidNpadButton_A) Activate();
    if (keysDown & HidNpadButton_Y) {
        if (search) Backspace();
        else TogglePlay();
    }
    if (keysDown & HidNpadButton_X) {
        if (search) TypeKey(" ");
        else OpenSearch(false);
    }
    if ((keysDown & HidNpadButton_ZR) && !search) QueueFocused();  // añadir a la cola (o quitar)
    if (keysDown & HidNpadButton_Plus) {
        if (search) RunSearch(m_query);
        else tsl::changeTo<MiniGui>();
        return true;
    }
    // L / R saltan 10 s, pero al soltarlos y solo si se pulsaron solos: el
    // combo que cierra el overlay (L + abajo + palanca) no debe mover el vídeo.
    {
        const u64 shoulders = HidNpadButton_L | HidNpadButton_R;
        if (!search && (keysDown & shoulders) && (keysHeld & ~shoulders) == 0 &&
            (keysHeld & shoulders) != shoulders) {
            m_shoulder = keysDown & shoulders;
        }
        if (m_shoulder) {
            if (search || (keysHeld & ~m_shoulder) != 0) {
                m_shoulder = 0;  // otro botón a la vez: era un combo
            } else if ((keysHeld & m_shoulder) == 0) {
                Seek(m_shoulder == HidNpadButton_L ? -10 : 10);
                m_shoulder = 0;
            }
        }
    }

    // Cruceta (y palanca), con repetición al mantenerla.
    const u64 dirs = HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft |
                     HidNpadButton_AnyRight;
    const u64 held = keysHeld & dirs;
    const u64 pressed = keysDown & dirs;
    u64 dir = 0;
    if (pressed) {
        dir = pressed;
        m_held_dir = pressed;
        m_repeat_at = now + 350 * yt::kMs;
    } else if (held && (held & m_held_dir) && now >= m_repeat_at) {
        dir = held & m_held_dir;
        m_repeat_at = now + 75 * yt::kMs;
    } else if (!held) {
        m_held_dir = 0;
    }
    if (dir & HidNpadButton_AnyUp) Move(0, -1);
    else if (dir & HidNpadButton_AnyDown) Move(0, 1);
    else if (dir & HidNpadButton_AnyLeft) Move(-1, 0);
    else if (dir & HidNpadButton_AnyRight) Move(1, 0);
    return true;
}

bool YouTubeGui::Back() {
    if (Pop()) return true;
    // En el inicio: con la ventana flotante puesta, volver a ella; si no,
    // ocultar el overlay (lo que suene sigue sonando).
    if (g_pip_wanted && VideoActive()) {
        tsl::changeTo<PipGui>();
        return true;
    }
    return false;
}

void YouTubeGui::Move(int dx, int dy) {
    VideoList* list = ActiveList();
    const int count = list ? static_cast<int>(list->items.size()) : 0;
    const int cols = ListStyle() == Style::Grid ? yt::G.cols : 1;
    // Dentro de la lista: en la cuadrícula, izquierda/derecha y arriba/abajo
    // por filas. Devuelve false si se sale por arriba.
    const auto move_in_list = [&](int fallback_dx) -> bool {
        if (count == 0) return dy >= 0;
        if (cols > 1 && dx != 0) {
            list->focus = Clamp(list->focus + dx, 0, count - 1);
            return true;
        }
        if (dy < 0 && list->focus < cols) return false;
        if (dy != 0) list->focus = Clamp(list->focus + dy * cols, 0, count - 1);
        (void)fallback_dx;
        return true;
    };
    switch (Current()) {
    case Screen::Home:
    case Screen::Results:
        if (m_zone == Zone::Header) {
            if (dx != 0) m_header_item = Clamp(m_header_item + dx, 0, 2);
            if (dy > 0) m_zone = Current() == Screen::Home ? Zone::Chips : Zone::List;
        } else if (m_zone == Zone::Chips) {
            if (dx != 0) {
                m_chip = Clamp(m_chip + dx, 0, kChipCount - 1);
                SelectChip(m_chip);
            }
            if (dy < 0) m_zone = Zone::Header;
            if (dy > 0 && count > 0) m_zone = Zone::List;
        } else if (m_zone == Zone::List) {
            if (!move_in_list(dx)) {
                m_zone = Current() == Screen::Home ? Zone::Chips : Zone::Header;
                list->scroll = 0;
            }
        }
        break;
    case Screen::Search:
        if (m_zone == Zone::Suggestions) {
            if (dy < 0) m_suggestion = std::max(0, m_suggestion - 1);
            if (dy > 0) {
                if (m_suggestion + 1 < static_cast<int>(m_suggestions.size())) ++m_suggestion;
                else { m_zone = Zone::Keys; m_key_row = 0; }
            }
        } else {
            if (dy < 0) {
                if (m_key_row == 0) {
                    if (!m_suggestions.empty()) {
                        m_zone = Zone::Suggestions;
                        m_suggestion = static_cast<int>(m_suggestions.size()) - 1;
                    }
                } else {
                    --m_key_row;
                }
            }
            if (dy > 0 && m_key_row < 5) ++m_key_row;
            if (dx != 0) {
                if (m_key_row == 5) {
                    const int key = Clamp(yt::SpecialKey(m_key_col) + dx, 0, 2);
                    m_key_col = yt::SpecialFirst(key);
                } else {
                    m_key_col = (m_key_col + dx + 10) % 10;
                }
            }
        }
        break;
    case Screen::Watch:
        if (m_zone == Zone::Actions) {
            if (dx != 0) m_action = Clamp(m_action + dx, 0, kActionCount - 1);
            if (dy > 0 && count > 0) { m_zone = Zone::List; list->focus = 0; }
        } else if (m_zone == Zone::List) {
            if (yt::G.full && dx < 0) m_zone = Zone::Actions;
            else if (!move_in_list(0)) m_zone = Zone::Actions;
        }
        break;
    }
    KeepFocusVisible();
}

void YouTubeGui::Activate() {
    VideoList* list = ActiveList();
    switch (Current()) {
    case Screen::Home:
    case Screen::Results:
        if (m_zone == Zone::Header) {
            HeaderAction(m_header_item);
        } else if (m_zone == Zone::Chips) {
            Refresh();  // otra vez: recargar
        } else if (m_zone == Zone::List && list) {
            if (list->status == Status::Error) {
                list->Reset(list->kind, list->arg);
                Send(*list);
            } else if (list->focus < static_cast<int>(list->items.size())) {
                OpenWatch(list->items[list->focus]);
            }
        }
        break;
    case Screen::Search:
        if (m_zone == Zone::Suggestions) {
            if (m_suggestion < static_cast<int>(m_suggestions.size())) RunSearch(m_suggestions[m_suggestion]);
        } else {
            PressKey(m_key_row, m_key_col);
        }
        break;
    case Screen::Watch:
        if (m_zone == Zone::Actions) {
            RunAction(m_action);
        } else if (list && list->focus < static_cast<int>(list->items.size())) {
            OpenWatch(list->items[list->focus]);
        }
        break;
    }
}

void YouTubeGui::KeepFocusVisible() {
    VideoList* list = ActiveList();
    if (!list) return;
    int& scroll = Scroll();
    if (Current() == Screen::Watch && m_zone == Zone::Actions) {
        if (!yt::G.full) scroll = 0;
        return;
    }
    if (m_zone != Zone::List || list->items.empty()) return;
    const int view = ListBottom() - ListTop();
    const Rect rect = ItemRect(list->focus);
    const int top = ListBase() + rect.y;
    if (top < scroll) scroll = top;
    if (top + rect.h > scroll + view) scroll = top + rect.h - view;
    scroll = Clamp(scroll, 0, MaxScroll());
}

void YouTubeGui::HandleTouch(u64 now) {
    if (now - m_last_update > 250 * yt::kMs) {
        tsl::cfg::TouchEdgeCount = 0;  // toques de cuando no se veía esta pantalla
        m_touch_down = false;
        m_pull = 0;
        m_pull_armed = false;
    }
    for (std::size_t i = 0; i < tsl::cfg::TouchEdgeCount; ++i) {
        const tsl::cfg::TouchEdge& edge = tsl::cfg::TouchEdges[i];
        if (edge.down) {
            m_touch_down = true;
            m_touch_moved = false;
            m_touch_x = edge.x;
            m_touch_y = edge.y;
            m_touch_row = 0;
            for (const Rect& rect : m_chip_rects) {
                if (Current() == Screen::Home && edge.y >= rect.y && edge.y < rect.y + rect.h) m_touch_row = 1;
            }
            for (const Rect& rect : m_action_rects) {
                if (Current() == Screen::Watch && edge.y >= rect.y && edge.y < rect.y + rect.h &&
                    (!yt::G.full || edge.x < yt::G.side_x)) m_touch_row = 2;
            }
            m_touch_scroll = m_touch_row == 1 ? m_chip_scroll : m_touch_row == 2 ? m_action_scroll : Scroll();
            // Arriba del todo de una lista: deslizar hacia abajo la recarga.
            m_pull = 0;
            m_pull_armed = m_touch_row == 0 && m_touch_scroll == 0 && edge.y >= ListTop() &&
                           (Current() == Screen::Home || Current() == Screen::Results) &&
                           !(MiniBarVisible() && edge.y >= yt::G.H - yt::G.bar_h);
            m_touch_down_at = now;
            m_long_fired = false;
            m_erase_next = now + 450 * yt::kMs;
            m_erase_repeated = false;
            m_keys_by_touch = true;
        } else if (m_touch_down) {
            m_touch_down = false;
            const bool refresh = m_pull_armed && m_pull >= kPullToRefresh;
            m_pull = 0;
            m_pull_armed = false;
            if (refresh) {
                Refresh();
                continue;
            }
            if (Current() == Screen::Search && m_touch_y >= yt::G.key_y0) {
                // Teclado: cuenta la tecla donde se levanta el dedo, aunque se
                // haya movido (antes, al pasar de 12 píxeles se perdía la letra).
                // Si se sube por encima del teclado, se anula.
                int row = 0, col = 0;
                if (!m_erase_repeated && edge.y >= yt::G.key_y0 - 8 &&
                    KeyAt(edge.x, std::max(edge.y, yt::G.key_y0), row, col)) {
                    Tap(edge.x, std::max(edge.y, yt::G.key_y0));
                }
            } else if (!m_touch_moved && !m_long_fired) {
                Tap(m_touch_x, m_touch_y);
            }
        }
    }
    tsl::cfg::TouchEdgeCount = 0;

    const HidTouchScreenState& touch = tsl::cfg::PassthroughTouch;
    if (!m_touch_down || touch.count <= 0) return;
    if (Current() == Screen::Search) {
        // Borrar mantenido: borra una letra cada 70 ms tras medio segundo.
        int row = 0, col = 0;
        if (m_touch_y >= yt::G.key_y0 && now >= m_erase_next &&
            KeyAt(touch.touches[0].x, touch.touches[0].y, row, col) && row == 5 && yt::SpecialKey(col) == 1) {
            Backspace();
            m_erase_repeated = true;
            m_erase_next = now + 70 * yt::kMs;
        }
        return;
    }
    const int dx = static_cast<int>(touch.touches[0].x) - m_touch_x;
    const int dy = static_cast<int>(touch.touches[0].y) - m_touch_y;
    if (!m_touch_moved && (std::abs(dx) > yt::kSlop || std::abs(dy) > yt::kSlop)) {
        m_touch_moved = true;
    }
    // Mantener pulsado un vídeo: a la cola (en la pestaña Cola, quitarlo).
    if (!m_touch_moved && !m_long_fired && m_touch_row == 0 && now - m_touch_down_at > 600 * yt::kMs &&
        !(MiniBarVisible() && m_touch_y >= yt::G.H - yt::G.bar_h)) {
        VideoList* list = ActiveList();
        const int index = ItemAt(m_touch_x, m_touch_y);
        if (list && index >= 0) {
            m_long_fired = true;
            list->focus = index;
            ToggleQueue(*list, index);
        }
    }
    if (!m_touch_moved) return;
    if (m_touch_row == 1) {
        m_chip_scroll = std::max(0, m_touch_scroll - dx);
    } else if (m_touch_row == 2) {
        m_action_scroll = std::max(0, m_touch_scroll - dx);
    } else if (Current() != Screen::Search && m_touch_y >= ListTop() &&
               (Current() != Screen::Watch || !yt::G.full || m_touch_x >= yt::G.side_x)) {
        Scroll() = Clamp(m_touch_scroll - dy, 0, MaxScroll());
        m_pull = m_pull_armed && dy > 0 ? dy : 0;
    }
}

void YouTubeGui::Tap(int x, int y) {
    const yt::Geometry& g = yt::G;
    const u64 now = NowNs();
    // Minirreproductor.
    if (MiniBarVisible() && y >= g.H - g.bar_h) {
        if (x >= g.W - 52) {
            SendCommand("stop");
            m_state.state = "idle";
        } else if (x >= g.W - 100) {
            TogglePlay();
        } else {
            OpenCurrentVideo();
        }
        return;
    }
    switch (Current()) {
    case Screen::Home:
    case Screen::Results: {
        if (y < g.header_h) {
            if (Current() == Screen::Results && x < 52) {
                Back();
                return;
            }
            for (std::size_t i = 0; i < m_header_rects.size(); ++i) {
                if (m_header_rects[i].Contains(x, y)) {
                    m_zone = Zone::Header;
                    m_header_item = static_cast<int>(i);
                    HeaderAction(static_cast<int>(i));
                    return;
                }
            }
            return;
        }
        if (Current() == Screen::Home && y < g.header_h + g.chips_h) {
            for (std::size_t i = 0; i < m_chip_rects.size(); ++i) {
                if (m_chip_rects[i].Contains(x, y)) {
                    m_zone = Zone::Chips;
                    SelectChip(static_cast<int>(i));
                    return;
                }
            }
            return;
        }
        VideoList* list = ActiveList();
        if (list->status == Status::Error) {
            list->Reset(list->kind, list->arg);
            Send(*list);
            return;
        }
        const int index = ItemAt(x, y);
        if (index >= 0) {
            m_zone = Zone::List;
            list->focus = index;
            OpenWatch(list->items[index]);
        }
        return;
    }
    case Screen::Search: {
        if (y < 56) {
            const Rect box = SearchBox();
            if (x < 52) {
                Back();
            } else if (!m_query.empty() && x >= box.x + box.w - 48 && x < box.x + box.w + 8) {
                m_query.clear();  // la "x" de la caja
                LoadSuggestions();
            }
            return;
        }
        if (y >= g.key_y0) {
            int row = 0, col = 0;
            if (KeyAt(x, y, row, col)) {
                m_zone = Zone::Keys;
                m_key_row = row;
                m_key_col = row == 5 ? yt::SpecialFirst(yt::SpecialKey(col)) : col;
                PressKey(row, col);
            }
            return;
        }
        const int index = (y - 64) / 44;
        if (index >= 0 && index < static_cast<int>(m_suggestions.size())) {
            RunSearch(m_suggestions[index]);
        }
        return;
    }
    case Screen::Watch: {
        const Rect video{g.video_x, g.video_y, g.video_w, g.video_h};
        // La flecha de arriba a la izquierda: minimizar (el vídeo sigue en la
        // barra de abajo) y volver a la lista, como en la app de YouTube.
        if (MinimizeRect().Contains(x, y)) {
            Back();
            return;
        }
        if (video.Contains(x, y)) {
            // Toca el vídeo: controles encima (o pulsar uno si ya están).
            if (now < m_controls_until) {
                const int cx = video.x + video.w / 2;
                const int cy = video.y + video.h / 2;
                if (std::abs(x - cx) < 50 && std::abs(y - cy) < 50) TogglePlay();
                else if (x < video.x + video.w / 3) Seek(-10);
                else if (x > video.x + video.w * 2 / 3) Seek(10);
                else { m_controls_until = 0; return; }
            }
            m_controls_until = now + 3000 * yt::kMs;
            return;
        }
        for (std::size_t i = 0; i < m_action_rects.size(); ++i) {
            if (m_action_rects[i].Contains(x, y)) {
                m_zone = Zone::Actions;
                m_action = static_cast<int>(i);
                RunAction(static_cast<int>(i));
                return;
            }
        }
        const int index = ItemAt(x, y);
        if (index >= 0) {
            OpenWatch(m_related.items[index]);
        } else if (m_related.status == Status::Error && y >= ListTop()) {
            m_related.Reset(m_related.kind, m_related.arg);
            Send(m_related);
        }
        return;
    }
    }
}

// -------------------------------------------------------------------------
// Dibujo
// -------------------------------------------------------------------------

s32 YouTubeGui::DrawPill(tsl::gfx::Renderer* r, s32 x, s32 y, const std::string& text,
                         bool selected, bool focused) {
    const int size = yt::G.full ? 14 : 15;
    const s32 w = yt::TextWidth(r, text, size) + 28;
    if (focused) FillRoundRect(r, x - 3, y - 3, w + 6, 38, 11, r->a(yt::kText2));
    FillRoundRect(r, x, y, w, 32, 9, r->a(selected ? yt::kText : yt::kFocus));
    r->drawString(text.c_str(), false, x + 14, y + 22, size, r->a(selected ? yt::kBlack : yt::kText));
    return w;
}

void YouTubeGui::DrawPillRow(tsl::gfx::Renderer* r, s32 x0, s32 y, s32 right, int count,
                             int chosen, bool focused, int selected, int& scroll,
                             std::vector<Rect>& rects,
                             const std::function<std::string(int)>& name) {
    const int size = yt::G.full ? 14 : 15;
    std::vector<s32> widths(count);
    s32 total = 0;
    s32 chosen_left = 0;
    for (int i = 0; i < count; ++i) {
        widths[i] = yt::TextWidth(r, name(i), size) + 28;
        if (i == chosen) chosen_left = total;
        total += widths[i] + 8;
    }
    const s32 view = right - x0;
    if (focused) {
        if (chosen_left - scroll < 0) scroll = chosen_left;
        if (chosen_left + widths[chosen] - scroll > view) scroll = chosen_left + widths[chosen] - view;
    }
    scroll = Clamp(scroll, 0, std::max<s32>(0, total - 8 - view));
    rects.clear();
    // En pantalla completa la fila no puede pasar de su columna (la de la
    // página del vídeo tiene la lista al lado); en la franja la corta la capa.
    const bool clip = yt::G.full;
    if (clip) r->enableScissoringInside(x0 - 6, y - 8, view + 12, 52);
    s32 x = x0 - scroll;
    for (int i = 0; i < count; ++i) {
        DrawPill(r, x, y, name(i), i == selected, focused && i == chosen);
        const s32 w = clip ? std::max<s32>(0, std::min<s32>(widths[i], right - x)) : widths[i];
        rects.push_back({x, y - 4, w, 40});
        x += widths[i] + 8;
    }
    if (clip) r->disableScissoring();
}

void YouTubeGui::DrawItem(tsl::gfx::Renderer* r, ListVideo& item, const Rect& rect, bool focused) {
    const yt::Geometry& g = yt::G;
    const Style style = ListStyle();
    // Miniatura y textos según el estilo.
    s32 thumb_x, thumb_y, thumb_w, thumb_h, text_x, text_y, text_w;
    int title_size, meta_size, line_h;
    if (style == Style::Grid) {
        thumb_x = rect.x;
        thumb_y = rect.y;
        thumb_w = rect.w;
        thumb_h = g.card_thumb_h;
        text_x = rect.x + 4;
        text_y = thumb_y + thumb_h + 19;
        text_w = rect.w - 8;
        title_size = 14;
        meta_size = 12;
        line_h = 18;
        if (focused) FillRoundRect(r, rect.x - 5, rect.y - 5, rect.w + 10, rect.h + 2, 10, r->a(yt::kFocus));
    } else {
        thumb_w = style == Style::Side ? 120 : g.thumb_w;
        thumb_h = thumb_w * 9 / 16;
        thumb_x = rect.x + (style == Style::Side ? 0 : 12);
        thumb_y = rect.y + (rect.h - thumb_h) / 2;
        text_x = thumb_x + thumb_w + 12;
        text_y = rect.y + (style == Style::Side ? 19 : 24);
        text_w = rect.x + rect.w - text_x - 8;
        title_size = style == Style::Side ? 13 : 16;
        meta_size = style == Style::Side ? 11 : 13;
        line_h = style == Style::Side ? 16 : 20;
        if (focused) FillRoundRect(r, rect.x + 4 - (style == Style::Side ? 8 : 0), rect.y + 2,
                                   rect.w - 8 + (style == Style::Side ? 8 : 0), rect.h - 4, 10,
                                   r->a(yt::kFocus));
    }
    if (item.thumb.size() == g.ThumbPixels()) {
        // Agrandada (cuadrícula), con suavizado: repitiendo píxeles se veía pixelada.
        if (thumb_w == g.thumb_w && thumb_h == g.thumb_h) {
            BlitScaled(r, item.thumb.data(), g.thumb_w, g.thumb_h, thumb_x, thumb_y, thumb_w, thumb_h);
        } else {
            BlitSmooth(r, item.thumb.data(), g.thumb_w, g.thumb_h, thumb_x, thumb_y, thumb_w, thumb_h);
        }
        MaskCorners(r, thumb_x, thumb_y, thumb_w, thumb_h, style == Style::Grid ? 10 : 6,
                    focused && style != Style::Grid ? 0xF333 : focused ? 0xF333 : 0xF111);
    } else {
        FillRoundRect(r, thumb_x, thumb_y, thumb_w, thumb_h, 6, r->a(yt::kSurface));
    }
    // A medias: barra roja abajo, como en YouTube.
    const float watched = WatchedFraction(item.id);
    if (watched > 0.0f) {
        r->drawRect(thumb_x, thumb_y + thumb_h - 4, thumb_w, 4, r->a(tsl::Color(0x7, 0x7, 0x7, 0xD)));
        r->drawRect(thumb_x, thumb_y + thumb_h - 4, std::max<s32>(3, static_cast<s32>(thumb_w * watched)), 4,
                    r->a(yt::kRed));
    }
    if (!item.duration.empty()) {
        const bool live = item.duration == "EN DIRECTO" || item.duration == "LIVE";
        const std::string label = live ? "EN DIRECTO" : item.duration;
        const int size = style == Style::Grid ? 13 : 12;
        const s32 w = yt::TextWidth(r, label, size) + 8;
        const s32 bx = thumb_x + thumb_w - w - 5;
        const s32 by = thumb_y + thumb_h - (size + 9) - (watched > 0.0f ? 4 : 0);
        const bool red = live || item.duration == "Shorts";  // como en YouTube
        FillRoundRect(r, bx, by, w, size + 5, 4, r->a(red ? tsl::Color(0xC, 0x0, 0x0, 0xF) :
                                                       tsl::Color(0x0, 0x0, 0x0, 0xC)));
        r->drawString(label.c_str(), false, bx + 4, by + size, size, r->a(yt::kText));
    }
    if (item.lines.empty() || item.layout_w != text_w) {
        item.layout_w = text_w;
        item.lines = yt::Wrap(r, item.title, title_size, text_w, 2);
        item.channel_line = yt::Ellipsize(r, item.channel, meta_size, text_w);
        item.info_line = yt::Ellipsize(r, item.info, meta_size, text_w);
        if (item.lines.empty()) item.lines.push_back("");
    }
    s32 y = text_y;
    for (const std::string& line : item.lines) {
        r->drawString(line.c_str(), false, text_x, y, title_size, r->a(yt::kText));
        y += line_h;
    }
    r->drawString(item.channel_line.c_str(), false, text_x, y + 2, meta_size, r->a(yt::kText2));
    if (!item.info_line.empty()) {
        r->drawString(item.info_line.c_str(), false, text_x, y + meta_size + 6, meta_size,
                      r->a(yt::kText2));
    }
}

void YouTubeGui::DrawListStatus(tsl::gfx::Renderer* r, VideoList& list, s32 x, s32 y) {
    if (list.status == Status::Loading && list.items.empty()) {
        DrawSpinner(r, x + 160, y + 60, 18);
    } else if (list.status == Status::Error) {
        r->drawString(yt::Ellipsize(r, list.error, 16, yt::G.W - x - 40).c_str(), false, x + 20, y + 50, 16,
                      r->a(yt::kText));
        r->drawString("Pulsa A (o toca aquí) para reintentar", false, x + 20, y + 76, 14,
                      r->a(yt::kText2));
    } else if (list.status == Status::Ok && list.items.empty()) {
        if (list.kind == "cola") {
            r->drawString("La cola está vacía.", false, x + 20, y + 50, 16, r->a(yt::kText2));
            r->drawString("Mantén pulsado un vídeo (o ZR) para añadirlo.", false, x + 20, y + 76, 14,
                          r->a(yt::kText2));
            return;
        }
        r->drawString(list.kind == "history" ? "Aún no has visto ningún vídeo." : "No hay resultados.",
                      false, x + 20, y + 50, 16, r->a(yt::kText2));
    }
}

void YouTubeGui::DrawList(tsl::gfx::Renderer* r, VideoList& list) {
    const bool list_focus = m_zone == Zone::List;
    const int top = ListTop();
    const int bottom = ListBottom();
    const int origin = top + ListBase() - Scroll();
    for (std::size_t i = 0; i < list.items.size(); ++i) {
        Rect rect = ItemRect(static_cast<int>(i));
        rect.y += origin;
        if (rect.y + rect.h < top || rect.y > bottom) continue;
        DrawItem(r, list.items[i], rect, list_focus && static_cast<int>(i) == list.focus);
    }
    const int status_x = ListStyle() == Style::Side ? yt::G.side_x : (yt::G.full ? yt::G.W / 2 - 180 : 0);
    DrawListStatus(r, list, status_x, origin);
    const int center_x = ListStyle() == Style::Side ? yt::G.side_x + yt::G.side_w / 2 : yt::G.W / 2;
    // Al final: el circulito mientras llegan más vídeos.
    if (FooterHeight(list) > 0 && (MoreLoading(list) || list.more == "1")) {
        const int y = origin + ContentHeight(static_cast<int>(list.items.size())) + 26;
        if (y > top + 16 && y < bottom - 16) DrawSpinner(r, center_x, y, 14);
    }
    // Deslizando hacia abajo arriba del todo: el circulito baja con el dedo y,
    // pasado el punto, al soltar se recarga la lista.
    if (m_pull > 0 && &list == ActiveList()) {
        const int pull = std::min(m_pull, 110);
        const int y = top + 8 + pull / 2;
        const bool ready = m_pull >= kPullToRefresh;
        FillCircle(r, center_x, y, 22, r->a(ready ? tsl::Color(0x5, 0x5, 0x5, 0xF) : yt::kFocus));
        if (ready) {
            DrawSpinner(r, center_x, y, 12);
        } else {
            // Aún no: un arco de puntos que se va completando.
            const int dots = std::max(1, std::min(8, m_pull * 8 / kPullToRefresh));
            for (int i = 0; i < dots; ++i) {
                const float angle = -1.5708f + i * 0.785398f;
                FillCircle(r, center_x + static_cast<s32>(std::cos(angle) * 12),
                           y + static_cast<s32>(std::sin(angle) * 12), 3, r->a(yt::kText));
            }
        }
    }
}

void YouTubeGui::DrawHeader(tsl::gfx::Renderer* r, bool results) {
    const yt::Geometry& g = yt::G;
    yt::FillBg(r, 0, 0, g.W, g.header_h);
    const bool header = m_zone == Zone::Header;
    const s32 cy = g.header_h / 2;
    m_header_rects.assign(3, Rect{0, 0, 0, 0});
    // Buscar: en pantalla completa, una caja en el centro; en la franja, un icono
    // (en resultados, la caja con lo buscado).
    if (results || g.full) {
        const s32 box_x = g.full ? g.W / 2 - 230 : 48;
        const s32 box_w = g.full ? 460 : g.W - 48 - 108;
        FillRoundRect(r, box_x, cy - 20, box_w, 40, 20,
                      r->a(header && m_header_item == 0 ? yt::kFocus : yt::kSurface));
        yt::DrawSearchIcon(r, box_x + 22, cy, r->a(yt::kText2));
        const std::string text = results ? m_search.arg : "Buscar";
        r->drawString(yt::Ellipsize(r, text, 17, box_w - 60).c_str(), false, box_x + 44, cy + 6, 17,
                      r->a(results ? yt::kText : yt::kText2));
        m_header_rects[0] = {box_x, 0, box_w, g.header_h};
    } else {
        const s32 sx = g.W - 120;
        if (header && m_header_item == 0) FillCircle(r, sx, cy, 20, r->a(yt::kFocus));
        yt::DrawSearchIcon(r, sx, cy, r->a(yt::kText));
        m_header_rects[0] = {sx - 24, 0, 48, g.header_h};
    }
    if (results) {
        yt::DrawBackIcon(r, 24, cy, r->a(yt::kText));
    } else {
        yt::DrawLogo(r, g.full ? 18 : 14, cy - 11);
    }
    // Tamaño de la pantalla y ajustes.
    const s32 size_x = g.W - 72;
    const s32 gear_x = g.W - 26;
    if (header && m_header_item == 1) FillCircle(r, size_x, cy, 20, r->a(yt::kFocus));
    if (g.full) yt::DrawStripIcon(r, size_x, cy, r->a(yt::kText));
    else DrawExpandIcon(r, size_x, cy, 18, r->a(yt::kText));
    if (header && m_header_item == 2) FillCircle(r, gear_x, cy, 20, r->a(yt::kFocus));
    yt::DrawGearIcon(r, gear_x, cy, r->a(yt::kText),
                     r->a(header && m_header_item == 2 ? yt::kFocus : yt::kBgSolid));
    m_header_rects[1] = {size_x - 24, 0, 48, g.header_h};
    m_header_rects[2] = {gear_x - 22, 0, 48, g.header_h};
}

void YouTubeGui::DrawChips(tsl::gfx::Renderer* r, s32 y) {
    const yt::Geometry& g = yt::G;
    yt::FillBg(r, 0, y, g.W, g.chips_h);
    const s32 x0 = g.full ? g.margin : 12;
    DrawPillRow(r, x0, y + 8, g.W - x0, kChipCount, m_chip, m_zone == Zone::Chips && !m_keys_by_touch, m_chip,
                m_chip_scroll, m_chip_rects, [this](int i) { return ChipName(i); });
}

void YouTubeGui::DrawMiniBar(tsl::gfx::Renderer* r) {
    const yt::Geometry& g = yt::G;
    const s32 y = g.H - g.bar_h;
    const s32 frame_h = g.bar_h - 1;
    const s32 frame_w = frame_h * 16 / 9;
    r->drawRect(0, y, g.W, g.bar_h, r->a(yt::kSurface));
    const WyldTubeFrameInfo& info = m_frames.Info();
    if (info.flags & WYLDTUBE_FRAME_FLAG_LIVE) {
        r->drawRect(0, y, g.W, 2, r->a(yt::kRed));
    } else if (info.duration_ms > 0) {
        long long filled = static_cast<long long>(g.W) * info.position_ms / info.duration_ms;
        filled = Clamp(static_cast<int>(filled), 0, g.W);
        r->drawRect(0, y, static_cast<s32>(filled), 2, r->a(yt::kRed));
    }
    if (m_frames.HasFrame()) {
        BlitSmooth(r, m_frames.Pixels(), m_frames.Width(), m_frames.Height(), 0, y + 1, frame_w, frame_h);
    } else if (static_cast<s32>(m_bar_thumb.size()) == frame_w * frame_h) {
        BlitScaled(r, m_bar_thumb.data(), frame_w, frame_h, 0, y + 1, frame_w, frame_h);
    }
    const s32 text_x = frame_w + 10;
    const s32 text_w = g.W - 100 - text_x;
    r->drawString(yt::Ellipsize(r, m_state.title.empty() ? "Cargando..." : m_state.title, 15, text_w).c_str(),
                  false, text_x, y + g.bar_h / 2 - 5, 15, r->a(yt::kText));
    r->drawString(yt::Ellipsize(r, m_state.author, 13, text_w).c_str(), false, text_x,
                  y + g.bar_h / 2 + 15, 13, r->a(yt::kText2));
    const s32 cy = y + g.bar_h / 2;
    if (m_state.state == "loading") {
        DrawSpinner(r, g.W - 74, cy, 10);
    } else if (m_state.state == "playing") {
        DrawPauseIcon(r, g.W - 74, cy, 20, r->a(yt::kText));
    } else {
        DrawPlayIcon(r, g.W - 74, cy, 20, r->a(yt::kText));
    }
    DrawCloseIcon(r, g.W - 26, cy, 14, r->a(yt::kText));
}

void YouTubeGui::DrawSearch(tsl::gfx::Renderer* r) {
    const yt::Geometry& g = yt::G;
    // Caja de búsqueda.
    yt::DrawBackIcon(r, 24, 28, r->a(yt::kText));
    const Rect box = SearchBox();
    const s32 box_x = box.x;
    const s32 box_w = box.w;
    FillRoundRect(r, box_x, box.y, box_w, box.h, 20, r->a(yt::kSurface));
    const s32 text_x = box_x + 18;
    const s32 text_w = box_w - 36 - (m_query.empty() ? 0 : 30);
    if (!m_query.empty()) DrawCloseIcon(r, box_x + box_w - 24, box.y + box.h / 2, 12, r->a(yt::kText2));
    if (m_query.empty()) {
        r->drawString("Buscar en YouTube", false, text_x, 34, 17, r->a(yt::kText2));
    } else {
        // Si no cabe, se ve el final (lo último que se escribió).
        const std::vector<std::size_t> starts = yt::CharStarts(m_query);
        std::size_t first = 0;
        while (first + 1 < starts.size() && yt::TextWidth(r, m_query.substr(starts[first]), 17) > text_w) ++first;
        r->drawString(m_query.substr(starts[first]).c_str(), false, text_x, 34, 17, r->a(yt::kText));
    }
    if ((NowNs() / (500 * yt::kMs)) % 2 == 0) {
        const s32 cursor_x = text_x + std::min<s32>(text_w, yt::TextWidth(r, m_query, 17)) + 1;
        r->drawRect(cursor_x, 16, 2, 24, r->a(yt::kRed));
    }

    // Búsquedas recientes (las que coinciden con lo escrito).
    s32 y = 64;
    const s32 list_x = g.full ? box_x : 4;
    const s32 list_w = g.full ? box_w : g.W - 8;
    for (std::size_t i = 0; i < m_suggestions.size(); ++i) {
        const bool focused = m_zone == Zone::Suggestions && static_cast<int>(i) == m_suggestion;
        if (focused) FillRoundRect(r, list_x, y, list_w, 42, 10, r->a(yt::kFocus));
        yt::DrawClockIcon(r, list_x + 22, y + 21, r->a(yt::kText2));
        r->drawString(yt::Ellipsize(r, m_suggestions[i], 16, list_w - 70).c_str(), false, list_x + 48,
                      y + 27, 16, r->a(yt::kText));
        y += 44;
    }
    if (m_suggestions.empty()) {
        r->drawString(m_query.empty() ? "Escribe con el teclado o con el táctil." : "Pulsa Buscar (o +).",
                      false, list_x + 16, 100, 15, r->a(yt::kText2));
    }

    // Teclado. La tecla bajo el dedo se ve pulsada y, si es una letra, encima
    // sale en grande, como en los teclados de los móviles.
    const int font = g.full ? 20 : 18;
    int press_row = -1, press_col = -1;
    {
        const HidTouchScreenState& touch = tsl::cfg::PassthroughTouch;
        int row = 0, col = 0;
        if (m_touch_down && touch.count > 0 && m_touch_y >= g.key_y0 &&
            KeyAt(touch.touches[0].x, touch.touches[0].y, row, col)) {
            press_row = row;
            press_col = col;
        }
    }
    yt::FillBg(r, 0, g.key_y0 - 6, g.W, g.H - g.key_y0 + 6);
    for (int row = 0; row < 6; ++row) {
        const s32 key_y = g.key_y0 + row * g.key_pitch;
        const int keys = row < 5 ? 10 : 3;
        for (int key = 0; key < keys; ++key) {
            const int col = row < 5 ? key : yt::SpecialFirst(key);
            const int span = row < 5 ? 1 : yt::SpecialSpan(key);
            const s32 key_x = g.key_x0 + col * g.key_w;
            const s32 key_w = span * g.key_w - 4;
            const bool pressed = press_row == row &&
                                 (row < 5 ? press_col == col : yt::SpecialKey(press_col) == key);
            // Con el dedo puesto manda el dedo; si no, el foco de la cruceta.
            const bool focused = press_row >= 0 ? pressed :
                                 !m_keys_by_touch && m_zone == Zone::Keys && m_key_row == row &&
                                 (row < 5 ? m_key_col == col : yt::SpecialKey(m_key_col) == key);
            const tsl::Color background = focused ? yt::kText : row == 5 && key == 2 ? yt::kRed : yt::kSurface;
            FillRoundRect(r, key_x, key_y, key_w, g.key_pitch - 4, 8, r->a(background));
            const char* label = row < 5 ? yt::kKeyRows[row][col] : key == 0 ? "Espacio" : key == 1 ? "Borrar" : "Buscar";
            const s32 label_w = yt::TextWidth(r, label, font);
            r->drawString(label, false, key_x + (key_w - label_w) / 2, key_y + (g.key_pitch - 4) / 2 + font / 2 - 1,
                          font, r->a(focused ? yt::kBlack : yt::kText));
        }
    }
    // Burbuja con la letra pulsada, encima de la tecla.
    if (press_row >= 0 && press_row < 5) {
        const char* label = yt::kKeyRows[press_row][press_col];
        const int big = g.full ? 34 : 30;
        const s32 bw = std::max(g.key_w + 12, 56);
        const s32 bh = big + 22;
        const s32 bx = Clamp(g.key_x0 + press_col * g.key_w + (g.key_w - 4) / 2 - bw / 2, 2, g.W - bw - 2);
        const s32 by = g.key_y0 + press_row * g.key_pitch - bh - 4;
        FillRoundRect(r, bx, by, bw, bh, 10, r->a(yt::kText));
        const s32 label_w = yt::TextWidth(r, label, big);
        r->drawString(label, false, bx + (bw - label_w) / 2, by + bh / 2 + big / 2 - 3, big, r->a(yt::kBlack));
    }
}

void YouTubeGui::DrawVideo(tsl::gfx::Renderer* r, s32 x, s32 y, s32 w, s32 h) {
    r->drawRect(x, y, w, h, r->a(yt::kBlack));
    const WyldTubeFrameInfo& info = m_frames.Info();
    const bool mine = m_state.video_id == m_watch.id;
    const bool active = mine && (info.flags & WYLDTUBE_FRAME_FLAG_ACTIVE);
    const bool loading = !mine || m_state.state == "loading" || (info.flags & WYLDTUBE_FRAME_FLAG_LOADING);
    if (active && m_frames.HasFrame()) {
        int vw = w;
        int vh = m_frames.Height() * w / m_frames.Width();
        if (vh > h) {
            vh = h;
            vw = m_frames.Width() * h / m_frames.Height();
        }
        BlitSmooth(r, m_frames.Pixels(), m_frames.Width(), m_frames.Height(), x + (w - vw) / 2,
                   y + (h - vh) / 2, vw, vh);
    } else {
        if (m_watch.thumb.size() == yt::G.ThumbPixels()) {
            BlitSmooth(r, m_watch.thumb.data(), yt::G.thumb_w, yt::G.thumb_h, x, y, w, h);
        }
        if (mine && m_state.state == "error") {
            r->drawRect(x, y, w, h, r->a(tsl::Color(0, 0, 0, 0xB)));
            r->drawString(yt::Ellipsize(r, m_state.error.empty() ? "No se pudo reproducir" : m_state.error, 15, w - 30).c_str(),
                          false, x + 15, y + h / 2, 15, r->a(yt::kText));
        } else if (loading || (info.flags & WYLDTUBE_FRAME_FLAG_HAS_VIDEO)) {
            FillCircle(r, x + w / 2, y + h / 2, 34, r->a(tsl::Color(0, 0, 0, 0x8)));
            DrawSpinner(r, x + w / 2, y + h / 2, 24);
        } else if (active) {
            FillRoundRect(r, x + 10, y + h - 34, 96, 24, 8, r->a(tsl::Color(0, 0, 0, 0xB)));
            r->drawString("Solo audio", false, x + 20, y + h - 17, 14, r->a(yt::kText));
        }
    }
    // Controles encima del vídeo.
    const bool controls = NowNs() < m_controls_until;
    // Minimizar (siempre a la vista, más clara con los controles).
    {
        const s32 mx = x + 24;
        const s32 my = y + 22;
        FillCircle(r, mx, my, 17, r->a(tsl::Color(0, 0, 0, controls ? 0xA : 0x7)));
        DrawThickLine(r, mx - 8, my - 4, mx, my + 4, 3, r->a(yt::kText));
        DrawThickLine(r, mx, my + 4, mx + 8, my - 4, 3, r->a(yt::kText));
    }
    const bool paused = mine && m_state.state == "paused";
    const s32 icon = yt::G.full ? 40 : 34;
    if (controls && mine) {
        r->drawRect(x, y, w, h, r->a(tsl::Color(0, 0, 0, 0x7)));
        if (m_state.state == "playing") DrawPauseIcon(r, x + w / 2, y + h / 2, icon, r->a(yt::kText));
        else DrawPlayIcon(r, x + w / 2, y + h / 2, icon, r->a(yt::kText));
        DrawSkipIcon(r, x + w / 6, y + h / 2, icon - 4, -1, r->a(yt::kText));
        DrawSkipIcon(r, x + w * 5 / 6, y + h / 2, icon - 4, 1, r->a(yt::kText));
        if (info.flags & WYLDTUBE_FRAME_FLAG_LIVE) {
            FillCircle(r, x + 17, y + h - 19, 4, r->a(yt::kRed));
            r->drawString("EN DIRECTO", false, x + 26, y + h - 14, 14, r->a(yt::kText));
        } else if (info.duration_ms > 0) {
            const std::string times = FormatTime(info.position_ms / 1000) + " / " +
                                      FormatTime(info.duration_ms / 1000);
            r->drawString(times.c_str(), false, x + 12, y + h - 14, 14, r->a(yt::kText));
        }
    } else if (paused && active) {
        FillCircle(r, x + w / 2, y + h / 2, icon - 4, r->a(tsl::Color(0, 0, 0, 0x9)));
        DrawPlayIcon(r, x + w / 2, y + h / 2, icon * 2 / 3, r->a(yt::kText));
    }
    // Progreso (en directo, la barra entera).
    if (active && (info.flags & WYLDTUBE_FRAME_FLAG_LIVE)) {
        r->drawRect(x, y + h - 3, w, 3, r->a(yt::kRed));
    } else if (active && info.duration_ms > 0) {
        long long filled = static_cast<long long>(w) * info.position_ms / info.duration_ms;
        filled = Clamp(static_cast<int>(filled), 0, w);
        r->drawRect(x, y + h - 3, w, 3, r->a(tsl::Color(0xF, 0xF, 0xF, 0x5)));
        r->drawRect(x, y + h - 3, static_cast<s32>(filled), 3, r->a(yt::kRed));
        if (controls) FillCircle(r, x + static_cast<s32>(filled), y + h - 2, 6, r->a(yt::kRed));
    }
}

// Título, canal y acciones del vídeo. Devuelve la altura usada en m_watch_info_h.
void YouTubeGui::DrawWatchInfo(tsl::gfx::Renderer* r, s32 x, s32 y0, s32 w) {
    const bool full = yt::G.full;
    const int title_size = full ? 17 : 18;
    const int line_h = full ? 21 : 23;
    // Sin datos de una lista (p. ej. tras la reproducción automática) se usan
    // los del Mini, que llegan un poco después: se recolocan cuando cambian.
    const std::string& title = m_watch.title.empty() ? m_state.title : m_watch.title;
    const std::string& meta = m_watch.channel.empty() ? m_state.author : m_watch.channel;
    if (m_watch.lines.empty() || m_watch.layout_w != w || m_watch_src_title != title ||
        m_watch_src_meta != meta) {
        m_watch.layout_w = w;
        m_watch_src_title = title;
        m_watch_src_meta = meta;
        m_watch.lines = yt::Wrap(r, title, title_size, w, full ? 2 : 3);
        m_watch.channel_line = yt::Ellipsize(r, meta, 15, w - 40);
        m_watch.info_line = yt::Ellipsize(r, m_watch.info, 13, w - 40);
        if (m_watch.lines.empty()) m_watch.lines.push_back("");
    }
    s32 y = y0 + (full ? 26 : 30);
    for (const std::string& line : m_watch.lines) {
        r->drawString(line.c_str(), false, x, y, title_size, r->a(yt::kText));
        y += line_h;
    }
    // Canal con su "avatar" (la inicial en un círculo, como en YouTube).
    FillCircle(r, x + 14, y + 8, 14, r->a(yt::kFocus));
    if (!m_watch.channel_line.empty()) {
        const std::string initial = m_watch.channel_line.substr(0, yt::CharStarts(m_watch.channel_line)[1]);
        const s32 iw = yt::TextWidth(r, initial, 15);
        r->drawString(initial.c_str(), false, x + 14 - iw / 2, y + 14, 15, r->a(yt::kText));
    }
    r->drawString(m_watch.channel_line.c_str(), false, x + 36, y + 8, 15, r->a(yt::kText));
    if (!m_watch.info_line.empty()) {
        r->drawString(m_watch.info_line.c_str(), false, x + 36, y + 26, 13, r->a(yt::kText2));
    }
    y += 42;
    DrawPillRow(r, x - 2, y, x + w, kActionCount, m_action, m_zone == Zone::Actions && !m_keys_by_touch, 4, m_action_scroll,
                m_action_rects, [this](int i) { return ActionName(i); });
    y += 48;
    if (!full) {
        r->drawString("A continuación", false, x, y + 20, 17, r->a(yt::kText));
        y += 32;
    }
    m_watch_info_h = y - y0;
}

void YouTubeGui::DrawWatch(tsl::gfx::Renderer* r) {
    const yt::Geometry& g = yt::G;
    if (g.full) {
        // Como YouTube en el ordenador: el vídeo grande a la izquierda y
        // "A continuación" en una columna a la derecha.
        DrawList(r, m_related);
        yt::FillBg(r, g.side_x - 8, 0, g.W - g.side_x + 8, g.side_top);
        r->drawString("A continuación", false, g.side_x, 30, 15, r->a(yt::kText));
        yt::FillBg(r, 0, 0, g.side_x - 8, g.H);
        DrawVideo(r, g.video_x, g.video_y, g.video_w, g.video_h);
        DrawWatchInfo(r, g.video_x + 2, g.video_y + g.video_h, g.video_w - 4);
        return;
    }
    // En la franja, todo lo de debajo del vídeo se desplaza.
    DrawWatchInfo(r, 14, g.video_h - m_watch_scroll, g.W - 28);
    DrawList(r, m_related);
    // El vídeo, fijo arriba (tapa lo que se desplaza por debajo).
    DrawVideo(r, 0, 0, g.W, g.video_h);
}

void YouTubeGui::Draw(tsl::gfx::Renderer* r) {
    const yt::Geometry& g = yt::G;
    r->fillScreen(r->a(yt::kBg));
    switch (Current()) {
    case Screen::Home:
        DrawList(r, m_home);
        DrawHeader(r, false);
        DrawChips(r, g.header_h);
        break;
    case Screen::Results:
        DrawList(r, m_search);
        DrawHeader(r, true);
        break;
    case Screen::Search:
        DrawSearch(r);
        break;
    case Screen::Watch:
        DrawWatch(r);
        break;
    }
    if (MiniBarVisible()) DrawMiniBar(r);
    if (!m_mini_running) {
        const s32 w = std::min(g.W - 24, 520);
        const s32 x = (g.W - w) / 2;
        FillRoundRect(r, x, g.H - 120, w, 44, 10, r->a(tsl::Color(0x8, 0x1, 0x1, 0xF)));
        r->drawString("OverTube Mini está parado: actívalo en ajustes (+).", false, x + 12, g.H - 92, 14,
                      r->a(yt::kText));
    }
    DrawToast(r);
}

void YouTubeGui::DrawToast(tsl::gfx::Renderer* r) {
    if (m_toast.empty() || NowNs() >= m_toast_until) return;
    const yt::Geometry& g = yt::G;
    const s32 w = std::min<s32>(g.W - 24, yt::TextWidth(r, m_toast, 15) + 36);
    const s32 x = (g.W - w) / 2;
    const s32 y = g.H - (MiniBarVisible() ? g.bar_h : 0) - 58;
    FillRoundRect(r, x, y, w, 38, 12, r->a(tsl::Color(0x3, 0x3, 0x3, 0xF)));
    r->drawString(yt::Ellipsize(r, m_toast, 15, w - 24).c_str(), false, x + 18, y + 25, 15, r->a(yt::kText));
}

void YouTubeElement::draw(tsl::gfx::Renderer* renderer) {
    m_gui->Draw(renderer);
}
