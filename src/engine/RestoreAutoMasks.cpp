#include "engine/RestoreAutoMasks.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <thread>
#include <vector>

namespace sss {

namespace {

ImageBuffer normalizeIllumination(const ImageBuffer& gray, float intensity) {
    const int32_t w = gray.width;
    const int32_t h = gray.height;

    const int32_t bgW = std::max(24, w / 8);
    const int32_t bgH = std::max(24, h / 8);
    ImageBuffer bg = ImageBuffer::makeGray8(bgW, bgH, 255, gray.dpi);
    std::vector<uint8_t> valid(static_cast<size_t>(bgW) * bgH, 0);
    size_t validCount = 0;

    // Average only real paper/ink pixels (< 254) per cell so pure-white margins & wiped borders never bias estimation
    for (int32_t by = 0; by < bgH; ++by) {
        const int32_t y0 = static_cast<int32_t>(static_cast<int64_t>(by) * h / bgH);
        const int32_t y1 = std::max(y0 + 1, static_cast<int32_t>(static_cast<int64_t>(by + 1) * h / bgH));
        for (int32_t bx = 0; bx < bgW; ++bx) {
            const int32_t x0 = static_cast<int32_t>(static_cast<int64_t>(bx) * w / bgW);
            const int32_t x1 = std::max(x0 + 1, static_cast<int32_t>(static_cast<int64_t>(bx + 1) * w / bgW));
            uint64_t sum = 0;
            uint32_t cnt = 0;
            for (int32_t y = y0; y < std::min(h, y1); ++y) {
                const uint8_t* row = gray.pixels.data() + static_cast<size_t>(y) * w;
                for (int32_t x = x0; x < std::min(w, x1); ++x) {
                    const uint8_t px = row[x];
                    if (px < 254) {
                        sum += px;
                        ++cnt;
                    }
                }
            }
            const size_t cell = static_cast<size_t>(by) * bgW + bx;
            if (cnt > 0) {
                bg.pixels[cell] = static_cast<uint8_t>(sum / cnt);
                valid[cell] = 1;
                ++validCount;
            }
        }
    }
    if (validCount == 0) {
        return ImageBuffer::makeGray8(w, h, 255, gray.dpi);
    }

    // Grayscale morphological max-dilation over valid cells only
    constexpr int kR = 5;
    std::vector<uint8_t> tmp(bg.pixels.size(), 0);
    for (int32_t y = 0; y < bgH; ++y) {
        for (int32_t x = 0; x < bgW; ++x) {
            const size_t cell = static_cast<size_t>(y) * bgW + x;
            if (!valid[cell]) continue;
            uint8_t m = 0;
            for (int dy = -kR; dy <= kR; ++dy) {
                const int32_t sy = std::clamp(y + dy, 0, bgH - 1);
                for (int dx = -kR; dx <= kR; ++dx) {
                    const int32_t sx = std::clamp(x + dx, 0, bgW - 1);
                    const size_t ni = static_cast<size_t>(sy) * bgW + sx;
                    if (valid[ni]) m = std::max(m, bg.pixels[ni]);
                }
            }
            tmp[cell] = std::max<uint8_t>(m, 45);
        }
    }

    // Propagate boundary illumination smoothly into synthetic white (valid == 0) cells via multi-ring relaxation
    size_t remaining = valid.size() - validCount;
    const int maxIters = bgW + bgH;
    std::vector<uint8_t> nextValid = valid;
    for (int iter = 0; iter < maxIters && remaining > 0; ++iter) {
        size_t filledThisPass = 0;
        for (int32_t y = 0; y < bgH; ++y) {
            for (int32_t x = 0; x < bgW; ++x) {
                const size_t cell = static_cast<size_t>(y) * bgW + x;
                if (valid[cell]) continue;
                uint32_t sum = 0;
                uint32_t cnt = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int32_t sy = y + dy;
                    if (sy < 0 || sy >= bgH) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int32_t sx = x + dx;
                        if (sx < 0 || sx >= bgW) continue;
                        const size_t ni = static_cast<size_t>(sy) * bgW + sx;
                        if (valid[ni]) {
                            sum += tmp[ni];
                            ++cnt;
                        }
                    }
                }
                if (cnt > 0) {
                    tmp[cell] = static_cast<uint8_t>(sum / cnt);
                    nextValid[cell] = 1;
                    ++filledThisPass;
                }
            }
        }
        if (filledThisPass == 0) break;
        valid = nextValid;
        remaining -= filledThisPass;
    }

