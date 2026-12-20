#pragma once

// 1.10.1: todo pasa a llamarse OverTube también en la SD.
//   config/wyldtube/                 -> config/overtube/
//   switch/.overlays/wyldtube-mini.ovl -> switch/.overlays/overtube.ovl
//   [wyldtube-mini.ovl] en overlays.ini de Ultrahand -> [overtube.ovl]
// Lo hace el Mini al arrancar la consola (antes de abrir sus archivos) y, por
// si acaso, el overlay al abrirse. Nada se pierde: lo que solo está en la
// carpeta antigua (cuenta, cola, historial, ajustes...) se mueve; lo que ya
// trae la nueva desde el ZIP (certificados, clientes, licencias) se queda.

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace migracion {

constexpr const char* kOldDir = "sdmc:/config/wyldtube";
constexpr const char* kNewDir = "sdmc:/config/overtube";
constexpr const char* kOldOverlay = "sdmc:/switch/.overlays/wyldtube-mini.ovl";
constexpr const char* kNewOverlay = "sdmc:/switch/.overlays/overtube.ovl";
constexpr const char* kOverlaysIni = "sdmc:/config/ultrahand/overlays.ini";
constexpr const char* kOldSection = "[wyldtube-mini.ovl]";
constexpr const char* kNewSection = "[overtube.ovl]";
constexpr const char* kOldName = "custom_name=WyldTube";
constexpr const char* kNewName = "custom_name=OverTube";

inline bool Exists(const std::string& path, bool* is_dir = nullptr) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    if (is_dir) *is_dir = S_ISDIR(st.st_mode);
    return true;
}

// Mueve el contenido de from a to sin pisar lo que ya haya en to, y borra from.
inline void MoveTree(const std::string& from, const std::string& to) {
    std::vector<std::string> names;
    DIR* dir = opendir(from.c_str());
    if (!dir) return;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..") names.push_back(name);
    }
    closedir(dir);
    mkdir(to.c_str(), 0777);
    for (const std::string& name : names) {
        const std::string src = from + "/" + name;
        const std::string dst = to + "/" + name;
        bool src_dir = false, dst_dir = false;
        Exists(src, &src_dir);
        if (!Exists(dst, &dst_dir)) {
            rename(src.c_str(), dst.c_str());
        } else if (src_dir && dst_dir) {
            MoveTree(src, dst);
        } else if (!src_dir) {
            remove(src.c_str());  // la copia nueva (del ZIP) manda
        }
    }
    rmdir(from.c_str());
}

inline void MoveDataDir() {
    bool is_dir = false;
    if (!Exists(kOldDir, &is_dir) || !is_dir) return;
    mkdir("sdmc:/config", 0777);
    if (!Exists(kNewDir)) {
        if (rename(kOldDir, kNewDir) == 0) return;
    }
    MoveTree(kOldDir, kNewDir);
}

// El .ovl antiguo sobra en cuanto está el nuevo (si no, Ultrahand mostraría
// OverTube dos veces).
inline void RemoveOldOverlay() {
    if (Exists(kNewOverlay) && Exists(kOldOverlay)) remove(kOldOverlay);
}

inline std::string Trim(const std::string& text) {
    std::size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) --b;
    return text.substr(a, b - a);
}

// La sección del overlay antiguo (combo, nombre, modo tarjeta, orden en la
// lista...) pasa a la del nuevo. Si Ultrahand ya creó una para overtube.ovl con
// sus valores por defecto, se cambia por la antigua, que es la de la persona.
inline void MoveUltrahandSection() {
    if (!Exists(kNewOverlay)) return;
    FILE* in = fopen(kOverlaysIni, "rb");
    if (!in) return;
    std::string text;
    char buffer[4096];
    size_t got;
    while ((got = fread(buffer, 1, sizeof(buffer), in)) > 0 && text.size() < 512 * 1024) text.append(buffer, got);
    fclose(in);

    std::vector<std::string> lines;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        lines.push_back(text.substr(pos, end - pos));
        pos = end + 1;
    }
    // Hay que tocar el archivo si sigue la sección antigua o si la nuestra aún
    // lleva el nombre que ponían las versiones antiguas.
    bool has_old = false, old_name = false;
    std::string section;
    for (const std::string& raw : lines) {
        const std::string line = Trim(raw);
        if (!line.empty() && line.front() == '[') section = line;
        if (line == kOldSection) has_old = true;
        if ((section == kOldSection || section == kNewSection) && line == kOldName) old_name = true;
    }
    if (!has_old && !old_name) return;

    std::string out;
    bool skipping = false;
    for (const std::string& raw : lines) {
        const std::string line = Trim(raw);
        if (!line.empty() && line.front() == '[') {
            // Si está la antigua, la nueva es la que creó Ultrahand por defecto.
            skipping = has_old && line == kNewSection;
            if (skipping) continue;
            section = line;
            if (line == kOldSection) {
                out += std::string(kNewSection) + "\n";
                continue;
            }
        }
        if (skipping) continue;
        if ((section == kOldSection || section == kNewSection) && line == kOldName) {
            out += std::string(kNewName) + "\n";
            continue;
        }
        std::string copy = raw;
        if (!copy.empty() && copy.back() == '\r') copy.pop_back();
        out += copy + "\n";
    }

    const std::string tmp = std::string(kOverlaysIni) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    const bool ok = fwrite(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    if (!ok) {
        remove(tmp.c_str());
        return;
    }
    remove(kOverlaysIni);
    rename(tmp.c_str(), kOverlaysIni);
}

inline void Run() {
    MoveDataDir();
    RemoveOldOverlay();
    MoveUltrahandSection();
}

}  // namespace migracion
