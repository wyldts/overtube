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
    out.resize(static_cast<std::size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const int source_y = y * source_height / height;
        for (int x = 0; x < width; ++x) {
            const int source_x = x * source_width / width;
            const uint8_t* p =
                pixels + (static_cast<std::size_t>(source_y) * source_width + source_x) * 3;
            out[static_cast<std::size_t>(y) * width + x] =
                static_cast<uint16_t>((p[0] >> 4) | (p[1] >> 4) << 4 | (p[2] >> 4) << 8 | 0xF << 12);
        }
    }
    stbi_image_free(pixels);
    return true;
}
