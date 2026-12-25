#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>

#include "common/Utf8.h"
#include "io/ImageBuffer.h"

namespace sss_test {

struct TempDir {
    std::string path;

    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto p = std::filesystem::temp_directory_path() /
                       ("sss-test-" + std::to_string(stamp) + "-" + std::to_string(reinterpret_cast<uintptr_t>(this)));
        std::filesystem::create_directories(p);
        path = sss::pathToUtf8(p);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(sss::u8path(path), ec);
    }

    [[nodiscard]] std::string filePath(const std::string& name) const {
        return sss::pathToUtf8(sss::u8path(path) / name);
    }
};

inline void fillRectGray(sss::ImageBuffer& img, int x0, int y0, int x1, int y1, uint8_t val) {
    x0 = std::clamp(x0, 0, img.width);
    x1 = std::clamp(x1, 0, img.width);
    y0 = std::clamp(y0, 0, img.height);
    y1 = std::clamp(y1, 0, img.height);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            img.pixels[static_cast<size_t>(y) * img.width + x] = val;
        }
    }
}

/// Renders a synthetic crisp musical score page (1200x1680) with:
/// - Header hymn number '7' at top-right & centered title bar
/// - 4 musical systems of 5-line staves with left & right barlines
/// - Lyrics band between systems
/// - Framed curiosity box below the last staff
/// Optional vertical bow (cylindrical book-page sag) and gentle illumination gradient.
inline sss::ImageBuffer makeSyntheticScorePage(int w = 1200, int h = 1680,
                                               float bowPx = 0.0f,
                                               float tiltPx = 0.0f,
                                               bool addDirtAndStains = false) {
    sss::ImageBuffer img = sss::ImageBuffer::makeGray8(w, h, 245, 300);

    // Subtle uneven lighting gradient (darker near left gutter)
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float gx = static_cast<float>(x) / w;
            const int shade = static_cast<int>(std::lround(205.0f + 45.0f * std::clamp(gx * 1.4f, 0.0f, 1.0f)));
            img.pixels[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(std::clamp(shade, 140, 250));
        }
    }

    const int sx0 = static_cast<int>(w * 0.12f);
    const int sx1 = static_cast<int>(w * 0.88f);
    const float spanX = static_cast<float>(sx1 - sx0);

    auto yOffsetAt = [&](int x) -> float {
        const float u = (static_cast<float>(x) - sx0) / spanX; // [0..1]
        const float bow = bowPx * (4.0f * u * (1.0f - u));     // parabolic sag max at center
        const float tilt = tiltPx * (u - 0.5f);
        return bow + tilt;
    };

    // Header title + page number '7' block
    fillRectGray(img, static_cast<int>(w * 0.30f), static_cast<int>(h * 0.055f),
                 static_cast<int>(w * 0.70f), static_cast<int>(h * 0.072f), 25);
    fillRectGray(img, static_cast<int>(w * 0.83f), static_cast<int>(h * 0.052f),
                 static_cast<int>(w * 0.87f), static_cast<int>(h * 0.076f), 20);

    // 4 systems of 5-line staves
    const int sysYs[4] = {
        static_cast<int>(h * 0.15f),
        static_cast<int>(h * 0.33f),
        static_cast<int>(h * 0.51f),
        static_cast<int>(h * 0.69f)
    };
    const int lineGap = std::max(8, h / 140);
    for (int s = 0; s < 4; ++s) {
        for (int l = 0; l < 5; ++l) {
            const float baseY = static_cast<float>(sysYs[s] + l * lineGap);
            for (int x = sx0; x <= sx1; ++x) {
                const int iy = std::clamp(static_cast<int>(std::lround(baseY + yOffsetAt(x))), 0, h - 2);
                img.pixels[static_cast<size_t>(iy) * w + x] = 20;
                img.pixels[static_cast<size_t>(iy + 1) * w + x] = 35;
            }
        }
        // Left & right vertical system barlines
        const int yTopL = static_cast<int>(std::lround(sysYs[s] + yOffsetAt(sx0)));
        const int yBotL = static_cast<int>(std::lround(sysYs[s] + 4 * lineGap + yOffsetAt(sx0)));
        fillRectGray(img, sx0, yTopL, sx0 + 4, yBotL + 1, 15);
        const int yTopR = static_cast<int>(std::lround(sysYs[s] + yOffsetAt(sx1)));
        const int yBotR = static_cast<int>(std::lround(sysYs[s] + 4 * lineGap + yOffsetAt(sx1)));
        fillRectGray(img, sx1 - 3, yTopR, sx1 + 1, yBotR + 1, 15);
        // Noteheads for realism
        for (int n = 1; n <= 6; ++n) {
            const int nx = sx0 + static_cast<int>(spanX * n / 7.0f);
            const int ny = static_cast<int>(std::lround(sysYs[s] + 2 * lineGap + yOffsetAt(nx)));
            fillRectGray(img, nx - 6, ny - 5, nx + 6, ny + 5, 18);
        }
    }

    // Framed curiosity box near bottom (y = 0.80..0.93)
    const int bx0 = static_cast<int>(w * 0.14f);
    const int bx1 = static_cast<int>(w * 0.86f);
    const int by0 = static_cast<int>(h * 0.81f);
    const int by1 = static_cast<int>(h * 0.93f);
    fillRectGray(img, bx0, by0, bx1, by0 + 4, 25);
    fillRectGray(img, bx0, by1 - 4, bx1, by1, 25);
    fillRectGray(img, bx0, by0, bx0 + 4, by1, 25);
    fillRectGray(img, bx1 - 4, by0, bx1, by1, 25);
    // Gray text lines inside box
    fillRectGray(img, bx0 + 40, by0 + 36, bx1 - 40, by0 + 50, 95);
    fillRectGray(img, bx0 + 40, by0 + 70, bx1 - 80, by0 + 84, 95);

    if (addDirtAndStains) {
        // Outer border finger/stitch dirt touching top & left edge
        fillRectGray(img, 0, 0, 8, 90, 40);
        fillRectGray(img, 0, h - 10, 60, h, 35);
        // Faint near-white smudge between systems 1 and 2
        fillRectGray(img, static_cast<int>(w * 0.35f), static_cast<int>(h * 0.255f),
                     static_cast<int>(w * 0.55f), static_cast<int>(h * 0.290f), 208);
        // Isolated 2x2 dust speck in open margin
        fillRectGray(img, static_cast<int>(w * 0.06f), static_cast<int>(h * 0.50f),
                     static_cast<int>(w * 0.06f) + 2, static_cast<int>(h * 0.50f) + 2, 30);
    }
    return img;
}