    // Separable box blur (2 passes approximates Gaussian cleanly)
    std::vector<uint8_t> blur1(tmp.size(), 0);
    std::vector<uint8_t> blur2(tmp.size(), 0);
    constexpr int kB = 4;
    for (int32_t y = 0; y < bgH; ++y) {
        for (int32_t x = 0; x < bgW; ++x) {
            int sum = 0, cnt = 0;
            for (int dx = -kB; dx <= kB; ++dx) {
                const int32_t sx = std::clamp(x + dx, 0, bgW - 1);
                sum += tmp[static_cast<size_t>(y) * bgW + sx];
                ++cnt;
            }
            blur1[static_cast<size_t>(y) * bgW + x] = static_cast<uint8_t>(sum / cnt);
        }
    }
    for (int32_t y = 0; y < bgH; ++y) {
        for (int32_t x = 0; x < bgW; ++x) {
            int sum = 0, cnt = 0;
            for (int dy = -kB; dy <= kB; ++dy) {
                const int32_t sy = std::clamp(y + dy, 0, bgH - 1);
                sum += blur1[static_cast<size_t>(sy) * bgW + x];
                ++cnt;
            }
            blur2[static_cast<size_t>(y) * bgW + x] = static_cast<uint8_t>(std::max(45, sum / cnt));
        }
    }
    bg.pixels = std::move(blur2);
    const ImageBuffer bgFull = bg.resizeArea(w, h);

    // Anti-bleed-through levels curve: white point scales softly with intensity
    const float t = std::clamp(intensity, 0.0f, 1.0f);
    const float blackPt = 42.0f + 24.0f * t;   // 42..66
    const float whitePt = 236.0f - 26.0f * t;  // 236..210
    const float gamma = 1.65f + 0.55f * t;     // > 1.0 darkens thin staff lines while lifting faint bleed

    ImageBuffer out = ImageBuffer::makeGray8(w, h, 255, gray.dpi);
    const float invSpan = 1.0f / std::max(10.0f, whitePt - blackPt);
    auto processNormRows = [&](int32_t y0, int32_t y1) {
        for (int32_t y = y0; y < y1; ++y) {
            const size_t off = static_cast<size_t>(y) * w;
            for (int32_t x = 0; x < w; ++x) {
                const size_t i = off + x;
                if (gray.pixels[i] >= 254) {
                    out.pixels[i] = 255;
                    continue;
                }
                const float raw = static_cast<float>(gray.pixels[i]);
                const float bgv = std::max(30.0f, static_cast<float>(bgFull.pixels[i]));
                const float div = std::clamp((raw / bgv) * 255.0f, 0.0f, 255.0f);
                const float lv = std::clamp((div - blackPt) * invSpan, 0.0f, 1.0f);
                const float curved = std::pow(lv, gamma) * 255.0f;
                out.pixels[i] = static_cast<uint8_t>(std::clamp(std::lround(curved), 0L, 255L));
            }
        }
    };
    const unsigned hwNorm = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (hwNorm > 1 && h >= 256) {
        std::vector<std::thread> workers;
        const int32_t chunk = (h + static_cast<int32_t>(hwNorm) - 1) / static_cast<int32_t>(hwNorm);
        for (unsigned t = 0; t < hwNorm; ++t) {
            const int32_t ry0 = static_cast<int32_t>(t) * chunk;
            const int32_t ry1 = std::min(h, ry0 + chunk);
            if (ry0 < ry1) workers.emplace_back(processNormRows, ry0, ry1);
        }
        for (auto& th : workers) th.join();
    } else {
        processNormRows(0, h);
    }
    return out;
}

