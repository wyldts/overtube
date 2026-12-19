#include "thumbnail.hpp"

#include "innertube.hpp"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <cstdlib>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "stb_image.h"

bool SaveThumbnail(Http& http, const std::string& video_id) {
    const std::string url = ThumbnailUrl(video_id);
    Http::Response response;
    if (!http.Request(url, {"User-Agent: Mozilla/5.0"}, nullptr, nullptr, 512 * 1024,
                      response)) {
        Log("miniatura: %s", response.error.c_str());
        return false;
    }
    int width = 0;
    int height = 0;
    int components = 0;
    unsigned char* pixels = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(response.body.data()),
        static_cast<int>(response.body.size()), &width, &height, &components, 4);
    if (!pixels || width <= 0 || height <= 0) {
        Log("miniatura: no se pudo decodificar");
        if (pixels) {
            stbi_image_free(pixels);
        }
        return false;
    }

    // Escalado al tamaño fijo (vecino más cercano: es una miniatura).
    constexpr int kWidth = WYLDTUBE_THUMB_WIDTH;
    constexpr int kHeight = WYLDTUBE_THUMB_HEIGHT;
    std::vector<uint8_t> scaled(static_cast<std::size_t>(kWidth) * kHeight * 4);
    for (int y = 0; y < kHeight; ++y) {
        const int source_y = y * height / kHeight;
        for (int x = 0; x < kWidth; ++x) {
            const int source_x = x * width / kWidth;
            const uint8_t* from = pixels + (static_cast<std::size_t>(source_y) * width + source_x) * 4;
            uint8_t* to = scaled.data() + (static_cast<std::size_t>(y) * kWidth + x) * 4;
            to[0] = from[0];
            to[1] = from[1];
            to[2] = from[2];
            to[3] = 0xFF;
        }
    }
    stbi_image_free(pixels);
    return WriteWholeFile(WYLDTUBE_THUMB_PATH, scaled.data(), scaled.size());
}

bool DecodeThumbnail4444(const std::string& jpeg, int width, int height,
                         std::vector<uint16_t>& out) {
    int source_width = 0;
    int source_height = 0;
    int components = 0;
    unsigned char* pixels = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(jpeg.data()), static_cast<int>(jpeg.size()),
        &source_width, &source_height, &components, 3);
    if (!pixels || source_width <= 0 || source_height <= 0) {
        if (pixels) {
            stbi_image_free(pixels);
        }
        return false;
    }
    // Cada píxel de salida es la media de su zona de la imagen (antes se
    // tomaba uno solo: dientes de sierra), y al pasar a 4 bits por color se
    // reparte el error con un tramado 4x4 (sin él salían bandas de color).
    static constexpr uint8_t kDither[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    out.resize(static_cast<std::size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const int y0 = y * source_height / height;
        int y1 = (y + 1) * source_height / height;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < width; ++x) {
            const int x0 = x * source_width / width;
            int x1 = (x + 1) * source_width / width;
            if (x1 <= x0) x1 = x0 + 1;
            unsigned sum[3] = {0, 0, 0};
            for (int sy = y0; sy < y1; ++sy) {
                const uint8_t* p = pixels + (static_cast<std::size_t>(sy) * source_width + x0) * 3;
                for (int sx = x0; sx < x1; ++sx, p += 3) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                }
            }
            const unsigned count = static_cast<unsigned>((y1 - y0) * (x1 - x0));
            const unsigned threshold = kDither[y & 3][x & 3];
            unsigned channel[3];
            for (int c = 0; c < 3; ++c) {
                // 0-255 a 0-15 con el umbral del tramado (en dieciseisavos).
                const unsigned value = (sum[c] / count) * 15 * 16 / 255 + threshold;
                channel[c] = value / 16 > 15 ? 15 : value / 16;
            }
            out[static_cast<std::size_t>(y) * width + x] =
                static_cast<uint16_t>(channel[0] | channel[1] << 4 | channel[2] << 8 | 0xF << 12);
        }
    }
    stbi_image_free(pixels);
    return true;
}
