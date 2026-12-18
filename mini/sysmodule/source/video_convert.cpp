#include "video_convert.hpp"

namespace {
    // Matriz de Bayer 4x4: reparte el error al pasar de 8 a 4 bits por canal.
    constexpr uint8_t kBayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

    inline int To4Bits(int value, int dither) {
        value = value < 0 ? 0 : value > 255 ? 255 : value;
        const int result = (value * 15 + dither * 16) / 255;
        return result > 15 ? 15 : result;
    }
}

bool ConvertToRgba4444(const vpx_image_t* image, int max_width, int max_height,
                       std::vector<uint16_t>& out, int& width, int& height) {
    if (!image || (image->fmt != VPX_IMG_FMT_I420 && image->fmt != VPX_IMG_FMT_YV12)) {
        return false;  // solo 8 bits 4:2:0 (perfil 0, el de YouTube en baja resolución)
    }
    const int u_plane = image->fmt == VPX_IMG_FMT_YV12 ? VPX_PLANE_V : VPX_PLANE_U;
    const int v_plane = image->fmt == VPX_IMG_FMT_YV12 ? VPX_PLANE_U : VPX_PLANE_V;
    const uint8_t* const planes[3] = {image->planes[VPX_PLANE_Y], image->planes[u_plane],
                                      image->planes[v_plane]};
    const int strides[3] = {image->stride[VPX_PLANE_Y], image->stride[u_plane],
                            image->stride[v_plane]};
    return ConvertPlanesToRgba4444(planes, strides, static_cast<int>(image->d_w),
                                   static_cast<int>(image->d_h), max_width, max_height, out,
                                   width, height);
}

bool ConvertPlanesToRgba4444(const uint8_t* const planes[3], const int strides[3],
                             int source_width, int source_height, int max_width,
                             int max_height, std::vector<uint16_t>& out, int& width,
                             int& height) {
    if (source_width <= 0 || source_height <= 0) {
        return false;
    }
    const int max_side = max_width > max_height ? max_width : max_height;
    const long max_pixels = static_cast<long>(max_width) * max_height;
    int step = 1;
    while (source_width / step > max_side || source_height / step > max_side ||
           static_cast<long>(source_width / step) * (source_height / step) > max_pixels) {
        ++step;
    }
    width = source_width / step;
    height = source_height / step;
    if (width <= 0 || height <= 0) {
        return false;
    }
    out.resize(static_cast<std::size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const int sy = y * step;
        const uint8_t* y_row = planes[0] + sy * strides[0];
        const uint8_t* u_row = planes[1] + (sy >> 1) * strides[1];
        const uint8_t* v_row = planes[2] + (sy >> 1) * strides[2];
        uint16_t* row = out.data() + static_cast<std::size_t>(y) * width;
        const uint8_t* bayer = kBayer[y & 3];
        for (int x = 0; x < width; ++x) {
            const int sx = x * step;
            // BT.601, rango limitado.
            const int c = 298 * (y_row[sx] - 16);
            const int d = u_row[sx >> 1] - 128;
            const int e = v_row[sx >> 1] - 128;
            const int dither = bayer[x & 3];
            const int r = To4Bits((c + 409 * e + 128) >> 8, dither);
            const int g = To4Bits((c - 100 * d - 208 * e + 128) >> 8, dither);
            const int b = To4Bits((c + 516 * d + 128) >> 8, dither);
            row[x] = static_cast<uint16_t>(r | g << 4 | b << 8 | 0xF << 12);
        }
    }
    return true;
}