ImageBuffer binarizeIntegral(const ImageBuffer& gray, BwAlgorithm algo, int32_t dpi, float intensity) {
    const int32_t w = gray.width;
    const int32_t h = gray.height;
    const int32_t stride = w + 1;
    std::vector<double> sum(static_cast<size_t>(w + 1) * (h + 1), 0.0);
    std::vector<double> sumSq(static_cast<size_t>(w + 1) * (h + 1), 0.0);

    uint8_t minGray = 255;
    for (int32_t y = 0; y < h; ++y) {
        double rSum = 0.0, rSq = 0.0;
        const uint8_t* row = gray.pixels.data() + static_cast<size_t>(y) * w;
        const size_t curOff = static_cast<size_t>(y + 1) * stride;
        const size_t prevOff = static_cast<size_t>(y) * stride;
        for (int32_t x = 0; x < w; ++x) {
            const double v = row[x];
            if (row[x] < minGray) minGray = row[x];
            rSum += v;
            rSq += v * v;
            sum[curOff + x + 1] = sum[prevOff + x + 1] + rSum;
            sumSq[curOff + x + 1] = sumSq[prevOff + x + 1] + rSq;
        }
    }

    const int32_t win = std::clamp(((dpi / 6) | 1), 21, 91);
    const int32_t half = win / 2;

    double maxStd = 1.0;
    if (algo == BwAlgorithm::WolfJolion) {
        for (int32_t y = 0; y < h; y += 2) {
            const int32_t y0 = std::max(0, y - half);
            const int32_t y1 = std::min(h, y + half + 1);
            for (int32_t x = 0; x < w; x += 2) {
                const int32_t x0 = std::max(0, x - half);
                const int32_t x1 = std::min(w, x + half + 1);
                const double area = static_cast<double>((x1 - x0) * (y1 - y0));
                const double s = sum[static_cast<size_t>(y1) * stride + x1] -
                                 sum[static_cast<size_t>(y0) * stride + x1] -
                                 sum[static_cast<size_t>(y1) * stride + x0] +
                                 sum[static_cast<size_t>(y0) * stride + x0];
                const double sq = sumSq[static_cast<size_t>(y1) * stride + x1] -
                                  sumSq[static_cast<size_t>(y0) * stride + x1] -
                                  sumSq[static_cast<size_t>(y1) * stride + x0] +
                                  sumSq[static_cast<size_t>(y0) * stride + x0];
                const double mean = s / area;
                const double var = std::max(0.0, sq / area - mean * mean);
                maxStd = std::max(maxStd, std::sqrt(var));
            }
        }
    }

    const double kSauvola = 0.22 + 0.16 * (1.0 - std::clamp(intensity, 0.0f, 1.0f));
    const double kWolf = 0.35 + 0.18 * (1.0 - std::clamp(intensity, 0.0f, 1.0f));

    ImageBuffer out = ImageBuffer::makeGray8(w, h, 255, gray.dpi);
    auto processBinRows = [&](int32_t y0, int32_t y1) {
        for (int32_t y = y0; y < y1; ++y) {
            const int32_t ry0 = std::max(0, y - half);
            const int32_t ry1 = std::min(h, y + half + 1);
            const uint8_t* src = gray.pixels.data() + static_cast<size_t>(y) * w;
            uint8_t* dst = out.pixels.data() + static_cast<size_t>(y) * w;
            for (int32_t x = 0; x < w; ++x) {
                const int32_t x0 = std::max(0, x - half);
                const int32_t x1 = std::min(w, x + half + 1);
                const double area = static_cast<double>((x1 - x0) * (ry1 - ry0));
                const double s = sum[static_cast<size_t>(ry1) * stride + x1] -
                                 sum[static_cast<size_t>(ry0) * stride + x1] -
                                 sum[static_cast<size_t>(ry1) * stride + x0] +
                                 sum[static_cast<size_t>(ry0) * stride + x0];
                const double sq = sumSq[static_cast<size_t>(ry1) * stride + x1] -
                                  sumSq[static_cast<size_t>(ry0) * stride + x1] -
                                  sumSq[static_cast<size_t>(ry1) * stride + x0] +
                                  sumSq[static_cast<size_t>(ry0) * stride + x0];
                const double mean = s / area;
                const double stdv = std::sqrt(std::max(0.0, sq / area - mean * mean));
                double thresh = 0.0;
                if (algo == BwAlgorithm::Sauvola) {
                    thresh = mean * (1.0 + kSauvola * (stdv / 128.0 - 1.0));
                } else {
                    thresh = mean - kWolf * (1.0 - stdv / maxStd) * (mean - static_cast<double>(minGray));
                }
                dst[x] = (static_cast<double>(src[x]) < thresh && src[x] < 228) ? 0 : 255;
            }
        }
    };
    const unsigned hwBin = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (hwBin > 1 && h >= 256) {
        std::vector<std::thread> workers;
        const int32_t chunk = (h + static_cast<int32_t>(hwBin) - 1) / static_cast<int32_t>(hwBin);
        for (unsigned t = 0; t < hwBin; ++t) {
            const int32_t ry0 = static_cast<int32_t>(t) * chunk;
            const int32_t ry1 = std::min(h, ry0 + chunk);
            if (ry0 < ry1) workers.emplace_back(processBinRows, ry0, ry1);
        }
        for (auto& th : workers) th.join();
    } else {
        processBinRows(0, h);
    }
    return out;
}

