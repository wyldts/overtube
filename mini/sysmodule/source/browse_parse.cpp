#include "browse_parse.hpp"

#include "cJSON.h"

#include <cstdlib>
#include <cstring>

namespace {
    const cJSON* Child(const cJSON* object, const char* key) {
        return object ? cJSON_GetObjectItemCaseSensitive(object, key) : nullptr;
    }

    // Camino de claves separado por puntos ("a.b.c"); los números son índices.
    const cJSON* Path(const cJSON* object, const char* path) {
        char key[64];
        const char* p = path;
        while (object && *p) {
            const char* dot = std::strchr(p, '.');
            const std::size_t length = dot ? static_cast<std::size_t>(dot - p) : std::strlen(p);
            if (length >= sizeof(key)) return nullptr;
            std::memcpy(key, p, length);
            key[length] = '\0';
            if (key[0] >= '0' && key[0] <= '9') {
                object = cJSON_GetArrayItem(object, std::atoi(key));
            } else {
                object = Child(object, key);
            }
            p = dot ? dot + 1 : p + length;
        }
        return object;
    }

    std::string Text(const cJSON* object, const char* path) {
        const cJSON* item = Path(object, path);
        return cJSON_IsString(item) ? item->valuestring : "";
    }

    // Texto de "runs" (o simpleText) de un objeto de texto de YouTube.
    std::string RunsText(const cJSON* text) {
        if (!text) return "";
        const cJSON* simple = Child(text, "simpleText");
        if (cJSON_IsString(simple)) return simple->valuestring;
        std::string out;
        const cJSON* run = nullptr;
        cJSON_ArrayForEach(run, Child(text, "runs")) {
            const cJSON* piece = Child(run, "text");
            if (cJSON_IsString(piece)) out += piece->valuestring;
        }
        return out;
    }

    // Quita tabuladores y saltos de línea (el formato de results.txt los usa).
    std::string Clean(std::string text) {
        // Espacios duros (U+00A0) como espacios normales.
        for (std::size_t at = text.find("\xC2\xA0"); at != std::string::npos;
             at = text.find("\xC2\xA0", at)) {
            text.replace(at, 2, " ");
        }
        for (char& c : text) {
            if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        }
        const std::size_t start = text.find_first_not_of(' ');
        if (start == std::string::npos) return "";
        const std::size_t end = text.find_last_not_of(' ');
        return text.substr(start, end - start + 1);
    }

    void AddPart(std::string& info, const std::string& part) {
        const std::string clean = Clean(part);
        if (clean.empty()) return;
        if (!info.empty()) info += " \xE2\x80\xA2 ";  // " • "
        info += clean;
    }

    // Primer texto de insignia de duración de la miniatura (lockupViewModel).
    std::string FindBadge(const cJSON* node) {
        if (!node) return "";
        if (cJSON_IsObject(node)) {
            const cJSON* badge = Child(node, "thumbnailBadgeViewModel");
            if (badge) {
                const std::string text = Text(badge, "text");
                if (!text.empty()) return text;
            }
        }
        const cJSON* child = nullptr;
        cJSON_ArrayForEach(child, node) {
            if (cJSON_IsObject(child) || cJSON_IsArray(child)) {
                const std::string found = FindBadge(child);
                if (!found.empty()) return found;
            }
        }
        return "";
    }

    bool FromLockup(const cJSON* lockup, VideoItem& item, bool shorts) {
        // Los vídeos musicales llegan como MUSIC y los Shorts como SHORT (solo
        // se quieren en la lista de Shorts); las listas y los canales no.
        const std::string type = Text(lockup, "contentType");
        const bool is_short = type == "LOCKUP_CONTENT_TYPE_SHORT";
        if (type != "LOCKUP_CONTENT_TYPE_VIDEO" && type != "LOCKUP_CONTENT_TYPE_MUSIC" &&
            !(shorts && is_short)) {
            return false;
        }
        item.id = Text(lockup, "contentId");
        const cJSON* meta = Path(lockup, "metadata.lockupMetadataViewModel");
        item.title = Clean(Text(meta, "title.content"));
        const cJSON* rows = Path(meta, "metadata.contentMetadataViewModel.metadataRows");
        int row_index = 0;
        const cJSON* row = nullptr;
        cJSON_ArrayForEach(row, rows) {
            const cJSON* part = nullptr;
            int part_index = 0;
            cJSON_ArrayForEach(part, Child(row, "metadataParts")) {
                const std::string text = Text(part, "text.content");
                if (row_index == 0 && part_index == 0) {
                    item.channel = Clean(text);
                } else {
                    AddPart(item.info, text);
                }
                ++part_index;
            }
            ++row_index;
        }
        item.duration = Clean(FindBadge(Child(lockup, "contentImage")));
        if (is_short) item.duration = "Shorts";  // su insignia es solo un icono
        return item.id.size() == 11 && !item.title.empty();
    }