inline sss::ImageBuffer makeSyntheticSpread(int halfW = 800, int h = 1120) {
    const auto left = makeSyntheticScorePage(halfW, h, 0.0f, 0.0f, false);
    const auto right = makeSyntheticScorePage(halfW, h, 0.0f, 0.0f, false);
    const int gutter = 48;
    sss::ImageBuffer spread = sss::ImageBuffer::makeGray8(halfW * 2 + gutter, h, 240, 300);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < halfW; ++x) {
            spread.pixels[static_cast<size_t>(y) * spread.width + x] =
                left.pixels[static_cast<size_t>(y) * halfW + x];
            spread.pixels[static_cast<size_t>(y) * spread.width + halfW + gutter + x] =
                right.pixels[static_cast<size_t>(y) * halfW + x];
        }
        // Soft smooth vertical spine shadow in gutter (should NOT fool high-pass zero-ink detector!)
        for (int gx = 0; gx < gutter; ++gx) {
            const float d = std::fabs(static_cast<float>(gx) - gutter * 0.5f) / (gutter * 0.5f);
            spread.pixels[static_cast<size_t>(y) * spread.width + halfW + gx] =
                static_cast<uint8_t>(std::lround(150.0f + 90.0f * d));
        }
    }
    return spread;
}

} // namespace sss_test