/// Detects large closed rectangular curiosity/illustration frames to preserve in grayscale during Mixed mode.
std::vector<RectI> detectFramedBoxes(const ImageBuffer& norm) {
    std::vector<RectI> boxes;
    const int32_t w = norm.width;
    const int32_t h = norm.height;
    const int32_t minW = static_cast<int32_t>(w * 0.45f);
    const int32_t minH = static_cast<int32_t>(h * 0.08f);

    std::vector<int32_t> hLineYs;
    for (int32_t y = 8; y < h - 8; ++y) {
        const uint8_t* row = norm.pixels.data() + static_cast<size_t>(y) * w;
        int dark = 0;
        for (int32_t x = 0; x < w; ++x) if (row[x] < 160) ++dark;
        if (dark >= minW) hLineYs.push_back(y);
    }
    // Check pairs of strong horizontal lines connected by vertical borders at left & right
    for (size_t i = 0; i < hLineYs.size(); ++i) {
        const int32_t y0 = hLineYs[i];
        if (i > 0 && y0 - hLineYs[i - 1] <= 4) continue;
        for (size_t j = hLineYs.size(); j-- > i + 1;) {
            const int32_t y1 = hLineYs[j];
            if (y1 - y0 < minH || y1 - y0 > h * 0.55f) continue;
            // Find outer dark columns on y0
            int lx = -1, rx = -1;
            const uint8_t* r0 = norm.pixels.data() + static_cast<size_t>(y0) * w;
            for (int32_t x = 0; x < w; ++x) {
                if (r0[x] < 160) {
                    if (lx < 0) lx = x;
                    rx = x;
                }
            }
            if (lx < 0 || rx - lx < minW) continue;
            int vHitsL = 0, vHitsR = 0;
            for (int32_t y = y0; y <= y1; ++y) {
                const uint8_t* r = norm.pixels.data() + static_cast<size_t>(y) * w;
                bool hitL = false, hitR = false;
                for (int dx = -4; dx <= 4; ++dx) {
                    if (r[std::clamp(lx + dx, 0, w - 1)] < 170) hitL = true;
                    if (r[std::clamp(rx + dx, 0, w - 1)] < 170) hitR = true;
                }
                if (hitL) ++vHitsL;
                if (hitR) ++vHitsR;
            }
            const float span = static_cast<float>(y1 - y0 + 1);
            if (vHitsL / span > 0.72f && vHitsR / span > 0.72f) {
                boxes.push_back({lx, y0, rx - lx + 1, y1 - y0 + 1});
                break;
            }
        }
    }
    return boxes;
}

