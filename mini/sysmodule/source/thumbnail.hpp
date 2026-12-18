#pragma once

#include "http.hpp"

#include <cstdint>
#include <string>
#include <vector>

// Descarga la miniatura del vídeo y la guarda en thumb.rgba (320x180 RGBA)
// para que la muestre el overlay.
bool SaveThumbnail(Http& http, const std::string& video_id);

// Decodifica un JPEG y lo reduce a width x height en RGBA4444 (el orden de
// bits de tsl::Color), para las listas del overlay.
bool DecodeThumbnail4444(const std::string& jpeg, int width, int height,
                         std::vector<uint16_t>& out);
