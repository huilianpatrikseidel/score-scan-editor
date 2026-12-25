#include "engine/OrientationSplit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <queue>
#include <vector>

namespace sss {

namespace {

/// Fast O(1) separable box-mean using a 64-bit integral image.
std::vector<float> computeLocalMean(const ImageBuffer& gray, int32_t halfWin) {
    const int32_t w = gray.width;
    const int32_t h = gray.height;
    const int32_t stride = w + 1;
    std::vector<uint64_t> integ(static_cast<size_t>(stride) * static_cast<size_t>(h + 1), 0);

    for (int32_t y = 0; y < h; ++y) {
        uint64_t rowSum = 0;
        const uint8_t* src = gray.pixels.data() + static_cast<size_t>(y) * w;
        const size_t cur = static_cast<size_t>(y + 1) * stride;
        const size_t prev = static_cast<size_t>(y) * stride;
        for (int32_t x = 0; x < w; ++x) {
            rowSum += src[x];
            integ[cur + x + 1] = integ[prev + x + 1] + rowSum;
        }
    }

    std::vector<float> mean(static_cast<size_t>(w) * h, 0.0f);
    for (int32_t y = 0; y < h; ++y) {
        const int32_t y0 = std::max(0, y - halfWin);
        const int32_t y1 = std::min(h, y + halfWin + 1);
        const size_t r0 = static_cast<size_t>(y0) * stride;
        const size_t r1 = static_cast<size_t>(y1) * stride;
        float* dst = mean.data() + static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x) {
            const int32_t x0 = std::max(0, x - halfWin);
            const int32_t x1 = std::min(w, x + halfWin + 1);
            const uint64_t s = integ[r1 + x1] - integ[r0 + x1] - integ[r1 + x0] + integ[r0 + x0];
            const float area = static_cast<float>((x1 - x0) * (y1 - y0));
            dst[x] = static_cast<float>(s) / area;
        }
    }
    return mean;
}

std::vector<float> computeLocalInk(const ImageBuffer& gray, int32_t halfWin) {
    const auto mean = computeLocalMean(gray, halfWin);
    std::vector<float> ink(mean.size(), 0.0f);
    for (size_t i = 0; i < ink.size(); ++i) {
        const float d = mean[i] - static_cast<float>(gray.pixels[i]);
        ink[i] = d > 0.0f ? d : 0.0f;
    }
    return ink;
}

std::vector<float> smooth1D(const std::vector<float>& src, int radius) {
    if (src.empty() || radius <= 0) return src;
    const int n = static_cast<int>(src.size());
    std::vector<float> dst(src.size(), 0.0f);
    for (int i = 0; i < n; ++i) {
        const int a = std::max(0, i - radius);
        const int b = std::min(n - 1, i + radius);
        float sum = 0.0f;
        for (int j = a; j <= b; ++j) sum += src[static_cast<size_t>(j)];
        dst[static_cast<size_t>(i)] = sum / static_cast<float>(b - a + 1);
    }
    return dst;
}

float percentileValue(std::vector<float>& vals, float p) {
    if (vals.empty()) return 0.0f;
    const size_t idx = std::min(vals.size() - 1,
                                static_cast<size_t>(std::lround(p * static_cast<float>(vals.size() - 1))));
    std::nth_element(vals.begin(), vals.begin() + static_cast<ptrdiff_t>(idx), vals.end());
    return vals[idx];
}

float pixelLum(const uint8_t* px, int32_t channels) noexcept {
    if (channels < 3) return static_cast<float>(px[0]);
    return (54.0f * px[0] + 183.0f * px[1] + 19.0f * px[2]) / 256.0f;
}

bool isSkinPixel(const uint8_t* px, int32_t channels) noexcept {
    if (channels < 3) return false;
    const float r = px[0], g = px[1], b = px[2];
    const float lum = (54.0f * r + 183.0f * g + 19.0f * b) / 256.0f;
    return lum > 55.0f && lum < 235.0f && r > g + 12.0f && r > b + 22.0f;
}

float detectZeroInkSpine(const ImageBuffer& uprightSmall) {
    const int32_t w = uprightSmall.width;
    const int32_t h = uprightSmall.height;
    // Sharp high-pass window rejects smooth vertical book-spine shadows completely
    const int32_t halfWin = std::max(3, std::min(w, h) / 140);
    const auto ink = computeLocalInk(uprightSmall, halfWin);

    const int32_t xStart = std::clamp(static_cast<int32_t>(w * 0.43f), 4, w - 5);
    const int32_t xEnd = std::clamp(static_cast<int32_t>(w * 0.59f), xStart + 1, w - 4);
    const int32_t y0 = static_cast<int32_t>(h * 0.06f);
    const int32_t y1 = static_cast<int32_t>(h * 0.94f);
    const int32_t spanY = std::max(1, y1 - y0);

    const int32_t nCols = xEnd - xStart;
    std::vector<float> colInk(static_cast<size_t>(nCols), 0.0f);
    for (int32_t y = y0; y < y1; ++y) {
        const size_t rOff = static_cast<size_t>(y) * w;
        for (int32_t i = 0; i < nCols; ++i) {
            if (ink[rOff + static_cast<size_t>(xStart + i)] > 22.0f) {
                colInk[static_cast<size_t>(i)] += 1.0f;
            }
        }
    }
    for (float& v : colInk) v /= static_cast<float>(spanY);

    // Find best contiguous zero-ink corridor biased gently toward center 0.515
    const int minRun = std::max(4, w / 100);
    int bestR0 = -1, bestR1 = -1;
    float bestScore = -1e9f;
    for (int i = 0; i < nCols;) {
        if (colInk[static_cast<size_t>(i)] >= 0.0038f) { ++i; continue; }
        int j = i;
        while (j < nCols && colInk[static_cast<size_t>(j)] < 0.0038f) ++j;
        const int runLen = j - i;
        if (runLen >= minRun) {
            const float midNorm = static_cast<float>(xStart + (i + j) * 0.5f) / static_cast<float>(w);
            const float score = static_cast<float>(runLen) - std::fabs(midNorm - 0.515f) * static_cast<float>(w) * 0.45f;
            if (score > bestScore) {
                bestScore = score;
                bestR0 = i;
                bestR1 = j;
            }
        }
        i = j;
    }

    if (bestR0 >= 0) {
        const int pad = std::max(1, (bestR1 - bestR0) * 18 / 100);
        const int s0 = bestR0 + pad;
        const int s1 = std::max(s0 + 1, bestR1 - pad);
        const int32_t ly0 = static_cast<int32_t>(h * 0.15f);
        const int32_t ly1 = static_cast<int32_t>(h * 0.85f);
        std::vector<float> colLum(static_cast<size_t>(s1 - s0), 255.0f);
        std::vector<float> scratch;
        scratch.reserve(static_cast<size_t>(std::max(1, ly1 - ly0)));
        for (int c = s0; c < s1; ++c) {
            scratch.clear();
            const int32_t x = xStart + c;
            for (int32_t y = ly0; y < ly1; ++y) {
                scratch.push_back(static_cast<float>(uprightSmall.pixels[static_cast<size_t>(y) * w + x]));
            }
            colLum[static_cast<size_t>(c - s0)] = percentileValue(scratch, 0.65f);
        }
        if (colLum.size() >= 3) {
            const auto sm = smooth1D(colLum, std::max(1, static_cast<int>(colLum.size()) / 10));
            const auto it = std::min_element(sm.begin(), sm.end());
            const int rel = static_cast<int>(std::distance(sm.begin(), it));
            return std::clamp(static_cast<float>(xStart + s0 + rel) / static_cast<float>(w), 0.43f, 0.59f);
        }
        return std::clamp(static_cast<float>(xStart + (bestR0 + bestR1) * 0.5f) / static_cast<float>(w), 0.43f, 0.59f);
    }

    // Fallback: minimum smoothed column ink
    const auto smInk = smooth1D(colInk, std::max(2, w / 200));
    const auto it = std::min_element(smInk.begin(), smInk.end());
    const int bestIdx = static_cast<int>(std::distance(smInk.begin(), it));
    return std::clamp(static_cast<float>(xStart + bestIdx) / static_cast<float>(w), 0.43f, 0.59f);
}

std::vector<uint8_t> boxMorph(const std::vector<uint8_t>& src, int32_t w, int32_t h, int32_t radius, bool dilate) {
    // Separable horizontal then vertical morphological min/max (fast O(W*H*r))
    std::vector<uint8_t> tmp(src.size(), 0);
    std::vector<uint8_t> dst(src.size(), 0);
    for (int32_t y = 0; y < h; ++y) {
        const size_t rOff = static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x) {
            const int32_t x0 = std::max(0, x - radius);
            const int32_t x1 = std::min(w - 1, x + radius);
            uint8_t val = dilate ? 0 : 1;
            for (int32_t kx = x0; kx <= x1; ++kx) {
                const uint8_t p = src[rOff + kx];
                if (dilate ? (p > val) : (p < val)) {
                    val = p;
                    if (dilate ? (val == 1) : (val == 0)) break;
                }
            }
            tmp[rOff + x] = val;
        }
    }
    for (int32_t y = 0; y < h; ++y) {
        const int32_t y0 = std::max(0, y - radius);
        const int32_t y1 = std::min(h - 1, y + radius);
        for (int32_t x = 0; x < w; ++x) {
            uint8_t val = dilate ? 0 : 1;
            for (int32_t ky = y0; ky <= y1; ++ky) {
                const uint8_t p = tmp[static_cast<size_t>(ky) * w + x];
                if (dilate ? (p > val) : (p < val)) {
                    val = p;
                    if (dilate ? (val == 1) : (val == 0)) break;
                }
            }
            dst[static_cast<size_t>(y) * w + x] = val;
        }
    }
    return dst;
}

