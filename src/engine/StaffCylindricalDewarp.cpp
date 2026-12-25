#include "engine/StaffCylindricalDewarp.h"
#include "engine/GpuComputeEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <thread>
#include <vector>

namespace sss {

namespace {

struct Poly3 {
    double a{0.0}; // y = a*u^3 + b*u^2 + c*u + d, where u in [0, 1]
    double b{0.0};
    double c{0.0};
    double d{0.0};
    [[nodiscard]] double eval(double u) const noexcept { return ((a * u + b) * u + c) * u + d; }
    double rms{0.0};
    bool valid{false};
};

Poly3 fitCubicIRLS(const std::vector<Vec2f>& pts, double x0, double x1) {
    Poly3 res{};
    if (pts.size() < 5 || x1 <= x0 + 1e-4) return res;

    std::vector<double> u(pts.size()), y(pts.size()), w(pts.size(), 1.0);
    for (size_t i = 0; i < pts.size(); ++i) {
        u[i] = (pts[i].x - x0) / (x1 - x0);
        y[i] = pts[i].y;
    }

    auto solve4x4 = [](double A[4][4], double B[4], double X[4]) -> bool {
        double M[4][5];
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) M[r][c] = A[r][c];
            M[r][4] = B[r];
        }
        for (int col = 0; col < 4; ++col) {
            int piv = col;
            for (int r = col + 1; r < 4; ++r) {
                if (std::fabs(M[r][col]) > std::fabs(M[piv][col])) piv = r;
            }
            if (std::fabs(M[piv][col]) < 1e-12) return false;
            if (piv != col) {
                for (int c = col; c < 5; ++c) std::swap(M[piv][c], M[col][c]);
            }
            const double d = M[col][col];
            for (int c = col; c < 5; ++c) M[col][c] /= d;
            for (int r = 0; r < 4; ++r) {
                if (r == col) continue;
                const double f = M[r][col];
                for (int c = col; c < 5; ++c) M[r][c] -= f * M[col][c];
            }
        }
        for (int r = 0; r < 4; ++r) X[r] = M[r][4];
        return true;
    };

    double coeffs[4]{0.0, 0.0, 0.0, 0.0};
    for (int iter = 0; iter < 6; ++iter) {
        double A[4][4]{};
        double B[4]{};
        for (size_t i = 0; i < pts.size(); ++i) {
            const double ui = u[i];
            const double u2 = ui * ui;
            const double basis[4] = {u2 * ui, u2, ui, 1.0};
            const double wi = w[i];
            for (int r = 0; r < 4; ++r) {
                B[r] += wi * basis[r] * y[i];
                for (int c = 0; c < 4; ++c) A[r][c] += wi * basis[r] * basis[c];
            }
        }
        A[0][0] += 3e-3;
        A[1][1] += 1e-3;
        if (!solve4x4(A, B, coeffs)) return res;

        std::vector<double> absRes(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) {
            const double pred = ((coeffs[0] * u[i] + coeffs[1]) * u[i] + coeffs[2]) * u[i] + coeffs[3];
            absRes[i] = std::fabs(y[i] - pred);
        }
        std::vector<double> sorted = absRes;
        std::sort(sorted.begin(), sorted.end());
        const double mad = std::max(0.0012, sorted[sorted.size() / 2] * 1.4826);
        const double huber = 1.6 * mad;
        for (size_t i = 0; i < pts.size(); ++i) {
            w[i] = (absRes[i] <= huber) ? 1.0 : (huber / (absRes[i] + 1e-9));
        }
    }

    res.a = coeffs[0];
    res.b = coeffs[1];
    res.c = coeffs[2];
    res.d = coeffs[3];
    double sq = 0.0, ws = 0.0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const double pred = res.eval(u[i]);
        const double e = y[i] - pred;
        sq += w[i] * e * e;
        ws += w[i];
    }
    res.rms = (ws > 0.0) ? std::sqrt(sq / ws) : 0.0;
    res.valid = true;
    return res;
}

/// Fast O(1) integral-image local mean & normalized ink in [0.0..1.0].
std::vector<float> buildNormalizedInk(const ImageBuffer& gray, int32_t halfWin) {
    const int32_t w = gray.width;
    const int32_t h = gray.height;
    const int32_t stride = w + 1;
    std::vector<uint64_t> integ(static_cast<size_t>(stride) * static_cast<size_t>(h + 1), 0);
    for (int32_t y = 0; y < h; ++y) {
        uint64_t rSum = 0;
        const uint8_t* row = gray.pixels.data() + static_cast<size_t>(y) * w;
        const size_t cur = static_cast<size_t>(y + 1) * stride;
        const size_t prev = static_cast<size_t>(y) * stride;
        for (int32_t x = 0; x < w; ++x) {
            rSum += row[x];
            integ[cur + x + 1] = integ[prev + x + 1] + rSum;
        }
    }

    std::vector<float> ink(static_cast<size_t>(w) * h, 0.0f);
    for (int32_t y = 0; y < h; ++y) {
        const int32_t y0 = std::max(0, y - halfWin);
        const int32_t y1 = std::min(h, y + halfWin + 1);
        const size_t r0 = static_cast<size_t>(y0) * stride;
        const size_t r1 = static_cast<size_t>(y1) * stride;
        const uint8_t* row = gray.pixels.data() + static_cast<size_t>(y) * w;
        float* dst = ink.data() + static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x) {
            const int32_t x0 = std::max(0, x - halfWin);
            const int32_t x1 = std::min(w, x + halfWin + 1);
            const uint64_t s = integ[r1 + x1] - integ[r0 + x1] - integ[r1 + x0] + integ[r0 + x0];
            const float bg = static_cast<float>(s) / static_cast<float>((x1 - x0) * (y1 - y0));
            dst[x] = std::clamp((bg - static_cast<float>(row[x]) - 8.0f) / 16.0f, 0.0f, 1.0f);
        }
    }
    return ink;
}

struct VerticalSeg {
    float xMid{0.0f};
    float slopeDxDy{0.0f};
};