/// Removes border-touching blobs & thin outer spine slivers while protecting header/footer text & page numbers.
void applyAutoMarginClean(ImageBuffer& img) {
    const int32_t w = img.width;
    const int32_t h = img.height;

    // Locate active content bounding box (pixels < 250) so margin cleaning still works inside padded white borders
    int32_t actX0 = w, actX1 = -1, actY0 = h, actY1 = -1;
    for (int32_t y = 0; y < h; ++y) {
        const uint8_t* row = img.pixels.data() + static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x) {
            if (row[x] < 250) {
                if (x < actX0) actX0 = x;
                if (x > actX1) actX1 = x;
                if (y < actY0) actY0 = y;
                if (y > actY1) actY1 = y;
            }
        }
    }
    if (actX0 > actX1 || actY0 > actY1) return;

    const int32_t edgeBand = std::max(4, std::min(12, w / 260));
    const int32_t maxSliverW = std::max(10, static_cast<int32_t>(w * 0.032f));

    std::vector<uint8_t> visited(static_cast<size_t>(w) * h, 0);
    std::queue<int32_t> q;

    auto tryFlood = [&](int32_t sx, int32_t sy) {
        const size_t sIdx = static_cast<size_t>(sy) * w + sx;
        if (visited[sIdx] || img.pixels[sIdx] >= 232) return;
        std::vector<int32_t> comp;
        int32_t minX = sx, maxX = sx, minY = sy, maxY = sy;
        visited[sIdx] = 1;
        q.push(static_cast<int32_t>(sIdx));
        while (!q.empty()) {
            const int32_t cur = q.front();
            q.pop();
            comp.push_back(cur);
            const int32_t cx = cur % w;
            const int32_t cy = cur / w;
            minX = std::min(minX, cx); maxX = std::max(maxX, cx);
            minY = std::min(minY, cy); maxY = std::max(maxY, cy);
            if (comp.size() > 60000) {
                while (!q.empty()) q.pop();
                return; // Large real content block touching edge -> abort safely
            }
            for (int dy = -1; dy <= 1; ++dy) {
                const int32_t ny = cy + dy;
                if (ny < 0 || ny >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    const int32_t nx = cx + dx;
                    if (nx < 0 || nx >= w) continue;
                    const size_t nIdx = static_cast<size_t>(ny) * w + nx;
                    if (!visited[nIdx] && img.pixels[nIdx] < 232) {
                        visited[nIdx] = 1;
                        q.push(static_cast<int32_t>(nIdx));
                    }
                }
            }
        }
        const int32_t cw = maxX - minX + 1;
        const int32_t ch = maxY - minY + 1;
        const bool touchesOuterBorder = (minX < actX0 + edgeBand || maxX > actX1 - edgeBand ||
                                         minY < actY0 + edgeBand || maxY > actY1 - edgeBand);
        const bool isThinEdgeSliver = (maxX < actX0 + maxSliverW || minX > actX1 - maxSliverW) &&
                                      (ch > cw * 3 || cw <= maxSliverW / 2);
        if (touchesOuterBorder && (isThinEdgeSliver || (cw <= maxSliverW && ch <= edgeBand * 6))) {
            for (int32_t idx : comp) img.pixels[static_cast<size_t>(idx)] = 255;
        }
    };

    const int32_t yTopEnd = std::min(actY1 + 1, actY0 + edgeBand);
    const int32_t yBotStart = std::max(actY0, actY1 - edgeBand + 1);
    const int32_t xLeftEnd = std::min(actX1 + 1, actX0 + edgeBand);
    const int32_t xRightStart = std::max(actX0, actX1 - edgeBand + 1);

    for (int32_t x = actX0; x <= actX1; ++x) {
        for (int32_t y = actY0; y < yTopEnd; ++y) tryFlood(x, y);
        for (int32_t y = yBotStart; y <= actY1; ++y) tryFlood(x, y);
    }
    for (int32_t y = actY0; y <= actY1; ++y) {
        for (int32_t x = actX0; x < xLeftEnd; ++x) tryFlood(x, y);
        for (int32_t x = xRightStart; x <= actX1; ++x) tryFlood(x, y);
    }
}

