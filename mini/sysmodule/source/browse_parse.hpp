#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Un vídeo de una lista de YouTube (búsqueda, "a continuación", historial).
struct VideoItem {
    std::string id;
    std::string title;
    std::string channel;
    std::string duration;  // "9:55" ("" si no se sabe; "EN DIRECTO" en directos)
    std::string info;      // "203 K visualizaciones • hace 16 horas"
};

// Saca los vídeos (no las listas; los Shorts solo si shorts es true) de una respuesta de InnerTube
// del cliente TVHTML5: "lockupViewModel" en /search y "tileRenderer" en /next.
// Los busca en todo el texto (y lee solo cada vídeo, sin el árbol entero),
// así que aguanta cambios de estructura alrededor y gasta poca memoria.
std::size_t ParseVideoList(const std::string& json, std::size_t max_items,
                           std::vector<VideoItem>& items, bool shorts = false);

// Para el registro: si se pone, se llama tras leer cada vídeo y lo máximo que
// devuelve queda en g_parse_peak.
extern std::size_t (*g_parse_probe)();
extern std::size_t g_parse_peak;