std::vector<VerticalSeg> detectVerticalBarlines(const std::vector<float>& ink, int32_t w, int32_t h,
                                                float xMinNorm, float xMaxNorm,
                                                float yMinNorm, float yMaxNorm) {
    const int32_t xStart = std::clamp(static_cast<int32_t>(w * xMinNorm), 2, w - 3);
    const int32_t xEnd = std::clamp(static_cast<int32_t>(w * xMaxNorm), xStart + 1, w - 2);
    const int32_t yStart = std::clamp(static_cast<int32_t>(h * yMinNorm), 2, h - 3);
    const int32_t yEnd = std::clamp(static_cast<int32_t>(h * yMaxNorm), yStart + 1, h - 2);

    const int32_t minLen = std::max(36, static_cast<int32_t>(h * 0.045f));
    std::vector<uint8_t> used(ink.size(), 0);
    std::vector<VerticalSeg> segs;

    for (int32_t y = yStart; y < yEnd - minLen; y += 2) {
        for (int32_t x = xStart; x < xEnd; ++x) {
            const size_t idx0 = static_cast<size_t>(y) * w + x;
            if (ink[idx0] < 0.50f || used[idx0]) continue;

            std::vector<Vec2f> trace;
            float cx = static_cast<float>(x);
            int misses = 0;
            for (int32_t yy = y; yy < yEnd; ++yy) {
                const int32_t ix = static_cast<int32_t>(std::lround(cx));
                int bestX = -1;
                int bestDist = 4;
                for (int dx = -3; dx <= 3; ++dx) {
                    const int tx = ix + dx;
                    if (tx < xStart || tx >= xEnd) continue;
                    if (ink[static_cast<size_t>(yy) * w + tx] >= 0.50f && std::abs(dx) < bestDist) {
                        bestDist = std::abs(dx);
                        bestX = tx;
                    }
                }
                if (bestX >= 0) {
                    int lx = bestX, rx = bestX;
                    while (lx > xStart && ink[static_cast<size_t>(yy) * w + (lx - 1)] >= 0.50f && (bestX - lx) < 12) --lx;
                    while (rx + 1 < xEnd && ink[static_cast<size_t>(yy) * w + (rx + 1)] >= 0.50f && (rx - bestX) < 12) ++rx;
                    if (rx - lx + 1 <= 10) {
                        const float mid = 0.5f * static_cast<float>(lx + rx);
                        trace.push_back({mid, static_cast<float>(yy)});
                        cx = 0.7f * cx + 0.3f * mid;
                        used[static_cast<size_t>(yy) * w + bestX] = 1;
                        misses = 0;
                    } else {
                        ++misses;
                    }
                } else {
                    ++misses;
                }
                if (misses > 4) break;
            }
            if (static_cast<int32_t>(trace.size()) < minLen) continue;

            double sy = 0.0, sx = 0.0, syy = 0.0, sxy = 0.0;
            for (const auto& pt : trace) {
                sy += pt.y; sx += pt.x;
                syy += static_cast<double>(pt.y) * pt.y;
                sxy += static_cast<double>(pt.y) * pt.x;
            }
            const double n = static_cast<double>(trace.size());
            const double denom = n * syy - sy * sy;
            if (std::fabs(denom) < 1e-6) continue;
            const double m = (n * sxy - sy * sx) / denom;
            const double b = (sx - m * sy) / n;
            if (std::fabs(m) > 0.14) continue;

            double sq = 0.0;
            for (const auto& pt : trace) {
                const double e = pt.x - (m * pt.y + b);
                sq += e * e;
            }
            if (std::sqrt(sq / n) <= 2.2) {
                segs.push_back({static_cast<float>(m * (0.5 * (trace.front().y + trace.back().y)) + b),
                                static_cast<float>(m)});
            }
        }
    }
    return segs;
}

struct StaffTrackPt {
    float xNorm{0.0f};
    float yCenterNorm{0.0f};
    float dNorm{0.0f};
};

class NaturalCubicSplineN {
public:
    explicit NaturalCubicSplineN(std::span<const Vec2f> pts) {
        const size_t n = pts.size();
        if (n == 0) return;
        x_.resize(n);
        y_.resize(n);
        u_.resize(n, 0.0);
        mx_.resize(n, 0.0);
        my_.resize(n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            x_[i] = pts[i].x;
            y_[i] = pts[i].y;
        }
        if (n == 1) return;

        // Non-uniform cumulative chord-length parameterization normalized to [0..1]
        for (size_t i = 1; i < n; ++i) {
            const double ds = std::max(1e-4, std::hypot(x_[i] - x_[i - 1], y_[i] - y_[i - 1]));
            u_[i] = u_[i - 1] + ds;
        }
        const double total = std::max(1e-6, u_.back());
        for (size_t i = 1; i < n; ++i) u_[i] /= total;
        u_.back() = 1.0;

        if (n >= 3) {
            solveMoments(u_, x_, mx_);
            solveMoments(u_, y_, my_);
        }
    }

    [[nodiscard]] const std::vector<double>& knotsU() const noexcept { return u_; }

    [[nodiscard]] Vec2f eval(double u) const noexcept {
        const size_t n = x_.size();
        if (n == 0) return {0.0f, 0.0f};
        if (n == 1) return {static_cast<float>(x_[0]), static_cast<float>(y_[0])};
        if (n == 2) {
            return {
                static_cast<float>(x_[0] + (x_[1] - x_[0]) * u),
                static_cast<float>(y_[0] + (y_[1] - y_[0]) * u)
            };
        }
        if (u < 0.0) {
            const Vec2f p0 = eval(0.0);
            const Vec2f d0 = deriv(0.0);
            return {static_cast<float>(p0.x + d0.x * u), static_cast<float>(p0.y + d0.y * u)};
        }
        if (u > 1.0) {
            const Vec2f p1 = eval(1.0);
            const Vec2f d1 = deriv(1.0);
            const double du = u - 1.0;
            return {static_cast<float>(p1.x + d1.x * du), static_cast<float>(p1.y + d1.y * du)};
        }
        auto it = std::upper_bound(u_.begin() + 1, u_.end() - 1, u);
        const size_t k = static_cast<size_t>(std::distance(u_.begin(), it) - 1);
        const double h = std::max(1e-6, u_[k + 1] - u_[k]);
        const double a = (u_[k + 1] - u) / h;
        const double b = (u - u_[k]) / h;
        const double c = (h * h) / 6.0;
        return {
            static_cast<float>(a * x_[k] + b * x_[k + 1] + ((a * a * a - a) * mx_[k] + (b * b * b - b) * mx_[k + 1]) * c),
            static_cast<float>(a * y_[k] + b * y_[k + 1] + ((a * a * a - a) * my_[k] + (b * b * b - b) * my_[k + 1]) * c)
        };
    }

    [[nodiscard]] Vec2f deriv(double u) const noexcept {
        constexpr double eps = 1e-4;
        const double u0 = std::max(0.0, u - eps);
        const double u1 = std::min(1.0, u + eps);
        const Vec2f a = eval(u0);
        const Vec2f b = eval(u1);
        const double inv = 1.0 / std::max(1e-6, u1 - u0);
        return {static_cast<float>((b.x - a.x) * inv), static_cast<float>((b.y - a.y) * inv)};
    }

private:
    static void solveMoments(const std::vector<double>& u, const std::vector<double>& v, std::vector<double>& m) {
        const size_t n = v.size();
        const size_t interior = n - 2;
        std::vector<double> diag(interior, 0.0);
        std::vector<double> super(interior, 0.0);
        std::vector<double> rhs(interior, 0.0);
        for (size_t i = 0; i < interior; ++i) {
            const size_t k = i + 1;
            const double hPrev = std::max(1e-6, u[k] - u[k - 1]);
            const double hNext = std::max(1e-6, u[k + 1] - u[k]);
            diag[i] = 2.0 * (hPrev + hNext);
            super[i] = hNext;
            rhs[i] = 6.0 * ((v[k + 1] - v[k]) / hNext - (v[k] - v[k - 1]) / hPrev);
        }
        // Forward sweep (Thomas algorithm)
        for (size_t i = 1; i < interior; ++i) {
            const size_t k = i + 1;
            const double hPrev = std::max(1e-6, u[k] - u[k - 1]);
            const double w = hPrev / diag[i - 1];
            diag[i] -= w * super[i - 1];
            rhs[i] -= w * rhs[i - 1];
        }
        // Back substitution
        m.assign(n, 0.0);
        m[n - 2] = rhs[interior - 1] / diag[interior - 1];
        for (size_t i = interior - 1; i-- > 0;) {
            m[i + 1] = (rhs[i] - super[i] * m[i + 2]) / diag[i];
        }
    }

