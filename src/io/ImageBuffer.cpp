#include "io/ImageBuffer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sss {

ImageBuffer ImageBuffer::makeGray8(int32_t w, int32_t h, uint8_t fill, int32_t dpiVal) {
    ImageBuffer out;
    if (w <= 0 || h <= 0) return out;
    out.width = w;
    out.height = h;
    out.channels = 1;
    out.dpi = dpiVal > 0 ? dpiVal : 300;
    out.pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), fill);
    return out;
}

ImageBuffer ImageBuffer::makeRgba8(int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                   int32_t dpiVal) {
    ImageBuffer out;
    if (w <= 0 || h <= 0) return out;
    out.width = w;
    out.height = h;
    out.channels = 4;
    out.dpi = dpiVal > 0 ? dpiVal : 300;
    out.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    for (size_t i = 0; i < out.pixels.size(); i += 4) {
        out.pixels[i + 0] = r;
        out.pixels[i + 1] = g;
        out.pixels[i + 2] = b;
        out.pixels[i + 3] = a;
    }
    return out;
}

ImageBuffer ImageBuffer::toGray8() const {
    if (empty()) return {};
    if (channels == 1) return *this;
    ImageBuffer out;
    out.width = width;
    out.height = height;
    out.channels = 1;
    out.dpi = dpi;
    out.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < n; ++i) {
        const size_t p = i * static_cast<size_t>(channels);
        if (channels >= 3) {
            // ITU-R BT.709 integer approximation
            const uint32_t y = (54u * pixels[p + 0] + 183u * pixels[p + 1] + 19u * pixels[p + 2]) >> 8;
            out.pixels[i] = static_cast<uint8_t>(std::min<uint32_t>(y, 255u));
        } else {
            out.pixels[i] = pixels[p];
        }
    }
    return out;
}

ImageBuffer ImageBuffer::toRgba8() const {
    if (empty()) return {};
    if (channels == 4) return *this;
    ImageBuffer out;
    out.width = width;
    out.height = height;
    out.channels = 4;
    out.dpi = dpi;
    const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
    out.pixels.resize(n * 4u);
    for (size_t i = 0; i < n; ++i) {
        const size_t dst = i * 4u;
        const size_t src = i * static_cast<size_t>(channels);
        if (channels == 1) {
            const uint8_t v = pixels[src];
            out.pixels[dst + 0] = v;
            out.pixels[dst + 1] = v;
            out.pixels[dst + 2] = v;
            out.pixels[dst + 3] = 255;
        } else if (channels == 2) {
            const uint8_t v = pixels[src];
            out.pixels[dst + 0] = v;
            out.pixels[dst + 1] = v;
            out.pixels[dst + 2] = v;
            out.pixels[dst + 3] = pixels[src + 1];
        } else {
            out.pixels[dst + 0] = pixels[src + 0];
            out.pixels[dst + 1] = pixels[src + 1];
            out.pixels[dst + 2] = pixels[src + 2];
            out.pixels[dst + 3] = 255;
        }
    }
    return out;
}

ImageBuffer ImageBuffer::crop(RectI rect) const {
    if (empty()) return {};
    const int32_t x0 = std::clamp(rect.x, 0, width);
    const int32_t y0 = std::clamp(rect.y, 0, height);
    const int32_t x1 = std::clamp(rect.x + rect.w, x0, width);
    const int32_t y1 = std::clamp(rect.y + rect.h, y0, height);
    const int32_t cw = x1 - x0;
    const int32_t ch = y1 - y0;
    if (cw <= 0 || ch <= 0) return {};

    ImageBuffer out;
    out.width = cw;
    out.height = ch;
    out.channels = channels;
    out.dpi = dpi;
    const size_t rowBytes = static_cast<size_t>(cw) * static_cast<size_t>(channels);
    const size_t srcStride = stride();
    out.pixels.resize(rowBytes * static_cast<size_t>(ch));
    for (int32_t y = 0; y < ch; ++y) {
        const uint8_t* srcRow = pixels.data() + static_cast<size_t>(y0 + y) * srcStride +
                                static_cast<size_t>(x0) * static_cast<size_t>(channels);
        std::memcpy(out.pixels.data() + static_cast<size_t>(y) * rowBytes, srcRow, rowBytes);
    }
    return out;
}