/// Gently lifts faint gray smudges in empty inter-system corridors without clipping staves, lyrics, or chords.
void applyAutoInterSystemClean(ImageBuffer& img, float intensity) {
    const int32_t w = img.width;
    const int32_t h = img.height;
    const float liftThresh = 195.0f - 28.0f * std::clamp(intensity, 0.0f, 1.0f); // 195..167

    // Mark rows that contain significant dark ink (staves, lyrics, titles, curiosity frames)
    std::vector<uint8_t> protectedRow(static_cast<size_t>(h), 0);
    for (int32_t y = 0; y < h; ++y) {
        const uint8_t* row = img.pixels.data() + static_cast<size_t>(y) * w;
        int strongInk = 0;
        for (int32_t x = 0; x < w; ++x) {
            if (row[x] < 135) ++strongInk;
        }
        if (strongInk >= std::max(8, w / 45)) protectedRow[static_cast<size_t>(y)] = 1;
    }

    // Dilate protected rows vertically by small margin (protect chords/slurs/descenders near staves)
    const int32_t pad = std::max(6, h / 220);
    std::vector<uint8_t> safeRow(static_cast<size_t>(h), 0);
    for (int32_t y = 0; y < h; ++y) {
        if (!protectedRow[static_cast<size_t>(y)]) continue;
        for (int32_t dy = -pad; dy <= pad; ++dy) {
            const int32_t ny = std::clamp(y + dy, 0, h - 1);
            safeRow[static_cast<size_t>(ny)] = 1;
        }
    }

    // In unprotected inter-system corridors, lift near-white stains cleanly to pure white 255
    for (int32_t y = 0; y < h; ++y) {
        if (safeRow[static_cast<size_t>(y)]) continue;
        uint8_t* row = img.pixels.data() + static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x) {
            if (row[x] >= liftThresh) row[x] = 255;
        }
    }
}

/// Removes isolated tiny background specks with zero nearby ink neighbors (preserves staccato/augmentation dots).
void applyAutoDespeckle(ImageBuffer& img, int32_t dpi) {
    const int32_t w = img.width;
    const int32_t h = img.height;
    const int32_t maxArea = (dpi >= 450) ? 14 : 6;
    const int32_t neighborRing = (dpi >= 450) ? 15 : 10;

    std::vector<uint8_t> visited(static_cast<size_t>(w) * h, 0);
    std::vector<int32_t> comp;
    for (int32_t y = 0; y < h; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            const size_t sIdx = static_cast<size_t>(y) * w + x;
            if (visited[sIdx] || img.pixels[sIdx] >= 220) continue;

            comp.clear();
            int32_t minX = x, maxX = x, minY = y, maxY = y;
            bool tooBig = false;
            visited[sIdx] = 1;
            comp.push_back(static_cast<int32_t>(sIdx));
            size_t head = 0;
            while (head < comp.size()) {
                const int32_t cur = comp[head++];
                const int32_t cx = cur % w;
                const int32_t cy = cur / w;
                minX = std::min(minX, cx); maxX = std::max(maxX, cx);
                minY = std::min(minY, cy); maxY = std::max(maxY, cy);
                for (int dy = -1; dy <= 1; ++dy) {
                    const int32_t ny = cy + dy;
                    if (ny < 0 || ny >= h) continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int32_t nx = cx + dx;
                        if (nx < 0 || nx >= w) continue;
                        const size_t nIdx = static_cast<size_t>(ny) * w + nx;
                        if (!visited[nIdx] && img.pixels[nIdx] < 220) {
                            visited[nIdx] = 1;
                            comp.push_back(static_cast<int32_t>(nIdx));
                            if (static_cast<int32_t>(comp.size()) > maxArea) tooBig = true;
                        }
                    }
                }
            }
            if (tooBig) continue;

            // Check if any other dark ink exists inside Chebyshev neighbor ring
            bool hasNeighbor = false;
            const int32_t rx0 = std::max(0, minX - neighborRing);
            const int32_t rx1 = std::min(w - 1, maxX + neighborRing);
            const int32_t ry0 = std::max(0, minY - neighborRing);
            const int32_t ry1 = std::min(h - 1, maxY + neighborRing);
            for (int32_t ny = ry0; ny <= ry1 && !hasNeighbor; ++ny) {
                for (int32_t nx = rx0; nx <= rx1; ++nx) {
                    if (nx >= minX && nx <= maxX && ny >= minY && ny <= maxY) continue;
                    if (img.pixels[static_cast<size_t>(ny) * w + nx] < 210) {
                        hasNeighbor = true;
                        break;
                    }
                }
            }
            if (!hasNeighbor) {
                for (int32_t idx : comp) img.pixels[static_cast<size_t>(idx)] = 255;
            }
        }
    }
}