    std::vector<double> x_;
    std::vector<double> y_;
    std::vector<double> u_;
    std::vector<double> mx_;
    std::vector<double> my_;
};

} // namespace

Vec2f evalEdgeSpline(std::span<const Vec2f> pts, double u) {
    const NaturalCubicSplineN sp(pts);
    return sp.eval(u);
}

void subdividePageSplines(PageGeometry& geom, size_t maxNodesPerEdge) {
    ensureValidSplines(geom);
    auto sub = [maxNodesPerEdge](std::vector<Vec2f>& pts) {
        if (pts.size() < 2 || pts.size() * 2 - 1 > maxNodesPerEdge) return;
        const NaturalCubicSplineN sp(pts);
        const auto& u = sp.knotsU();
        std::vector<Vec2f> next;
        next.reserve(pts.size() * 2 - 1);
        for (size_t k = 0; k + 1 < pts.size(); ++k) {
            next.push_back(pts[k]);
            next.push_back(sp.eval(0.5 * (u[k] + u[k + 1])));
        }
        next.push_back(pts.back());
        pts = std::move(next);
    };
    sub(geom.top_spline);
    sub(geom.bottom_spline);
    sub(geom.left_spline);
    sub(geom.right_spline);
    syncSplineEndpointsFromCorners(geom);
}

namespace {

} // namespace

