#pragma once

#include <cstdint>
#include <vector>

#include "io/IoExport.h"

namespace sss {

struct RectI {
    int32_t x{0};
    int32_t y{0};
    int32_t w{0};
    int32_t h{0};
};

/// Contiguous row-major 8-bit image buffer (1=Gray8, 3=RGB8, 4=RGBA8).
struct SSSIO_EXPORT ImageBuffer {
    int32_t width{0};
    int32_t height{0};
    int32_t channels{0};
    int32_t dpi{300};
    std::vector<uint8_t> pixels;

    [[nodiscard]] bool empty() const noexcept {
        return width <= 0 || height <= 0 || channels <= 0 ||
               pixels.size() < static_cast<size_t>(width) * height * channels;
    }

    [[nodiscard]] size_t stride() const noexcept {
        return static_cast<size_t>(width) * static_cast<size_t>(channels);
    }

    [[nodiscard]] ImageBuffer toGray8() const;
    [[nodiscard]] ImageBuffer toRgba8() const;
    [[nodiscard]] ImageBuffer crop(RectI rect) const;
    [[nodiscard]] ImageBuffer rotateCw(int degrees) const; // 0, 90, 180, 270
    [[nodiscard]] ImageBuffer resizeArea(int32_t dstW, int32_t dstH) const;
    [[nodiscard]] uint8_t sampleBicubicGray(float x, float y, uint8_t borderVal = 255) const noexcept;
    [[nodiscard]] uint8_t sampleBilinearGray(float x, float y, uint8_t borderVal = 255) const noexcept;

    static ImageBuffer makeGray8(int32_t w, int32_t h, uint8_t fill = 255, int32_t dpiVal = 300);
    static ImageBuffer makeRgba8(int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255,
                                 int32_t dpiVal = 300);
};

} // namespace sss