void stampDisc(ImageBuffer& target, const ImageBuffer& restoreSrc, float cx, float cy,
               float radiusPx, bool restore) noexcept {
    const int32_t w = target.width;
    const int32_t h = target.height;
    const int32_t x0 = std::max(0, static_cast<int32_t>(std::floor(cx - radiusPx)));
    const int32_t x1 = std::min(w - 1, static_cast<int32_t>(std::ceil(cx + radiusPx)));
    const int32_t y0 = std::max(0, static_cast<int32_t>(std::floor(cy - radiusPx)));
    const int32_t y1 = std::min(h - 1, static_cast<int32_t>(std::ceil(cy + radiusPx)));
    const float r2 = radiusPx * radiusPx;
    const float inner = (radiusPx * 0.72f) * (radiusPx * 0.72f);

    for (int32_t y = y0; y <= y1; ++y) {
        const float dy = static_cast<float>(y) - cy;
        for (int32_t x = x0; x <= x1; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            const size_t idx = static_cast<size_t>(y) * w + x;
            float alpha = 1.0f;
            if (d2 > inner && r2 > inner) {
                alpha = std::clamp((r2 - d2) / (r2 - inner), 0.0f, 1.0f);
            }
            const float dstVal = target.pixels[idx];
            const float srcVal = restore ? static_cast<float>(restoreSrc.pixels[idx]) : 255.0f;
            const float outVal = dstVal + (srcVal - dstVal) * alpha;
            target.pixels[idx] = static_cast<uint8_t>(std::clamp(std::lround(outVal), 0L, 255L));
        }
    }
}

} // namespace

void applyRetouchStrokes(ImageBuffer& targetGray,
                         const ImageBuffer& normalizedUnmasked,
                         std::span<const RetouchStroke> strokes) {
    if (targetGray.empty() || normalizedUnmasked.empty()) return;
    if (targetGray.width != normalizedUnmasked.width || targetGray.height != normalizedUnmasked.height) return;

    const float w = static_cast<float>(targetGray.width);
    const float h = static_cast<float>(targetGray.height);
    const float minSide = std::min(w, h);

    for (const auto& st : strokes) {
        if (st.points.empty()) continue;
        const float rPx = std::max(2.0f, st.radius_norm * minSide);
        const float stepPx = std::max(1.0f, rPx * 0.35f);
        for (size_t i = 0; i < st.points.size(); ++i) {
            const float x0 = st.points[i].x * w;
            const float y0 = st.points[i].y * h;
            if (i == 0) {
                stampDisc(targetGray, normalizedUnmasked, x0, y0, rPx, st.restore_original);
            } else {
                const float xp = st.points[i - 1].x * w;
                const float yp = st.points[i - 1].y * h;
                const float dist = std::hypot(x0 - xp, y0 - yp);
                const int steps = std::max(1, static_cast<int>(std::ceil(dist / stepPx)));
                for (int k = 1; k <= steps; ++k) {
                    const float t = static_cast<float>(k) / static_cast<float>(steps);
                    stampDisc(targetGray, normalizedUnmasked, xp + (x0 - xp) * t, yp + (y0 - yp) * t,
                              rPx, st.restore_original);
                }
            }
        }
    }
}