PageGeometry detectPageGeometry(const ImageBuffer& uprightPage, DocumentProfile profile) {
    PageGeometry g{};
    if (uprightPage.empty()) {
        g.flagged_for_review = true;
        g.confidence = 0.0f;
        return g;
    }

    const ImageBuffer grayFull = uprightPage.toGray8();
    const int32_t proxyW = std::min(1600, grayFull.width);
    const int32_t proxyH = std::max(64, static_cast<int32_t>(std::lround(
        static_cast<double>(grayFull.height) * proxyW / grayFull.width)));
    const ImageBuffer proxy = grayFull.resizeArea(proxyW, proxyH);
    const int32_t halfWin = std::clamp(proxyW / 70, 12, 22);
    const auto ink = buildNormalizedInk(proxy, halfWin);

    const int32_t w = proxyW;
    const int32_t h = proxyH;
    const int32_t igX = std::max(4, static_cast<int32_t>(w * 0.012f));
    const int32_t igY = std::max(4, static_cast<int32_t>(h * 0.008f));

    // 1. Content bounds (require >= 2 dark neighbors in 3x3 to reject stray dust specks)
    int32_t minCX = w, maxCX = 0, minCY = h, maxCY = 0;
    size_t totalInk = 0;
    for (int32_t y = igY; y < h - igY; ++y) {
        const size_t rOff = static_cast<size_t>(y) * w;
        for (int32_t x = igX; x < w - igX; ++x) {
            if (ink[rOff + x] <= 0.55f) continue;
            int nb = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                const size_t nr = static_cast<size_t>(y + dy) * w;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    if (ink[nr + static_cast<size_t>(x + dx)] > 0.45f) ++nb;
                }
            }
            if (nb >= 2) {
                if (x < minCX) minCX = x;
                if (x > maxCX) maxCX = x;
                if (y < minCY) minCY = y;
                if (y > maxCY) maxCY = y;
                ++totalInk;
            }
        }
    }

    if (totalInk < 200 || maxCX <= minCX + 40 || maxCY <= minCY + 40) {
        g.content_bounds = {0.04f, 0.04f, 0.92f, 0.92f};
        g.flagged_for_review = true;
        g.confidence = 0.25f;
        return g;
    }

    const float cbX0 = std::clamp(static_cast<float>(minCX) / w - 0.012f, 0.0f, 0.90f);
    const float cbY0 = std::clamp(static_cast<float>(minCY) / h - 0.012f, 0.0f, 0.90f);
    const float cbX1 = std::clamp(static_cast<float>(maxCX) / w + 0.012f, cbX0 + 0.10f, 1.0f);
    const float cbY1 = std::clamp(static_cast<float>(maxCY) / h + 0.012f, cbY0 + 0.10f, 1.0f);
    g.content_bounds = {cbX0, cbY0, cbX1 - cbX0, cbY1 - cbY0};

    auto setTextBlockFallback = [&]() {
        g.staff_corners = {{
            {std::clamp(g.content_bounds.x + 0.02f, 0.01f, 0.98f), std::clamp(g.content_bounds.y + 0.04f, 0.01f, 0.98f)},
            {std::clamp(g.content_bounds.x + g.content_bounds.w - 0.02f, 0.02f, 0.99f), std::clamp(g.content_bounds.y + 0.04f, 0.01f, 0.98f)},
            {std::clamp(g.content_bounds.x + g.content_bounds.w - 0.02f, 0.02f, 0.99f), std::clamp(g.content_bounds.y + g.content_bounds.h - 0.03f, 0.02f, 0.99f)},
            {std::clamp(g.content_bounds.x + 0.02f, 0.01f, 0.98f), std::clamp(g.content_bounds.y + g.content_bounds.h - 0.03f, 0.02f, 0.99f)}
        }};
        resetSplinesLinearFromCorners(g);
        g.flagged_for_review = (profile != DocumentProfile::BookText && totalInk < 500);
        g.confidence = (profile == DocumentProfile::BookText) ? 0.85f : 0.55f;
    };

    if (profile == DocumentProfile::BookText) {
        setTextBlockFallback();
        return g;
    }

    // 2. 32-strip fractional-pitch 5-line staff comb tracker (robust to bow, tilt & perspective!)
    constexpr int kStrips = 32;
    const int32_t xs0 = static_cast<int32_t>(w * 0.04f);
    const int32_t xs1 = static_cast<int32_t>(w * 0.96f);
    const float stripW = static_cast<float>(xs1 - xs0) / static_cast<float>(kStrips);

    std::vector<std::vector<float>> prof(kStrips, std::vector<float>(static_cast<size_t>(h), 0.0f));
    for (int s = 0; s < kStrips; ++s) {
        const int32_t c0 = static_cast<int32_t>(xs0 + s * stripW);
        const int32_t c1 = std::min(xs1, std::max(c0 + 1, static_cast<int32_t>(xs0 + (s + 1) * stripW)));
        const float invW = 1.0f / static_cast<float>(c1 - c0);
        for (int32_t y = 0; y < h; ++y) {
            const size_t rOff = static_cast<size_t>(y) * w;
            float sum = 0.0f;
            for (int32_t x = c0; x < c1; ++x) sum += ink[rOff + x];
            prof[static_cast<size_t>(s)][static_cast<size_t>(y)] = sum * invW;
        }
    }

    auto sampleProf = [&](int s, float yf) noexcept -> float {
        const auto& p = prof[static_cast<size_t>(s)];
        if (yf <= 0.0f) return p[0];
        const float maxY = static_cast<float>(h - 1);
        if (yf >= maxY) return p[static_cast<size_t>(h - 1)];
        const int32_t y0 = static_cast<int32_t>(yf);
        const float t = yf - static_cast<float>(y0);
        return p[static_cast<size_t>(y0)] * (1.0f - t) + p[static_cast<size_t>(y0 + 1)] * t;
    };

    const float dMin = std::max(3.5f, static_cast<float>(h) / 420.0f);
    const float dMax = std::max(14.0f, static_cast<float>(h) / 110.0f);
    std::vector<std::vector<float>> comb(kStrips, std::vector<float>(static_cast<size_t>(h), 0.0f));
    std::vector<std::vector<float>> bestD(kStrips, std::vector<float>(static_cast<size_t>(h), dMin));

    // Pass 1: coarse comb scan to estimate global median staff spacing dGlobal
    std::vector<float> dSamples5;
    std::vector<float> dSamples4;
    for (float d = dMin; d <= dMax + 0.01f; d += 0.5f) {
        const int32_t pad = static_cast<int32_t>(std::ceil(2.0f * d)) + 2;
        if (pad * 2 >= h) break;
        for (int s = 0; s < kStrips; ++s) {
            for (int32_t y = pad; y < h - pad; ++y) {
                const float yf = static_cast<float>(y);
                const float t0 = sampleProf(s, yf - 2.0f * d);
                const float t1 = sampleProf(s, yf - d);
                const float t2 = prof[static_cast<size_t>(s)][static_cast<size_t>(y)];
                const float t3 = sampleProf(s, yf + d);
                const float t4 = sampleProf(s, yf + 2.0f * d);
                const int activeTeeth = (t0 >= 0.16f) + (t1 >= 0.16f) + (t2 >= 0.16f) +
                                        (t3 >= 0.16f) + (t4 >= 0.16f);
                if (activeTeeth < 4) continue;
                const float peaks = (t0 + t1 + t2 + t3 + t4) * 0.20f;
                const float vals = (sampleProf(s, yf - 1.5f * d) +
                                    sampleProf(s, yf - 0.5f * d) +
                                    sampleProf(s, yf + 0.5f * d) +
                                    sampleProf(s, yf + 1.5f * d)) * 0.25f;
                const float score = peaks - vals + (activeTeeth == 5 ? 0.08f : 0.0f);
                if (score > comb[static_cast<size_t>(s)][static_cast<size_t>(y)]) {
                    comb[static_cast<size_t>(s)][static_cast<size_t>(y)] = score;
                    bestD[static_cast<size_t>(s)][static_cast<size_t>(y)] = d;
                }
            }
        }
    }

    for (int s = 0; s < kStrips; ++s) {
        for (int32_t y = 8; y < h - 8; y += 2) {
            const float c = comb[static_cast<size_t>(s)][static_cast<size_t>(y)];
            if (c > 0.36f) dSamples5.push_back(bestD[static_cast<size_t>(s)][static_cast<size_t>(y)]);
            else if (c > 0.24f) dSamples4.push_back(bestD[static_cast<size_t>(s)][static_cast<size_t>(y)]);
        }
    }
    auto& dPool = !dSamples5.empty() ? dSamples5 : dSamples4;
    if (!dPool.empty()) {
        std::nth_element(dPool.begin(), dPool.begin() + static_cast<ptrdiff_t>(dPool.size() / 2), dPool.end());
        const float dGlobal = dPool[dPool.size() / 2];
        const float dLo = std::max(dMin, 0.88f * dGlobal);
        const float dHi = std::min(dMax, 1.12f * dGlobal);
        for (int s = 0; s < kStrips; ++s) {
            std::fill(comb[static_cast<size_t>(s)].begin(), comb[static_cast<size_t>(s)].end(), 0.0f);
            std::fill(bestD[static_cast<size_t>(s)].begin(), bestD[static_cast<size_t>(s)].end(), dGlobal);
        }
        // Pass 2: high-precision quarter-pixel comb scan locked around dGlobal
        for (float d = dLo; d <= dHi + 0.01f; d += 0.25f) {
            const int32_t pad = static_cast<int32_t>(std::ceil(2.0f * d)) + 2;
            if (pad * 2 >= h) break;
            for (int s = 0; s < kStrips; ++s) {
                for (int32_t y = pad; y < h - pad; ++y) {
                    const float yf = static_cast<float>(y);
                    const float t0 = sampleProf(s, yf - 2.0f * d);
                    const float t1 = sampleProf(s, yf - d);
                    const float t2 = prof[static_cast<size_t>(s)][static_cast<size_t>(y)];
                    const float t3 = sampleProf(s, yf + d);
                    const float t4 = sampleProf(s, yf + 2.0f * d);
                    const int activeTeeth = (t0 >= 0.16f) + (t1 >= 0.16f) + (t2 >= 0.16f) +
                                            (t3 >= 0.16f) + (t4 >= 0.16f);
                    if (activeTeeth < 4) continue;
                    const float peaks = (t0 + t1 + t2 + t3 + t4) * 0.20f;
                    const float vals = (sampleProf(s, yf - 1.5f * d) +
                                        sampleProf(s, yf - 0.5f * d) +
                                        sampleProf(s, yf + 0.5f * d) +
                                        sampleProf(s, yf + 1.5f * d)) * 0.25f;
                    const float score = peaks - vals + (activeTeeth == 5 ? 0.08f : 0.0f);
                    if (score > comb[static_cast<size_t>(s)][static_cast<size_t>(y)]) {
                        comb[static_cast<size_t>(s)][static_cast<size_t>(y)] = score;
                        bestD[static_cast<size_t>(s)][static_cast<size_t>(y)] = d;
                    }
                }
            }
        }
    }

    // For each row y, take each strip's peak comb inside [y-12 .. y+12] (handles bowed/tilted staves!),
    // then take the 70th-percentile across the 32 strips.
    std::vector<float> seedRaw(static_cast<size_t>(h), 0.0f);
    std::array<float, kStrips> stripVals{};
    constexpr int32_t kEnvR = 12;
    for (int32_t y = 0; y < h; ++y) {
        const int32_t lo = std::max(0, y - kEnvR);
        const int32_t hi = std::min(h - 1, y + kEnvR);
        for (int s = 0; s < kStrips; ++s) {
            float m = 0.0f;
            const auto& cs = comb[static_cast<size_t>(s)];
            for (int32_t ky = lo; ky <= hi; ++ky) {
                if (cs[static_cast<size_t>(ky)] > m) m = cs[static_cast<size_t>(ky)];
            }
            stripVals[static_cast<size_t>(s)] = m;
        }
        const size_t p70 = static_cast<size_t>(std::lround(0.70f * (kStrips - 1)));
        std::nth_element(stripVals.begin(), stripVals.begin() + static_cast<ptrdiff_t>(p70), stripVals.end());
        seedRaw[static_cast<size_t>(y)] = stripVals[p70];
    }
    // Gentle 5-tap smooth to break ties cleanly at plateau centers
    std::vector<float> seedSmooth(static_cast<size_t>(h), 0.0f);
    for (int32_t y = 0; y < h; ++y) {
        const int32_t a = std::max(0, y - 2);
        const int32_t b = std::min(h - 1, y + 2);
        float sum = 0.0f;
        for (int32_t ky = a; ky <= b; ++ky) sum += seedRaw[static_cast<size_t>(ky)];
        seedSmooth[static_cast<size_t>(y)] = sum / static_cast<float>(b - a + 1);
    }

    const int32_t minStaffSep = std::max(24, h / 55);
    const int32_t edgePad = std::max(20, static_cast<int32_t>(dMax * 2));
    std::vector<int32_t> seeds;
    for (int32_t y = edgePad; y < h - edgePad; ++y) {
        const float v = seedSmooth[static_cast<size_t>(y)];
        if (v <= 0.24f) continue;
        bool isMax = true;
        const int32_t lo = std::max(0, y - 16);
        const int32_t hi = std::min(h - 1, y + 16);
        for (int32_t ky = lo; ky <= hi; ++ky) {
            if (seedSmooth[static_cast<size_t>(ky)] > v) { isMax = false; break; }
        }
        if (isMax && (seeds.empty() || y - seeds.back() >= minStaffSep)) {
            seeds.push_back(y);
        }
    }

    // Trace each seed bidirectionally (right then left) from strongest center strip
    std::vector<std::vector<StaffTrackPt>> traced;
    for (int32_t sy : seeds) {
        int bestS = kStrips / 2;
        float bestVal = -1.0f;
        float cyInit = static_cast<float>(sy);
        const int32_t wy0 = std::max(10, sy - 30);
        const int32_t wy1 = std::min(h - 11, sy + 30);
        for (int s = 5; s <= 26; ++s) {
            int32_t bestY = sy;
            float stripMax = -1.0f;
            for (int32_t yy = wy0; yy <= wy1; ++yy) {
                const float cv = comb[static_cast<size_t>(s)][static_cast<size_t>(yy)];
                if (cv > stripMax) { stripMax = cv; bestY = yy; }
            }
            if (stripMax > bestVal) {
                bestVal = stripMax;
                bestS = s;
                cyInit = static_cast<float>(bestY);
            }
        }
        if (bestVal < 0.24f) continue;

        auto xOfStrip = [&](int s) -> float {
            return (static_cast<float>(xs0) + (static_cast<float>(s) + 0.5f) * stripW) / static_cast<float>(w);
        };

        std::vector<StaffTrackPt> rightPts;
        float cy = cyInit;
        for (int s = bestS; s < kStrips; ++s) {
            const int32_t lo = std::max(10, static_cast<int32_t>(std::lround(cy)) - 14);
            const int32_t hi = std::min(h - 11, static_cast<int32_t>(std::lround(cy)) + 14);
            int32_t by = lo;
            float bv = -1.0f;
            for (int32_t yy = lo; yy <= hi; ++yy) {
                const float cv = comb[static_cast<size_t>(s)][static_cast<size_t>(yy)];
                if (cv > bv) { bv = cv; by = yy; }
            }
            if (bv > 0.20f) {
                rightPts.push_back({xOfStrip(s), static_cast<float>(by) / h,
                                    bestD[static_cast<size_t>(s)][static_cast<size_t>(by)] / h});
                cy = 0.5f * cy + 0.5f * static_cast<float>(by);
            }
        }
        std::vector<StaffTrackPt> leftPts;
        cy = cyInit;
        for (int s = bestS - 1; s >= 0; --s) {
            const int32_t lo = std::max(10, static_cast<int32_t>(std::lround(cy)) - 14);
            const int32_t hi = std::min(h - 11, static_cast<int32_t>(std::lround(cy)) + 14);
            int32_t by = lo;
            float bv = -1.0f;
            for (int32_t yy = lo; yy <= hi; ++yy) {
                const float cv = comb[static_cast<size_t>(s)][static_cast<size_t>(yy)];
                if (cv > bv) { bv = cv; by = yy; }
            }
            if (bv > 0.20f) {
                leftPts.push_back({xOfStrip(s), static_cast<float>(by) / h,
                                   bestD[static_cast<size_t>(s)][static_cast<size_t>(by)] / h});
                cy = 0.5f * cy + 0.5f * static_cast<float>(by);
            }
        }
        if (leftPts.size() + rightPts.size() >= 10) {
            std::reverse(leftPts.begin(), leftPts.end());
            leftPts.insert(leftPts.end(), rightPts.begin(), rightPts.end());
            traced.push_back(std::move(leftPts));
        }
    }

    float maxSpan = 0.0f;
    for (const auto& st : traced) maxSpan = std::max(maxSpan, st.back().xNorm - st.front().xNorm);
    std::vector<std::vector<StaffTrackPt>> mainStaves;
    for (auto& st : traced) {
        if (st.back().xNorm - st.front().xNorm >= std::max(0.32f, 0.68f * maxSpan)) {
            mainStaves.push_back(std::move(st));
        }
    }

    if (mainStaves.size() < 2) {
        setTextBlockFallback();
        return g;
    }

    // Sub-pixel 3-point parabolic refinement of all 5 staff lines inside each tracked strip
    auto refineLineSubpixel = [&](int s, float yCenterPx, float dPx, float& outY1Px, float& outY5Px) -> bool {
        const auto& p = prof[static_cast<size_t>(s)];
        const int32_t searchR = std::max(2, static_cast<int32_t>(std::ceil(dPx * 0.35f)));
        double sk = 0.0, sy = 0.0, skk = 0.0, sky = 0.0;
        int validCount = 0;
        for (int k = -2; k <= 2; ++k) {
            const int32_t base = static_cast<int32_t>(std::lround(yCenterPx + static_cast<float>(k) * dPx));
            const int32_t lo = std::max(1, base - searchR);
            const int32_t hi = std::min(h - 2, base + searchR);
            int32_t bestY = base;
            float bestV = -1.0f;
            for (int32_t yy = lo; yy <= hi; ++yy) {
                if (p[static_cast<size_t>(yy)] > bestV) {
                    bestV = p[static_cast<size_t>(yy)];
                    bestY = yy;
                }
            }
            if (bestV < 0.14f) continue;
            const float vm = p[static_cast<size_t>(bestY - 1)];
            const float v0 = p[static_cast<size_t>(bestY)];
            const float vp = p[static_cast<size_t>(bestY + 1)];
            const float denom = (vm - 2.0f * v0 + vp);
            float sub = 0.0f;
            if (std::fabs(denom) > 1e-5f) {
                sub = std::clamp(0.5f * (vm - vp) / denom, -0.5f, 0.5f);
            }
            const double yRef = static_cast<double>(bestY) + static_cast<double>(sub);
            sk += static_cast<double>(k);
            sy += yRef;
            skk += static_cast<double>(k * k);
            sky += static_cast<double>(k) * yRef;
            ++validCount;
        }
        if (validCount < 4) return false;
        const double det = validCount * skk - sk * sk;
        if (std::fabs(det) < 1e-6) return false;
        const double dRef = (validCount * sky - sk * sy) / det;
        const double yC = (sy - dRef * sk) / validCount;
        if (dRef < dPx * 0.72 || dRef > dPx * 1.28) return false;
        outY1Px = static_cast<float>(yC - 2.0 * dRef);
        outY5Px = static_cast<float>(yC + 2.0 * dRef);
        return true;
    };

    auto stripIndexFromX = [&](float xNorm) -> int {
        const float fx = (xNorm * static_cast<float>(w) - static_cast<float>(xs0)) / stripW - 0.5f;
        return std::clamp(static_cast<int>(std::lround(fx)), 0, kStrips - 1);
    };

    // Outward-marching staff endpoint refinement (1 px step up to 0.07*w, >=3/5 dark lines, gap <=4 px)
    auto marchStaffEnd = [&](const StaffTrackPt& pt, int dir) -> float {
        const int32_t maxStep = std::max(8, static_cast<int32_t>(w * 0.07f));
        const int32_t startX = std::clamp(static_cast<int32_t>(std::lround(pt.xNorm * w)), 2, w - 3);
        const float yC = pt.yCenterNorm * h;
        const float dPx = std::max(2.0f, pt.dNorm * h);
        int32_t lastHitX = startX;
        int gap = 0;
        for (int32_t step = 1; step <= maxStep; ++step) {
            const int32_t x = startX + dir * step;
            if (x < 2 || x >= w - 2) break;
            int hits = 0;
            for (int k = -2; k <= 2; ++k) {
                const int32_t y0 = std::clamp(static_cast<int32_t>(std::lround(yC + k * dPx)), 1, h - 2);
                bool lineInk = false;
                for (int dy = -2; dy <= 2; ++dy) {
                    const int32_t yy = std::clamp(y0 + dy, 0, h - 1);
                    if (ink[static_cast<size_t>(yy) * w + x] >= 0.28f) { lineInk = true; break; }
                }
                if (lineInk) ++hits;
            }
            if (hits >= 3) {
                lastHitX = x;
                gap = 0;
            } else {
                ++gap;
                if (gap > 4) break;
            }
        }
        return static_cast<float>(lastHitX) / static_cast<float>(w);
    };

    std::vector<float> lefts, rights;
    for (const auto& st : mainStaves) {
        lefts.push_back(marchStaffEnd(st.front(), -1));
        rights.push_back(marchStaffEnd(st.back(), +1));
    }
    std::sort(lefts.begin(), lefts.end());
    std::sort(rights.begin(), rights.end());
    const float staffX0 = lefts[lefts.size() / 2];
    const float staffX1 = rights[rights.size() / 2];
    if (staffX1 - staffX0 < 0.30f) {
        setTextBlockFallback();
        return g;
    }

    std::vector<Vec2f> topPts, botPts;
    for (const auto& pt : mainStaves.front()) {
        float y1Px = (pt.yCenterNorm - 2.0f * pt.dNorm) * h;
        float y5Px = (pt.yCenterNorm + 2.0f * pt.dNorm) * h;
        refineLineSubpixel(stripIndexFromX(pt.xNorm), pt.yCenterNorm * h, pt.dNorm * h, y1Px, y5Px);
        topPts.push_back({pt.xNorm, std::clamp(y1Px / static_cast<float>(h), 0.005f, 0.995f)});
    }
    for (const auto& pt : mainStaves.back()) {
        float y1Px = (pt.yCenterNorm - 2.0f * pt.dNorm) * h;
        float y5Px = (pt.yCenterNorm + 2.0f * pt.dNorm) * h;
        refineLineSubpixel(stripIndexFromX(pt.xNorm), pt.yCenterNorm * h, pt.dNorm * h, y1Px, y5Px);
        botPts.push_back({pt.xNorm, std::clamp(y5Px / static_cast<float>(h), 0.005f, 0.995f)});
    }

    const Poly3 topPoly = fitCubicIRLS(topPts, staffX0, staffX1);
    const Poly3 botPoly = fitCubicIRLS(botPts, staffX0, staffX1);
    if (!topPoly.valid || !botPoly.valid) {
        setTextBlockFallback();
        return g;
    }

    const float yTL = static_cast<float>(topPoly.eval(0.0));
    const float yTR = static_cast<float>(topPoly.eval(1.0));
    const float yBL = static_cast<float>(botPoly.eval(0.0));
    const float yBR = static_cast<float>(botPoly.eval(1.0));

    // Vertical barline perspective check with strict Anti-Italic Orthogonality Safeguard
    const auto vSegs = detectVerticalBarlines(
        ink, w, h,
        std::max(0.02f, staffX0 - 0.04f),
        std::min(0.98f, staffX1 + 0.04f),
        std::max(0.02f, std::min(yTL, yTR) - 0.02f),
        std::min(0.98f, std::max(yBL, yBR) + 0.02f));

    const float xMid = 0.5f * (staffX0 + staffX1);
    std::vector<float> leftSlopes, rightSlopes;
    for (const auto& s : vSegs) {
        if (s.xMid / w < xMid) leftSlopes.push_back(s.slopeDxDy);
        else rightSlopes.push_back(s.slopeDxDy);
    }

    const double dxSpan = static_cast<double>(staffX1 - staffX0) * w;
    const double topDy = static_cast<double>(yTR - yTL) * h;
    const double botDy = static_cast<double>(yBR - yBL) * h;
    const double meanHorizSlope = 0.5 * (topDy + botDy) / std::max(1.0, dxSpan);
    const double orthoDxDy = -meanHorizSlope;

    double leftDxDy = orthoDxDy;
    double rightDxDy = orthoDxDy;
    const bool hasBothSidesConsensus = (leftSlopes.size() >= 2 && rightSlopes.size() >= 2) ||
                                       (vSegs.size() >= 3 && !leftSlopes.empty() && !rightSlopes.empty());
    if (hasBothSidesConsensus) {
        std::sort(leftSlopes.begin(), leftSlopes.end());
        std::sort(rightSlopes.begin(), rightSlopes.end());
        const double medL = leftSlopes[leftSlopes.size() / 2];
        const double medR = rightSlopes[rightSlopes.size() / 2];
        if (std::fabs(medL - orthoDxDy) < 0.11 && std::fabs(medR - orthoDxDy) < 0.11 &&
            std::fabs(medL - medR) < 0.10) {
            leftDxDy = medL;
            rightDxDy = medR;
        }
    }

    const float yMidL = 0.5f * (yTL + yBL);
    const float yMidR = 0.5f * (yTR + yBR);
    const float aspectInv = static_cast<float>(h) / static_cast<float>(w);

    const float tlX = std::clamp(staffX0 + static_cast<float>(leftDxDy * (yTL - yMidL) * aspectInv), 0.01f, 0.99f);
    const float blX = std::clamp(staffX0 + static_cast<float>(leftDxDy * (yBL - yMidL) * aspectInv), 0.01f, 0.99f);
    const float trX = std::clamp(staffX1 + static_cast<float>(rightDxDy * (yTR - yMidR) * aspectInv), 0.01f, 0.99f);
    const float brX = std::clamp(staffX1 + static_cast<float>(rightDxDy * (yBR - yMidR) * aspectInv), 0.01f, 0.99f);

    g.staff_corners = {{
        {tlX, std::clamp(yTL, 0.01f, 0.99f)},
        {trX, std::clamp(yTR, 0.01f, 0.99f)},
        {brX, std::clamp(yBR, 0.01f, 0.99f)},
        {blX, std::clamp(yBL, 0.01f, 0.99f)}
    }};

    g.top_spline.resize(kDefaultEdgeSplineNodes);
    g.bottom_spline.resize(kDefaultEdgeSplineNodes);
    for (size_t i = 0; i < kDefaultEdgeSplineNodes; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kDefaultEdgeSplineNodes - 1);
        g.top_spline[i] = {
            static_cast<float>(tlX + (trX - tlX) * u),
            std::clamp(static_cast<float>(topPoly.eval(u)), 0.005f, 0.995f)
        };
        g.bottom_spline[i] = {
            static_cast<float>(blX + (brX - blX) * u),
            std::clamp(static_cast<float>(botPoly.eval(u)), 0.005f, 0.995f)
        };
    }

    // Initialize left & right 6-node splines linearly along the anti-italic staff corners
    // (avoids shadow/margin-sliver false bows; user can drag or add nodes freely on any edge).
    g.left_spline = makeLinearEdgeSpline(g.staff_corners[0], g.staff_corners[3], kDefaultEdgeSplineNodes);
    g.right_spline = makeLinearEdgeSpline(g.staff_corners[1], g.staff_corners[2], kDefaultEdgeSplineNodes);
    syncSplineEndpointsFromCorners(g);

    const double meanRms = 0.5 * (topPoly.rms + botPoly.rms);
    g.confidence = static_cast<float>(std::clamp(1.0 - meanRms * 22.0, 0.35, 1.0));
    g.flagged_for_review = (meanRms > 0.015);
    return g;
}