ImageBuffer ImageBuffer::rotateCw(int degrees) const {
    if (empty()) return {};
    const int d = ((degrees % 360) + 360) % 360;
    if (d == 0) return *this;

    ImageBuffer out;
    out.channels = channels;
    out.dpi = dpi;
    const size_t c = static_cast<size_t>(channels);
    if (d == 90) {
        out.width = height;
        out.height = width;
        out.pixels.resize(pixels.size());
        for (int32_t y = 0; y < height; ++y) {
            for (int32_t x = 0; x < width; ++x) {
                const int32_t dx = height - 1 - y;
                const int32_t dy = x;
                std::memcpy(out.pixels.data() + (static_cast<size_t>(dy) * out.width + dx) * c,
                            pixels.data() + (static_cast<size_t>(y) * width + x) * c, c);
            }
        }
    } else if (d == 180) {
        out.width = width;
        out.height = height;
        out.pixels.resize(pixels.size());
        for (int32_t y = 0; y < height; ++y) {
            for (int32_t x = 0; x < width; ++x) {
                const int32_t dx = width - 1 - x;
                const int32_t dy = height - 1 - y;
                std::memcpy(out.pixels.data() + (static_cast<size_t>(dy) * out.width + dx) * c,
                            pixels.data() + (static_cast<size_t>(y) * width + x) * c, c);
            }
        }
    } else if (d == 270) {
        out.width = height;
        out.height = width;
        out.pixels.resize(pixels.size());
        for (int32_t y = 0; y < height; ++y) {
            for (int32_t x = 0; x < width; ++x) {
                const int32_t dx = y;
                const int32_t dy = width - 1 - x;
                std::memcpy(out.pixels.data() + (static_cast<size_t>(dy) * out.width + dx) * c,
                            pixels.data() + (static_cast<size_t>(y) * width + x) * c, c);
            }
        }
    } else {
        return *this;
    }
    return out;
}

ImageBuffer ImageBuffer::resizeArea(int32_t dstW, int32_t dstH) const {
    if (empty() || dstW <= 0 || dstH <= 0) return {};
    if (dstW == width && dstH == height) return *this;

    ImageBuffer out;
    out.width = dstW;
    out.height = dstH;
    out.channels = channels;
    out.dpi = dpi;
    out.pixels.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * static_cast<size_t>(channels));

    const double sx = static_cast<double>(width) / static_cast<double>(dstW);
    const double sy = static_cast<double>(height) / static_cast<double>(dstH);

    if (dstW < width || dstH < height) {
        // Exact box-area integration for crisp thin staff lines when downsampling
        for (int32_t dy = 0; dy < dstH; ++dy) {
            const double y0 = dy * sy;
            const double y1 = std::min(static_cast<double>(height), (dy + 1) * sy);
            const int32_t iy0 = static_cast<int32_t>(std::floor(y0));
            const int32_t iy1 = std::min(height - 1, static_cast<int32_t>(std::ceil(y1)) - 1);
            for (int32_t dx = 0; dx < dstW; ++dx) {
                const double x0 = dx * sx;
                const double x1 = std::min(static_cast<double>(width), (dx + 1) * sx);
                const int32_t ix0 = static_cast<int32_t>(std::floor(x0));
                const int32_t ix1 = std::min(width - 1, static_cast<int32_t>(std::ceil(x1)) - 1);

                double acc[4]{0.0, 0.0, 0.0, 0.0};
                double wsum = 0.0;
                for (int32_t iy = iy0; iy <= iy1; ++iy) {
                    const double wy = std::min<double>(iy + 1, y1) - std::max<double>(iy, y0);
                    const uint8_t* row = pixels.data() + static_cast<size_t>(iy) * static_cast<size_t>(width) * channels;
                    for (int32_t ix = ix0; ix <= ix1; ++ix) {
                        const double wx = std::min<double>(ix + 1, x1) - std::max<double>(ix, x0);
                        const double w = wx * wy;
                        wsum += w;
                        const size_t idx = static_cast<size_t>(ix) * channels;
                        for (int32_t c = 0; c < channels; ++c) {
                            acc[c] += w * row[idx + c];
                        }
                    }
                }
                const double inv = (wsum > 0.0) ? (1.0 / wsum) : 1.0;
                uint8_t* dst = out.pixels.data() + (static_cast<size_t>(dy) * dstW + dx) * channels;
                for (int32_t c = 0; c < channels; ++c) {
                    dst[c] = static_cast<uint8_t>(std::clamp(std::lround(acc[c] * inv), 0L, 255L));
                }
            }
        }
    } else {
        // Bilinear upsampling
        for (int32_t dy = 0; dy < dstH; ++dy) {
            const float fy = std::clamp((dy + 0.5f) * static_cast<float>(sy) - 0.5f, 0.0f, static_cast<float>(height - 1));
            const int32_t y0 = static_cast<int32_t>(std::floor(fy));
            const int32_t y1 = std::min(y0 + 1, height - 1);
            const float wy = fy - static_cast<float>(y0);
            for (int32_t dx = 0; dx < dstW; ++dx) {
                const float fx = std::clamp((dx + 0.5f) * static_cast<float>(sx) - 0.5f, 0.0f, static_cast<float>(width - 1));
                const int32_t x0 = static_cast<int32_t>(std::floor(fx));
                const int32_t x1 = std::min(x0 + 1, width - 1);
                const float wx = fx - static_cast<float>(x0);
                uint8_t* dst = out.pixels.data() + (static_cast<size_t>(dy) * dstW + dx) * channels;
                for (int32_t c = 0; c < channels; ++c) {
                    const float p00 = pixels[(static_cast<size_t>(y0) * width + x0) * channels + c];
                    const float p10 = pixels[(static_cast<size_t>(y0) * width + x1) * channels + c];
                    const float p01 = pixels[(static_cast<size_t>(y1) * width + x0) * channels + c];
                    const float p11 = pixels[(static_cast<size_t>(y1) * width + x1) * channels + c];
                    const float top = p00 + (p10 - p00) * wx;
                    const float bot = p01 + (p11 - p01) * wx;
                    dst[c] = static_cast<uint8_t>(std::clamp(std::lround(top + (bot - top) * wy), 0L, 255L));
                }
            }
        }
    }
    return out;
}