ImageBuffer trimAdjacentSliver(const ImageBuffer& upright) {
    const int32_t w = upright.width;
    const int32_t h = upright.height;
    const float scale = std::min(1.0f, 1000.0f / static_cast<float>(std::max(w, h)));
    const int32_t sw = std::max(64, static_cast<int32_t>(std::lround(w * scale)));
    const int32_t sh = std::max(64, static_cast<int32_t>(std::lround(h * scale)));
    const ImageBuffer smGray = upright.toGray8().resizeArea(sw, sh);
    const auto ink = computeLocalInk(smGray, std::max(6, std::min(sw, sh) / 70));

    std::vector<float> colInk(static_cast<size_t>(sw), 0.0f);
    const int32_t iy0 = static_cast<int32_t>(sh * 0.08f);
    const int32_t iy1 = static_cast<int32_t>(sh * 0.92f);
    for (int32_t y = iy0; y < iy1; ++y) {
        const size_t rOff = static_cast<size_t>(y) * sw;
        for (int32_t x = 0; x < sw; ++x) {
            if (ink[rOff + x] > 16.0f) colInk[static_cast<size_t>(x)] += 1.0f;
        }
    }
    const float iySpan = static_cast<float>(std::max(1, iy1 - iy0));
    for (float& v : colInk) v /= iySpan;

    std::vector<float> colLum(static_cast<size_t>(sw), 255.0f);
    const int32_t ly0 = static_cast<int32_t>(sh * 0.15f);
    const int32_t ly1 = static_cast<int32_t>(sh * 0.85f);
    std::vector<float> scratch;
    scratch.reserve(static_cast<size_t>(std::max(1, ly1 - ly0)));
    for (int32_t x = 0; x < sw; ++x) {
        scratch.clear();
        for (int32_t y = ly0; y < ly1; ++y) {
            scratch.push_back(static_cast<float>(smGray.pixels[static_cast<size_t>(y) * sw + x]));
        }
        colLum[static_cast<size_t>(x)] = percentileValue(scratch, 0.65f);
    }
    const auto lumSm = smooth1D(colLum, 3);

    int32_t xLeftCut = 0;
    int32_t xRightCut = sw;

    // Left edge check [0.03..0.14]
    {
        const int32_t a = static_cast<int32_t>(sw * 0.03f);
        const int32_t b = static_cast<int32_t>(sw * 0.14f);
        if (b - a >= 10) {
            const auto it = std::min_element(lumSm.begin() + a, lumSm.begin() + b);
            const int32_t gx = static_cast<int32_t>(std::distance(lumSm.begin(), it));
            const float lPeak = *std::max_element(lumSm.begin() + std::max(0, gx - 35),
                                                  lumSm.begin() + std::max(1, gx - 3));
            const float rPeak = *std::max_element(lumSm.begin() + std::min(sw - 1, gx + 3),
                                                  lumSm.begin() + std::min(sw, gx + 45));
            const float minInk = *std::min_element(colInk.begin() + std::max(0, gx - 12),
                                                   colInk.begin() + std::min(sw, gx + 13));
            if (lPeak > 140.0f && rPeak > 140.0f && (std::min(lPeak, rPeak) - lumSm[static_cast<size_t>(gx)]) > 9.0f &&
                minInk < 0.006f) {
                xLeftCut = std::min(gx + 2, static_cast<int32_t>(sw * 0.13f));
            }
        }
    }
    // Right edge check [0.86..0.97]
    {
        const int32_t a = static_cast<int32_t>(sw * 0.86f);
        const int32_t b = static_cast<int32_t>(sw * 0.97f);
        if (b - a >= 10) {
            const auto it = std::min_element(lumSm.begin() + a, lumSm.begin() + b);
            const int32_t gx = static_cast<int32_t>(std::distance(lumSm.begin(), it));
            const float lPeak = *std::max_element(lumSm.begin() + std::max(0, gx - 45),
                                                  lumSm.begin() + std::max(1, gx - 3));
            const float rPeak = *std::max_element(lumSm.begin() + std::min(sw - 1, gx + 3),
                                                  lumSm.begin() + std::min(sw, gx + 35));
            const float minInk = *std::min_element(colInk.begin() + std::max(0, gx - 12),
                                                   colInk.begin() + std::min(sw, gx + 13));
            if (lPeak > 140.0f && rPeak > 140.0f && (std::min(lPeak, rPeak) - lumSm[static_cast<size_t>(gx)]) > 9.0f &&
                minInk < 0.006f) {
                xRightCut = std::max(gx - 2, static_cast<int32_t>(sw * 0.87f));
            }
        }
    }

    if (xLeftCut > 0 || xRightCut < sw) {
        const int32_t fx0 = std::clamp(static_cast<int32_t>(std::lround(xLeftCut / scale)), 0, w - 1);
        const int32_t fx1 = std::clamp(static_cast<int32_t>(std::lround(xRightCut / scale)), fx0 + 1, w);
        if (fx1 - fx0 > static_cast<int32_t>(w * 0.70f)) {
            return upright.crop({fx0, 0, fx1 - fx0, h});
        }
    }
    return upright;
}

} // namespace