RenderedPageResult restoreAndCleanPage(const ImageBuffer& dewarpedGray,
                                       const RestorationParams& params,
                                       std::span<const RetouchStroke> strokes) {
    RenderedPageResult res{};
    if (dewarpedGray.empty()) return res;

    const ImageBuffer gray = dewarpedGray.toGray8();
    res.normalized_unmasked = normalizeIllumination(gray, params.intensity);

    if (params.color_mode == OutputColorMode::NormalizedGrayscale) {
        res.clean_gray_or_bw = res.normalized_unmasked;
        res.is_binary_1bit = false;
    } else if (params.color_mode == OutputColorMode::BlackAndWhite) {
        res.clean_gray_or_bw = binarizeIntegral(res.normalized_unmasked, params.bw_algo,
                                                params.target_dpi, params.intensity);
        res.is_binary_1bit = true;
    } else {
        // Mixed: crisp B&W outside, preserve smooth anti-aliased Grayscale inside detected framed boxes
        res.clean_gray_or_bw = binarizeIntegral(res.normalized_unmasked, params.bw_algo,
                                                params.target_dpi, params.intensity);
        const auto boxes = detectFramedBoxes(res.normalized_unmasked);
        for (const auto& b : boxes) {
            const int32_t x0 = std::clamp(b.x, 0, gray.width);
            const int32_t y0 = std::clamp(b.y, 0, gray.height);
            const int32_t x1 = std::clamp(b.x + b.w, x0, gray.width);
            const int32_t y1 = std::clamp(b.y + b.h, y0, gray.height);
            for (int32_t y = y0; y < y1; ++y) {
                for (int32_t x = x0; x < x1; ++x) {
                    const size_t idx = static_cast<size_t>(y) * gray.width + x;
                    res.clean_gray_or_bw.pixels[idx] = res.normalized_unmasked.pixels[idx];
                }
            }
        }
        res.is_binary_1bit = false;
    }

    if (params.auto_margin_clean) {
        applyAutoMarginClean(res.clean_gray_or_bw);
    }
    if (params.auto_intersystem_clean) {
        applyAutoInterSystemClean(res.clean_gray_or_bw, params.intensity);
    }
    if (params.auto_despeckle) {
        applyAutoDespeckle(res.clean_gray_or_bw, params.target_dpi);
    }

    if (!strokes.empty()) {
        applyRetouchStrokes(res.clean_gray_or_bw, res.normalized_unmasked, strokes);
    }
    return res;
}

ImageBuffer renderCheckLayerXRay(const ImageBuffer& cleanedGray) {
    if (cleanedGray.empty()) return {};
    const ImageBuffer gray = cleanedGray.toGray8();
    ImageBuffer out = ImageBuffer::makeRgba8(gray.width, gray.height, 18, 22, 31, 255, gray.dpi);
    const size_t n = static_cast<size_t>(gray.width) * static_cast<size_t>(gray.height);
    for (size_t i = 0; i < n; ++i) {
        const uint8_t v = gray.pixels[i];
        uint8_t* p = out.pixels.data() + i * 4u;
        if (v == 255) {
            // Pure spotless white -> calm deep charcoal
            p[0] = 18; p[1] = 22; p[2] = 31; p[3] = 255;
        } else if (v >= 180) {
            // Near-white residual stain -> glowing amber to magenta warning!
            const float t = std::clamp(static_cast<float>(255 - v) / 75.0f, 0.0f, 1.0f);
            p[0] = static_cast<uint8_t>(245);
            p[1] = static_cast<uint8_t>(std::lround(190.0f * (1.0f - t) + 63.0f * t));
            p[2] = static_cast<uint8_t>(std::lround(11.0f * (1.0f - t) + 94.0f * t));
            p[3] = 255;
        } else {
            // Solid musical/text ink -> muted slate cyan for spatial reference
            const float ink = std::clamp(static_cast<float>(180 - v) / 180.0f, 0.0f, 1.0f);
            p[0] = static_cast<uint8_t>(std::lround(28.0f + 30.0f * ink));
            p[1] = static_cast<uint8_t>(std::lround(48.0f + 130.0f * ink));
            p[2] = static_cast<uint8_t>(std::lround(68.0f + 165.0f * ink));
            p[3] = 255;
        }
    }
    return out;
}

} // namespace sss