namespace {

inline float cubicWeight(float x) noexcept {
    constexpr float a = -0.5f; // Catmull-Rom spline
    x = std::fabs(x);
    if (x <= 1.0f) return (a + 2.0f) * x * x * x - (a + 3.0f) * x * x + 1.0f;
    if (x < 2.0f) return a * x * x * x - 5.0f * a * x * x + 8.0f * a * x - 4.0f * a;
    return 0.0f;
}

} // namespace

uint8_t ImageBuffer::sampleBilinearGray(float x, float y, uint8_t borderVal) const noexcept {
    if (empty() || x < -0.5f || y < -0.5f || x > width - 0.5f || y > height - 0.5f) {
        return borderVal;
    }
    const float cx = std::clamp(x, 0.0f, static_cast<float>(width - 1));
    const float cy = std::clamp(y, 0.0f, static_cast<float>(height - 1));
    const int32_t x0 = static_cast<int32_t>(std::floor(cx));
    const int32_t y0 = static_cast<int32_t>(std::floor(cy));
    const int32_t x1 = std::min(x0 + 1, width - 1);
    const int32_t y1 = std::min(y0 + 1, height - 1);
    const float wx = cx - static_cast<float>(x0);
    const float wy = cy - static_cast<float>(y0);
    const auto at = [this](int32_t ix, int32_t iy) noexcept -> float {
        return static_cast<float>(pixels[(static_cast<size_t>(iy) * width + ix) * channels]);
    };
    const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * wx;
    const float bot = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * wx;
    return static_cast<uint8_t>(std::clamp(std::lround(top + (bot - top) * wy), 0L, 255L));
}

uint8_t ImageBuffer::sampleBicubicGray(float x, float y, uint8_t borderVal) const noexcept {
    if (empty() || x < 0.0f || y < 0.0f || x > static_cast<float>(width - 1) || y > static_cast<float>(height - 1)) {
        return borderVal;
    }
    const int32_t ix = static_cast<int32_t>(std::floor(x));
    const int32_t iy = static_cast<int32_t>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);

    float wx[4], wy[4];
    for (int i = 0; i < 4; ++i) {
        wx[i] = cubicWeight(fx - static_cast<float>(i - 1));
        wy[i] = cubicWeight(fy - static_cast<float>(i - 1));
    }

    float acc = 0.0f;
    for (int j = 0; j < 4; ++j) {
        const int32_t sy = std::clamp(iy + j - 1, 0, height - 1);
        const uint8_t* row = pixels.data() + static_cast<size_t>(sy) * static_cast<size_t>(width) * channels;
        float rowSum = 0.0f;
        for (int i = 0; i < 4; ++i) {
            const int32_t sx = std::clamp(ix + i - 1, 0, width - 1);
            rowSum += wx[i] * static_cast<float>(row[static_cast<size_t>(sx) * channels]);
        }
        acc += wy[j] * rowSum;
    }
    return static_cast<uint8_t>(std::clamp(std::lround(acc), 0L, 255L));
}

} // namespace sss