OrientationSplitResult detectOrientationAndSplit(const ImageBuffer& rawImage, DocumentProfile /*profile*/) {
    OrientationSplitResult res{};
    if (rawImage.empty()) return res;

    const ImageBuffer gray = rawImage.toGray8();
    const float scale = std::min(1.0f, 1200.0f / static_cast<float>(std::max(gray.width, gray.height)));
    const int32_t sw = std::max(64, static_cast<int32_t>(std::lround(gray.width * scale)));
    const int32_t sh = std::max(64, static_cast<int32_t>(std::lround(gray.height * scale)));
    const ImageBuffer small = gray.resizeArea(sw, sh);

    const int32_t halfWin = std::max(8, std::min(sw, sh) / 40);
    const auto ink = computeLocalInk(small, halfWin);

    const int32_t x0 = static_cast<int32_t>(sw * 0.15f);
    const int32_t x1 = static_cast<int32_t>(sw * 0.85f);
    const int32_t y0 = static_cast<int32_t>(sh * 0.15f);
    const int32_t y1 = static_cast<int32_t>(sh * 0.85f);
    const int32_t rw = std::max(1, x1 - x0);
    const int32_t rh = std::max(1, y1 - y0);

    std::vector<double> rowMean(static_cast<size_t>(rh), 0.0);
    std::vector<double> colMean(static_cast<size_t>(rw), 0.0);
    for (int32_t y = y0; y < y1; ++y) {
        const size_t rOff = static_cast<size_t>(y) * sw;
        for (int32_t x = x0; x < x1; ++x) {
            const double v = ink[rOff + x];
            rowMean[static_cast<size_t>(y - y0)] += v;
            colMean[static_cast<size_t>(x - x0)] += v;
        }
    }
    for (double& v : rowMean) v /= static_cast<double>(rw);
    for (double& v : colMean) v /= static_cast<double>(rh);

    auto variance = [](const std::vector<double>& a) -> double {
        if (a.empty()) return 0.0;
        double s = 0.0;
        for (double v : a) s += v;
        const double m = s / static_cast<double>(a.size());
        double sq = 0.0;
        for (double v : a) { const double d = v - m; sq += d * d; }
        return sq / static_cast<double>(a.size());
    };
    const double varHoriz = variance(rowMean);
    const double varVert = variance(colMean);

    // Directional contiguous run energy (threshold ink > 16.0)
    const int32_t minRunH = std::max(18, rw / 18);
    const int32_t minRunV = std::max(18, rh / 18);
    double eHoriz = 0.0;
    double eVert = 0.0;
    for (int32_t y = y0; y < y1; ++y) {
        const size_t rOff = static_cast<size_t>(y) * sw;
        int32_t run = 0;
        for (int32_t x = x0; x <= x1; ++x) {
            const bool on = (x < x1) && (ink[rOff + x] > 16.0f);
            if (on) {
                ++run;
            } else {
                if (run >= minRunH) eHoriz += static_cast<double>(run);
                run = 0;
            }
        }
    }
    for (int32_t x = x0; x < x1; ++x) {
        int32_t run = 0;
        for (int32_t y = y0; y <= y1; ++y) {
            const bool on = (y < y1) && (ink[static_cast<size_t>(y) * sw + x] > 16.0f);
            if (on) {
                ++run;
            } else {
                if (run >= minRunV) eVert += static_cast<double>(run);
                run = 0;
            }
        }
    }

    const double horizScore =
        0.55 * (varHoriz / (varHoriz + varVert + 1e-6)) +
        0.45 * (eHoriz / (eHoriz + eVert + 1e-6));

    if (rawImage.height > rawImage.width) {
        res.rotation_cw = (horizScore >= 0.38) ? 0 : 90;
    } else {
        res.rotation_cw = (horizScore >= 0.50) ? 0 : 90;
    }
    res.confidence = static_cast<float>(std::clamp(std::fabs(horizScore - 0.5) * 2.0 + 0.5, 0.55, 1.0));

    const ImageBuffer upright = (res.rotation_cw == 0) ? small : small.rotateCw(res.rotation_cw);
    if (static_cast<double>(upright.width) > static_cast<double>(upright.height) * 1.08) {
        const auto upInk = computeLocalInk(upright, std::max(8, std::min(upright.width, upright.height) / 40));
        auto halfMeanInk = [&](float fx0, float fx1) -> float {
            const int32_t hx0 = static_cast<int32_t>(upright.width * fx0);
            const int32_t hx1 = static_cast<int32_t>(upright.width * fx1);
            const int32_t hy0 = static_cast<int32_t>(upright.height * 0.08f);
            const int32_t hy1 = static_cast<int32_t>(upright.height * 0.92f);
            size_t hits = 0;
            size_t total = 0;
            for (int32_t y = hy0; y < hy1; ++y) {
                const size_t rOff = static_cast<size_t>(y) * upright.width;
                for (int32_t x = hx0; x < hx1; ++x) {
                    if (upInk[rOff + x] > 16.0f) ++hits;
                    ++total;
                }
            }
            return total > 0 ? static_cast<float>(hits) / static_cast<float>(total) : 0.0f;
        };
        if (halfMeanInk(0.08f, 0.43f) > 0.012f && halfMeanInk(0.57f, 0.92f) > 0.012f) {
            res.is_spread = true;
            res.spine_x_norm = detectZeroInkSpine(upright);
        }
    }
    return res;
}