    bool FromTile(const cJSON* tile, VideoItem& item) {
        if (Text(tile, "contentType") != "TILE_CONTENT_TYPE_VIDEO") return false;
        item.id = Text(tile, "contentId");
        const cJSON* meta = Path(tile, "metadata.tileMetadataRenderer");
        item.title = Clean(RunsText(Child(meta, "title")));
        const cJSON* line = nullptr;
        int line_index = 0;
        cJSON_ArrayForEach(line, Child(meta, "lines")) {
            const cJSON* entry = nullptr;
            int entry_index = 0;
            cJSON_ArrayForEach(entry, Path(line, "lineRenderer.items")) {
                const cJSON* text_node = Path(entry, "lineItemRenderer.text");
                const std::string text = RunsText(text_node);
                if (line_index == 0 && entry_index == 0) {
                    item.channel = Clean(text);
                } else if (line_index == 0) {
                    // "211 K" lleva al lado un icono; la etiqueta de
                    // accesibilidad lo dice entero: "211 mil visualizaciones".
                    const std::string label =
                        Text(text_node, "accessibility.accessibilityData.label");
                    AddPart(item.info, Clean(text).empty() ? text : label.empty() ? text : label);
                }
                ++entry_index;
            }
            ++line_index;
        }
        const cJSON* overlay = nullptr;
        cJSON_ArrayForEach(overlay, Path(tile, "header.tileHeaderRenderer.thumbnailOverlays")) {
            const std::string text =
                RunsText(Path(overlay, "thumbnailOverlayTimeStatusRenderer.text"));
            if (!text.empty()) {
                item.duration = Clean(text);
                break;
            }
        }
        return item.id.size() == 11 && !item.title.empty();
    }

    // Final (posición tras la llave de cierre) del objeto JSON que empieza en
    // start (que es '{'); npos si está cortado.
    std::size_t ObjectEnd(const std::string& json, std::size_t start) {
        int depth = 0;
        bool in_string = false;
        for (std::size_t i = start; i < json.size(); ++i) {
            const char c = json[i];
            if (in_string) {
                if (c == '\\') {
                    ++i;  // lo escapado no cuenta
                } else if (c == '"') {
                    in_string = false;
                }
            } else if (c == '"') {
                in_string = true;
            } else if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                if (--depth == 0) return i + 1;
            }
        }
        return std::string::npos;
    }

    // Siguiente "lockupViewModel": o "tileRenderer": a partir de pos.
    std::size_t NextVideoKey(const std::string& json, std::size_t pos, bool& is_lockup) {
        static const char kLockup[] = "\"lockupViewModel\":";
        static const char kTile[] = "\"tileRenderer\":";
        const std::size_t lockup = json.find(kLockup, pos);
        const std::size_t tile = json.find(kTile, pos);
        is_lockup = lockup < tile;
        if (is_lockup) return lockup + sizeof(kLockup) - 1;
        return tile == std::string::npos ? tile : tile + sizeof(kTile) - 1;
    }
}

std::size_t (*g_parse_probe)() = nullptr;
std::size_t g_parse_peak = 0;

std::size_t ParseVideoList(const std::string& json, std::size_t max_items,
                           std::vector<VideoItem>& items, bool shorts) {
    items.clear();
    // Sin el árbol entero: se buscan en el texto los vídeos y se lee solo
    // cada uno (unos KB). El árbol completo ocupa unas 4 veces la respuesta,
    // y con el vídeo en marcha al Mini le quedan pocos MB.
    std::size_t pos = 0;
    while (items.size() < max_items) {
        bool is_lockup = false;
        const std::size_t key_end = NextVideoKey(json, pos, is_lockup);
        if (key_end == std::string::npos) break;
        std::size_t start = key_end;
        while (start < json.size() && (json[start] == ' ' || json[start] == '\n')) ++start;
        if (start >= json.size() || json[start] != '{') {
            pos = key_end;
            continue;
        }
        const std::size_t end = ObjectEnd(json, start);
        if (end == std::string::npos) break;
        pos = end;  // dentro no hay más vídeos
        cJSON* node = cJSON_ParseWithLength(json.data() + start, end - start);
        if (!node) continue;
        if (g_parse_probe) {
            const std::size_t used = g_parse_probe();
            if (used > g_parse_peak) g_parse_peak = used;
        }
        VideoItem item;
        const bool ok = is_lockup ? FromLockup(node, item, shorts) : FromTile(node, item);
        cJSON_Delete(node);
        bool repeated = false;
        for (const VideoItem& other : items) {
            if (other.id == item.id) repeated = true;
        }
        if (ok && !repeated) items.push_back(item);
    }
    return items.size();
}