ImageBuffer dewarpPage(const ImageBuffer& uprightPage,
                       const PageGeometry& geom,
                       int32_t targetDpi,
                       int32_t targetWidthPx) {
    if (uprightPage.empty()) return {};

    PageGeometry g = geom;
    ensureValidSplines(g);
    syncSplineEndpointsFromCorners(g);

    const float srcW = static_cast<float>(uprightPage.width);
    const float srcH = static_cast<float>(uprightPage.height);
    const ImageBuffer gray = uprightPage.toGray8();

    const NaturalCubicSplineN topSp(g.top_spline);
    const NaturalCubicSplineN botSp(g.bottom_spline);
    const NaturalCubicSplineN leftSp(g.left_spline);
    const NaturalCubicSplineN rightSp(g.right_spline);

    const float topLen = std::hypot((g.staff_corners[1].x - g.staff_corners[0].x) * srcW,
                                    (g.staff_corners[1].y - g.staff_corners[0].y) * srcH);
    const float botLen = std::hypot((g.staff_corners[2].x - g.staff_corners[3].x) * srcW,
                                    (g.staff_corners[2].y - g.staff_corners[3].y) * srcH);
    const float leftLen = std::hypot((g.staff_corners[3].x - g.staff_corners[0].x) * srcW,
                                     (g.staff_corners[3].y - g.staff_corners[0].y) * srcH);
    const float rightLen = std::hypot((g.staff_corners[2].x - g.staff_corners[1].x) * srcW,
                                      (g.staff_corners[2].y - g.staff_corners[1].y) * srcH);

    const float staffWpx = std::max(64.0f, 0.5f * (topLen + botLen));
    const float staffHpx = std::max(64.0f, 0.5f * (leftLen + rightLen));

    constexpr int kLut = 256;
    constexpr double kKappa = 1.25;

    // Horizontal cylindrical arc-length LUT (from top & bottom splines)
    std::array<double, kLut> arcU{};
    arcU[0] = 0.0;
    const double baseTopDy = static_cast<double>(g.staff_corners[1].y - g.staff_corners[0].y) * srcH;
    const double baseBotDy = static_cast<double>(g.staff_corners[2].y - g.staff_corners[3].y) * srcH;
    for (int i = 1; i < kLut; ++i) {
        const double u0 = static_cast<double>(i - 1) / (kLut - 1);
        const double u1 = static_cast<double>(i) / (kLut - 1);
        const Vec2f t0 = topSp.eval(u0), t1 = topSp.eval(u1);
        const Vec2f b0 = botSp.eval(u0), b1 = botSp.eval(u1);
        const double dx = 0.5 * ((t1.x - t0.x) + (b1.x - b0.x)) * srcW;
        const double bowDy = 0.5 * ((t1.y - t0.y) + (b1.y - b0.y)) * srcH -
                             0.5 * (baseTopDy + baseBotDy) / (kLut - 1);
        const double ds = std::hypot(dx, kKappa * bowDy);
        arcU[static_cast<size_t>(i)] = arcU[static_cast<size_t>(i - 1)] + ds;
    }
    const double totalArcU = std::max(1e-6, arcU.back());
    std::array<double, kLut> invU{};
    size_t cursorU = 0;
    for (int i = 0; i < kLut; ++i) {
        const double targetS = (static_cast<double>(i) / (kLut - 1)) * totalArcU;
        while (cursorU + 1 < kLut && arcU[cursorU + 1] < targetS) ++cursorU;
        if (cursorU + 1 >= kLut) invU[static_cast<size_t>(i)] = 1.0;
        else {
            const double span = std::max(1e-9, arcU[cursorU + 1] - arcU[cursorU]);
            invU[static_cast<size_t>(i)] = (cursorU + (targetS - arcU[cursorU]) / span) / (kLut - 1);
        }
    }

    // Vertical arc-length LUT (from left & right splines)
    std::array<double, kLut> arcV{};
    arcV[0] = 0.0;
    const double baseLeftDx = static_cast<double>(g.staff_corners[3].x - g.staff_corners[0].x) * srcW;
    const double baseRightDx = static_cast<double>(g.staff_corners[2].x - g.staff_corners[1].x) * srcW;
    for (int i = 1; i < kLut; ++i) {
        const double v0 = static_cast<double>(i - 1) / (kLut - 1);
        const double v1 = static_cast<double>(i) / (kLut - 1);
        const Vec2f l0 = leftSp.eval(v0), l1 = leftSp.eval(v1);
        const Vec2f r0 = rightSp.eval(v0), r1 = rightSp.eval(v1);
        const double dy = 0.5 * ((l1.y - l0.y) + (r1.y - r0.y)) * srcH;
        const double bowDx = 0.5 * ((l1.x - l0.x) + (r1.x - r0.x)) * srcW -
                             0.5 * (baseLeftDx + baseRightDx) / (kLut - 1);
        const double ds = std::hypot(dy, kKappa * bowDx);
        arcV[static_cast<size_t>(i)] = arcV[static_cast<size_t>(i - 1)] + ds;
    }
    const double totalArcV = std::max(1e-6, arcV.back());
    std::array<double, kLut> invV{};
    size_t cursorV = 0;
    for (int i = 0; i < kLut; ++i) {
        const double targetS = (static_cast<double>(i) / (kLut - 1)) * totalArcV;
        while (cursorV + 1 < kLut && arcV[cursorV + 1] < targetS) ++cursorV;
        if (cursorV + 1 >= kLut) invV[static_cast<size_t>(i)] = 1.0;
        else {
            const double span = std::max(1e-9, arcV[cursorV + 1] - arcV[cursorV]);
            invV[static_cast<size_t>(i)] = (cursorV + (targetS - arcV[cursorV]) / span) / (kLut - 1);
        }
    }

    auto mapLut = [&](const std::array<double, kLut>& lut, double s) noexcept -> double {
        if (s <= 0.0 || s >= 1.0) return s;
        const double f = s * (kLut - 1);
        const size_t i0 = std::min<size_t>(kLut - 2, static_cast<size_t>(std::floor(f)));
        const double t = f - static_cast<double>(i0);
        return lut[i0] + (lut[i0 + 1] - lut[i0]) * t;
    };

    const float cbX0 = g.content_bounds.x;
    const float cbX1 = g.content_bounds.x + g.content_bounds.w;
    const float cbY0 = g.content_bounds.y;
    const float cbY1 = g.content_bounds.y + g.content_bounds.h;

    float staffMinX = 1.0f, staffMaxX = 0.0f;
    float staffMinY = 1.0f, staffMaxY = 0.0f;
    for (double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        staffMinX = std::min(staffMinX, leftSp.eval(t).x);
        staffMaxX = std::max(staffMaxX, rightSp.eval(t).x);
        staffMinY = std::min(staffMinY, topSp.eval(t).y);
        staffMaxY = std::max(staffMaxY, botSp.eval(t).y);
    }
    const float sSpanX = std::max(0.05f, staffMaxX - staffMinX);
    const float sSpanY = std::max(0.05f, staffMaxY - staffMinY);

    const double uMin = std::clamp(static_cast<double>((cbX0 - staffMinX) / sSpanX), -0.45, 0.0);
    const double uMax = std::clamp(static_cast<double>(1.0f + (cbX1 - staffMaxX) / sSpanX), 1.0, 1.45);
    const double vMin = std::clamp(static_cast<double>((cbY0 - staffMinY) / sSpanY), -1.00, 0.0);
    const double vMax = std::clamp(static_cast<double>(1.0f + (cbY1 - staffMaxY) / sSpanY), 1.0, 2.80);

    const double contentWpx = staffWpx * (uMax - uMin);
    const double contentHpx = staffHpx * (vMax - vMin);

    const int32_t dpi = std::clamp(targetDpi, 72, 1200);
    const double pxPerMm = static_cast<double>(dpi) / 25.4;
    const int32_t padL = static_cast<int32_t>(std::lround(std::max(0.0f, g.margin_left_mm) * pxPerMm));
    const int32_t padR = static_cast<int32_t>(std::lround(std::max(0.0f, g.margin_right_mm) * pxPerMm));
    const int32_t padT = static_cast<int32_t>(std::lround(std::max(0.0f, g.margin_top_mm) * pxPerMm));
    const int32_t padB = static_cast<int32_t>(std::lround(std::max(0.0f, g.margin_bottom_mm) * pxPerMm));

    const int32_t maxAutoW = (dpi >= 450) ? 4600 : 2400;
    const int32_t minAutoW = (dpi >= 450) ? 1600 : 900;
    const int32_t defaultFullW = std::clamp(static_cast<int32_t>(std::lround(contentWpx)) + padL + padR,
                                            minAutoW, maxAutoW);
    const int32_t outW = (targetWidthPx > 0) ? targetWidthPx : defaultFullW;
    const int32_t dstContentW = std::max(64, outW - padL - padR);
    const int32_t dstContentH = std::max(64, static_cast<int32_t>(std::lround(contentHpx * dstContentW / std::max(1.0, contentWpx))));
    const int32_t outH = dstContentH + padT + padB;

    ImageBuffer out = ImageBuffer::makeGray8(outW, outH, 255, dpi);

    // Precompute horizontal ruled-surface terms & damped Coons blend weight
    std::vector<Vec2f> colTop(static_cast<size_t>(dstContentW));
    std::vector<Vec2f> colBot(static_cast<size_t>(dstContentW));
    std::vector<float> colUe(static_cast<size_t>(dstContentW));
    for (int32_t ox = 0; ox < dstContentW; ++ox) {
        const double s = uMin + (uMax - uMin) * (static_cast<double>(ox) / std::max(1, dstContentW - 1));
        const double u = mapLut(invU, s);
        colTop[static_cast<size_t>(ox)] = topSp.eval(u);
        colBot[static_cast<size_t>(ox)] = botSp.eval(u);
        colUe[static_cast<size_t>(ox)] = static_cast<float>(std::clamp(u, -0.25, 1.25));
    }

    // Precompute vertical Coons-patch bow deltas (smoothly damped outside [0, 1])
    const Vec2f c00 = g.staff_corners[0];
    const Vec2f c10 = g.staff_corners[1];
    const Vec2f c11 = g.staff_corners[2];
    const Vec2f c01 = g.staff_corners[3];
    std::vector<float> rowV(static_cast<size_t>(dstContentH));
    std::vector<Vec2f> rowDeltaL(static_cast<size_t>(dstContentH));
    std::vector<Vec2f> rowDeltaR(static_cast<size_t>(dstContentH));
    for (int32_t oy = 0; oy < dstContentH; ++oy) {
        const double sy = vMin + (vMax - vMin) * (static_cast<double>(oy) / std::max(1, dstContentH - 1));
        const double v = mapLut(invV, sy);
        rowV[static_cast<size_t>(oy)] = static_cast<float>(v);
        double ve = v;
        if (v < 0.0) ve = v / (1.0 - 3.0 * v);
        else if (v > 1.0) ve = 1.0 + (v - 1.0) / (1.0 + 3.0 * (v - 1.0));
        const Vec2f pl = leftSp.eval(ve);
        const Vec2f pr = rightSp.eval(ve);
        const float vef = static_cast<float>(ve);
        const float omve = 1.0f - vef;
        const Vec2f chordL{omve * c00.x + vef * c01.x, omve * c00.y + vef * c01.y};
        const Vec2f chordR{omve * c10.x + vef * c11.x, omve * c10.y + vef * c11.y};
        rowDeltaL[static_cast<size_t>(oy)] = {pl.x - chordL.x, pl.y - chordL.y};
        rowDeltaR[static_cast<size_t>(oy)] = {pr.x - chordR.x, pr.y - chordR.y};
    }

    // Try D3D11 Compute Shader GPU acceleration first; fall back seamlessly to multithreaded CPU.
    if (tryGpuDewarpCoons(gray, colTop, colBot, colUe, rowV, rowDeltaL, rowDeltaR, padL, padT, out)) {
        return out;
    }

    auto renderRows = [&](int32_t y0, int32_t y1) {
        for (int32_t oy = y0; oy < y1; ++oy) {
            uint8_t* dstRow = out.pixels.data() + static_cast<size_t>(oy + padT) * outW + padL;
            const float vf = rowV[static_cast<size_t>(oy)];
            const float omv = 1.0f - vf;
            const Vec2f dlRow = rowDeltaL[static_cast<size_t>(oy)];
            const Vec2f drRow = rowDeltaR[static_cast<size_t>(oy)];
            for (int32_t ox = 0; ox < dstContentW; ++ox) {
                const Vec2f& pt = colTop[static_cast<size_t>(ox)];
                const Vec2f& pb = colBot[static_cast<size_t>(ox)];
                const float ue = colUe[static_cast<size_t>(ox)];
                const float omue = 1.0f - ue;
                const float px = omv * pt.x + vf * pb.x + omue * dlRow.x + ue * drRow.x;
                const float py = omv * pt.y + vf * pb.y + omue * dlRow.y + ue * drRow.y;
                dstRow[ox] = gray.sampleBicubicGray(px * (srcW - 1.0f), py * (srcH - 1.0f), 255);
            }
        }
    };

    const unsigned hw = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    if (hw > 1 && dstContentH >= 256) {
        std::vector<std::thread> workers;
        const int32_t chunk = (dstContentH + static_cast<int32_t>(hw) - 1) / static_cast<int32_t>(hw);
        for (unsigned t = 0; t < hw; ++t) {
            const int32_t ry0 = static_cast<int32_t>(t) * chunk;
            const int32_t ry1 = std::min(dstContentH, ry0 + chunk);
            if (ry0 < ry1) workers.emplace_back(renderRows, ry0, ry1);
        }
        for (auto& th : workers) th.join();
    } else {
        renderRows(0, dstContentH);
    }

    return out;
}

} // namespace sss