std::pair<ImageBuffer, ImageBuffer> splitSpread(const ImageBuffer& uprightImage, float spineXNorm) {
    if (uprightImage.empty()) return {};
    const float clamped = std::clamp(spineXNorm, 0.25f, 0.75f);
    const int32_t splitX = std::clamp(static_cast<int32_t>(std::lround(uprightImage.width * clamped)),
                                      1, uprightImage.width - 1);
    ImageBuffer left = uprightImage.crop({0, 0, splitX, uprightImage.height});
    ImageBuffer right = uprightImage.crop({splitX, 0, uprightImage.width - splitX, uprightImage.height});
    return {std::move(left), std::move(right)};
}

ImageBuffer trimAndCleanUprightPaper(const ImageBuffer& upright, bool isFromSpread) {
    if (upright.empty() || upright.width < 64 || upright.height < 64) return upright;

    // 1. Fast clean-digital bypass (preserves synthetic tests & digital PDFs verbatim!)
    {
        const int32_t bw = std::max(2, upright.width / 50);
        const int32_t bh = std::max(2, upright.height / 50);
        const int32_t step = std::max(1, std::min(upright.width, upright.height) / 160);
        std::vector<float> borderLums;
        borderLums.reserve(4000);
        size_t skinHits = 0, totalSamples = 0;
        auto sample = [&](int32_t x, int32_t y) {
            const uint8_t* px = upright.pixels.data() + (static_cast<size_t>(y) * upright.width + x) * upright.channels;
            borderLums.push_back(pixelLum(px, upright.channels));
            if (isSkinPixel(px, upright.channels)) ++skinHits;
            ++totalSamples;
        };
        for (int32_t x = 0; x < upright.width; x += step) {
            for (int32_t y = 0; y < bh; y += step) sample(x, y);
            for (int32_t y = upright.height - bh; y < upright.height; y += step) sample(x, y);
        }
        for (int32_t y = bh; y < upright.height - bh; y += step) {
            for (int32_t x = 0; x < bw; x += step) sample(x, y);
            for (int32_t x = upright.width - bw; x < upright.width; x += step) sample(x, y);
        }
        const float medBorderLum = percentileValue(borderLums, 0.50f);
        const float skinFrac = totalSamples > 0 ? static_cast<float>(skinHits) / static_cast<float>(totalSamples) : 0.0f;
        if (medBorderLum >= 195.0f && skinFrac < 0.005f) {
            return upright;
        }
    }

    ImageBuffer cur = isFromSpread ? upright : trimAdjacentSliver(upright);
    if (cur.empty()) return upright;

    // 2. Paper-sheet mask (removes dark couch/table & black hardcover borders)
    {
        const float scale = std::min(1.0f, 1000.0f / static_cast<float>(std::max(cur.width, cur.height)));
        const int32_t sw = std::max(64, static_cast<int32_t>(std::lround(cur.width * scale)));
        const int32_t sh = std::max(64, static_cast<int32_t>(std::lround(cur.height * scale)));
        const ImageBuffer small = cur.resizeArea(sw, sh);

        std::vector<uint8_t> paper(static_cast<size_t>(sw) * sh, 0);
        for (size_t i = 0; i < paper.size(); ++i) {
            const uint8_t* px = small.pixels.data() + i * small.channels;
            const float lum = pixelLum(px, small.channels);
            bool neutral = true;
            if (small.channels >= 3) {
                const uint8_t mn = std::min({px[0], px[1], px[2]});
                const uint8_t mx = std::max({px[0], px[1], px[2]});
                neutral = (mx - mn) < 48;
            }
            if (lum > 104.0f && neutral) paper[i] = 1;
        }

        // 5x5 open then 5x5 close
        paper = boxMorph(paper, sw, sh, 2, false);
        paper = boxMorph(paper, sw, sh, 2, true);
        paper = boxMorph(paper, sw, sh, 2, true);
        paper = boxMorph(paper, sw, sh, 2, false);

        // Largest 8-connected component
        std::vector<int32_t> label(paper.size(), 0);
        int32_t bestLbl = 0;
        size_t bestArea = 0;
        int32_t curLbl = 0;
        std::vector<int32_t> stack;
        stack.reserve(paper.size() / 4);
        for (size_t i = 0; i < paper.size(); ++i) {
            if (!paper[i] || label[i] != 0) continue;
            ++curLbl;
            size_t area = 0;
            label[i] = curLbl;
            stack.push_back(static_cast<int32_t>(i));
            while (!stack.empty()) {
                const int32_t idx = stack.back();
                stack.pop_back();
                ++area;
                const int32_t cx = idx % sw;
                const int32_t cy = idx / sw;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int32_t ny = cy + dy;
                    if (ny < 0 || ny >= sh) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int32_t nx = cx + dx;
                        if (nx < 0 || nx >= sw) continue;
                        const size_t ni = static_cast<size_t>(ny) * sw + nx;
                        if (paper[ni] && label[ni] == 0) {
                            label[ni] = curLbl;
                            stack.push_back(static_cast<int32_t>(ni));
                        }
                    }
                }
            }
            if (area > bestArea) {
                bestArea = area;
                bestLbl = curLbl;
            }
        }

        if (bestLbl > 0 && bestArea >= paper.size() / 5) {
            // Fill internal holes via 1px-padded exterior flood fill
            const int32_t pw = sw + 2;
            const int32_t ph = sh + 2;
            std::vector<uint8_t> exterior(static_cast<size_t>(pw) * ph, 0);
            std::vector<int32_t> q;
            q.reserve(static_cast<size_t>(pw) * ph / 4);
            exterior[0] = 1;
            q.push_back(0);
            while (!q.empty()) {
                const int32_t idx = q.back();
                q.pop_back();
                const int32_t cx = idx % pw;
                const int32_t cy = idx / pw;
                static constexpr int kDx[4] = {-1, 1, 0, 0};
                static constexpr int kDy[4] = {0, 0, -1, 1};
                for (int d = 0; d < 4; ++d) {
                    const int32_t nx = cx + kDx[d];
                    const int32_t ny = cy + kDy[d];
                    if (nx < 0 || nx >= pw || ny < 0 || ny >= ph) continue;
                    const size_t pi = static_cast<size_t>(ny) * pw + nx;
                    if (exterior[pi]) continue;
                    const bool insideOrig = (nx >= 1 && nx <= sw && ny >= 1 && ny <= sh);
                    if (insideOrig && label[static_cast<size_t>(ny - 1) * sw + (nx - 1)] == bestLbl) continue;
                    exterior[pi] = 1;
                    q.push_back(static_cast<int32_t>(pi));
                }
            }

            std::vector<uint8_t> filled(paper.size(), 0);
            for (int32_t y = 0; y < sh; ++y) {
                for (int32_t x = 0; x < sw; ++x) {
                    if (!exterior[static_cast<size_t>(y + 1) * pw + (x + 1)]) {
                        filled[static_cast<size_t>(y) * sw + x] = 1;
                    }
                }
            }
            // Erode by 2 px to shave residual dark cover fringes
            filled = boxMorph(filled, sw, sh, 2, false);

            // Paint exterior pixels on full-res image with sentinel white 255 so illumination estimation ignores them
            for (int32_t y = 0; y < cur.height; ++y) {
                const int32_t my = std::clamp(static_cast<int32_t>(static_cast<int64_t>(y) * sh / cur.height), 0, sh - 1);
                uint8_t* row = cur.pixels.data() + static_cast<size_t>(y) * cur.width * cur.channels;
                for (int32_t x = 0; x < cur.width; ++x) {
                    const int32_t mx = std::clamp(static_cast<int32_t>(static_cast<int64_t>(x) * sw / cur.width), 0, sw - 1);
                    if (!filled[static_cast<size_t>(my) * sw + mx]) {
                        uint8_t* px = row + static_cast<size_t>(x) * cur.channels;
                        for (int c = 0; c < cur.channels; ++c) px[c] = 255;
                    }
                }
            }

            // Crop to col/row coverage > 0.35
            int32_t minX = sw, maxX = -1, minY = sh, maxY = -1;
            for (int32_t x = 0; x < sw; ++x) {
                int32_t cnt = 0;
                for (int32_t y = 0; y < sh; ++y) cnt += filled[static_cast<size_t>(y) * sw + x];
                if (static_cast<float>(cnt) / sh > 0.35f) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                }
            }
            for (int32_t y = 0; y < sh; ++y) {
                int32_t cnt = 0;
                for (int32_t x = 0; x < sw; ++x) cnt += filled[static_cast<size_t>(y) * sw + x];
                if (static_cast<float>(cnt) / sw > 0.35f) {
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
            }
            if (maxX > minX && maxY > minY) {
                const int32_t cx0 = std::clamp(static_cast<int32_t>(std::lround(minX / scale)), 0, cur.width - 1);
                const int32_t cx1 = std::clamp(static_cast<int32_t>(std::lround((maxX + 1) / scale)), cx0 + 1, cur.width);
                const int32_t cy0 = std::clamp(static_cast<int32_t>(std::lround(minY / scale)), 0, cur.height - 1);
                const int32_t cy1 = std::clamp(static_cast<int32_t>(std::lround((maxY + 1) / scale)), cy0 + 1, cur.height);
                if (static_cast<int64_t>(cx1 - cx0) * (cy1 - cy0) >= static_cast<int64_t>(cur.width) * cur.height * 45 / 100) {
                    cur = cur.crop({cx0, cy0, cx1 - cx0, cy1 - cy0});
                }
            }
        }
    }

    // 3. Border finger / thumb wipe (RGB images only)
    if (cur.channels >= 3 && cur.width >= 64 && cur.height >= 64) {
        const float scale = std::min(1.0f, 1000.0f / static_cast<float>(std::max(cur.width, cur.height)));
        const int32_t sw = std::max(64, static_cast<int32_t>(std::lround(cur.width * scale)));
        const int32_t sh = std::max(64, static_cast<int32_t>(std::lround(cur.height * scale)));
        const ImageBuffer small = cur.resizeArea(sw, sh);

        std::vector<uint8_t> skin(static_cast<size_t>(sw) * sh, 0);
        for (size_t i = 0; i < skin.size(); ++i) {
            if (isSkinPixel(small.pixels.data() + i * small.channels, small.channels)) skin[i] = 1;
        }
        skin = boxMorph(skin, sw, sh, 5, true);

        std::vector<uint8_t> vis(skin.size(), 0);
        std::vector<uint8_t> wipe(skin.size(), 0);
        std::vector<int32_t> comp;
        const int32_t bandX = static_cast<int32_t>(sw * 0.17f);
        const int32_t bandY = static_cast<int32_t>(sh * 0.13f);
        bool anyWipe = false;

        for (int32_t y = 0; y < sh; ++y) {
            for (int32_t x = 0; x < sw; ++x) {
                const size_t si = static_cast<size_t>(y) * sw + x;
                if (!skin[si] || vis[si]) continue;
                comp.clear();
                bool touches = false;
                vis[si] = 1;
                comp.push_back(static_cast<int32_t>(si));
                size_t head = 0;
                while (head < comp.size()) {
                    const int32_t idx = comp[head++];
                    const int32_t cx = idx % sw;
                    const int32_t cy = idx / sw;
                    if (cx < 3 || cx >= sw - 3 || cy < 3 || cy >= sh - 3) touches = true;
                    for (int dy = -1; dy <= 1; ++dy) {
                        const int32_t ny = cy + dy;
                        if (ny < 0 || ny >= sh) continue;
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int32_t nx = cx + dx;
                            if (nx < 0 || nx >= sw) continue;
                            const size_t ni = static_cast<size_t>(ny) * sw + nx;
                            if (skin[ni] && !vis[ni]) {
                                vis[ni] = 1;
                                comp.push_back(static_cast<int32_t>(ni));
                            }
                        }
                    }
                }
                if (touches && comp.size() >= 100) {
                    for (int32_t idx : comp) {
                        const int32_t cx = idx % sw;
                        const int32_t cy = idx / sw;
                        if (cx < bandX || cx >= sw - bandX || cy < bandY || cy >= sh - bandY) {
                            wipe[static_cast<size_t>(idx)] = 1;
                            anyWipe = true;
                        }
                    }
                }
            }
        }
        if (anyWipe) {
            for (int32_t y = 0; y < cur.height; ++y) {
                const int32_t my = std::clamp(static_cast<int32_t>(static_cast<int64_t>(y) * sh / cur.height), 0, sh - 1);
                uint8_t* row = cur.pixels.data() + static_cast<size_t>(y) * cur.width * cur.channels;
                for (int32_t x = 0; x < cur.width; ++x) {
                    const int32_t mx = std::clamp(static_cast<int32_t>(static_cast<int64_t>(x) * sw / cur.width), 0, sw - 1);
                    if (wipe[static_cast<size_t>(my) * sw + mx]) {
                        uint8_t* px = row + static_cast<size_t>(x) * cur.channels;
                        for (int c = 0; c < cur.channels; ++c) px[c] = 255;
                    }
                }
            }
        }
    }

    return cur;
}

} // namespace sss
