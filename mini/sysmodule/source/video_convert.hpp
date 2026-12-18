#pragma once

#include <vpx/vpx_image.h>

#include <cstdint>
#include <vector>

// Pasa un fotograma I420/YV12 de 8 bits a RGBA4444 (orden de bits de
// tsl::Color) con tramado ordenado, reduciéndolo si no cabe: como mucho
// max_width x max_height píxeles en total, con el lado mayor hasta max_width
// (así un vídeo vertical cabe igual que uno horizontal). Devuelve false si el
// formato no es compatible.
bool ConvertToRgba4444(const vpx_image_t* image, int max_width, int max_height,
                       std::vector<uint16_t>& out, int& width, int& height);

// Lo mismo a partir de los tres planos Y, U y V de un fotograma 4:2:0 de 8
// bits (el H.264 de ffmpeg).
bool ConvertPlanesToRgba4444(const uint8_t* const planes[3], const int strides[3],
                             int source_width, int source_height, int max_width,
                             int max_height, std::vector<uint16_t>& out, int& width,
                             int& height);
