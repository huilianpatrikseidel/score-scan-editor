#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sss {

enum class DocumentProfile : uint8_t {
    MusicScore = 0,
    Manuscript = 1,
    BookText = 2
};

enum class PageSplitMode : uint8_t {
    Auto = 0,
    SinglePage = 1,
    TwoPageSpread = 2
};

enum class OutputColorMode : uint8_t {
    NormalizedGrayscale = 0,
    BlackAndWhite = 1,
    Mixed = 2
};

enum class BwAlgorithm : uint8_t {
    Sauvola = 0,
    WolfJolion = 1
};

struct Vec2f {
    float x{0.0f};
    float y{0.0f};
};

struct RectNorm {
    float x{0.04f};
    float y{0.04f};
    float w{0.92f};
    float h{0.92f};
};

constexpr size_t kMinEdgeSplineNodes = 2;
constexpr size_t kDefaultEdgeSplineNodes = 6;
constexpr size_t kMaxEdgeSplineNodes = 24;

inline std::vector<Vec2f> makeLinearEdgeSpline(Vec2f a, Vec2f b, size_t count = kDefaultEdgeSplineNodes) {
    const size_t n = std::clamp(count, kMinEdgeSplineNodes, kMaxEdgeSplineNodes);
    std::vector<Vec2f> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
    }
    return out;
}

/// 4 outer corners anchored on the printed staff/content block (0=TL, 1=TR, 2=BR, 3=BL)
/// plus 4 variable-node Coons-patch boundary splines (2..24 nodes each):
///   top_spline:    TL -> TR
///   bottom_spline: BL -> BR
///   left_spline:   TL -> BL
///   right_spline:  TR -> BR
struct PageGeometry {
    std::array<Vec2f, 4> staff_corners = {{
        {0.08f, 0.14f}, {0.92f, 0.14f}, {0.92f, 0.86f}, {0.08f, 0.86f}
    }};
    std::vector<Vec2f> top_spline = makeLinearEdgeSpline({0.08f, 0.14f}, {0.92f, 0.14f}, kDefaultEdgeSplineNodes);
    std::vector<Vec2f> bottom_spline = makeLinearEdgeSpline({0.08f, 0.86f}, {0.92f, 0.86f}, kDefaultEdgeSplineNodes);
    std::vector<Vec2f> left_spline = makeLinearEdgeSpline({0.08f, 0.14f}, {0.08f, 0.86f}, kDefaultEdgeSplineNodes);
    std::vector<Vec2f> right_spline = makeLinearEdgeSpline({0.92f, 0.14f}, {0.92f, 0.86f}, kDefaultEdgeSplineNodes);
    RectNorm content_bounds{0.04f, 0.04f, 0.92f, 0.92f};
    float margin_top_mm{8.0f};
    float margin_right_mm{8.0f};
    float margin_bottom_mm{8.0f};
    float margin_left_mm{8.0f};
    float confidence{1.0f};
    bool flagged_for_review{false};
};

struct RetouchStroke {
    bool restore_original{false}; // false=CleanToWhite, true=Alt+RestoreOriginal
    float radius_norm{0.010f};
    std::vector<Vec2f> points;
};

struct RestorationParams {
    OutputColorMode color_mode{OutputColorMode::NormalizedGrayscale};
    BwAlgorithm bw_algo{BwAlgorithm::Sauvola};
    int32_t target_dpi{600};
    float intensity{0.50f}; // [0, 1]
    bool auto_margin_clean{true};
    bool auto_intersystem_clean{true};
    bool auto_despeckle{true};
};

inline void ensureValidSplines(PageGeometry& g) {
    auto fix = [](std::vector<Vec2f>& sp, Vec2f a, Vec2f b) {
        if (sp.size() < kMinEdgeSplineNodes) {
            sp = makeLinearEdgeSpline(a, b, kDefaultEdgeSplineNodes);
        } else if (sp.size() > kMaxEdgeSplineNodes) {
            const Vec2f last = sp.back();
            sp.resize(kMaxEdgeSplineNodes);
            sp.back() = last;
        }
        sp.front() = a;
        sp.back() = b;
    };
    fix(g.top_spline, g.staff_corners[0], g.staff_corners[1]);
    fix(g.bottom_spline, g.staff_corners[3], g.staff_corners[2]);
    fix(g.left_spline, g.staff_corners[0], g.staff_corners[3]);
    fix(g.right_spline, g.staff_corners[1], g.staff_corners[2]);
}

inline void syncSplineEndpointsFromCorners(PageGeometry& g) {
    ensureValidSplines(g);
}

inline void resetSplinesLinearFromCorners(PageGeometry& g, size_t nodesPerEdge = kDefaultEdgeSplineNodes) {
    g.top_spline = makeLinearEdgeSpline(g.staff_corners[0], g.staff_corners[1], nodesPerEdge);
    g.bottom_spline = makeLinearEdgeSpline(g.staff_corners[3], g.staff_corners[2], nodesPerEdge);
    g.left_spline = makeLinearEdgeSpline(g.staff_corners[0], g.staff_corners[3], nodesPerEdge);
    g.right_spline = makeLinearEdgeSpline(g.staff_corners[1], g.staff_corners[2], nodesPerEdge);
}

inline void moveEdgeEndpointsPreservingBow(std::vector<Vec2f>& sp, Vec2f oldA, Vec2f oldB, Vec2f newA, Vec2f newB) {
    if (sp.size() < kMinEdgeSplineNodes) {
        sp = makeLinearEdgeSpline(newA, newB, kDefaultEdgeSplineNodes);
        return;
    }
    const float ox = oldB.x - oldA.x;
    const float oy = oldB.y - oldA.y;
    const float lenSq = std::max(1e-6f, ox * ox + oy * oy);
    const float nx = newB.x - newA.x;
    const float ny = newB.y - newA.y;
    for (size_t i = 1; i + 1 < sp.size(); ++i) {
        const float dx = sp[i].x - oldA.x;
        const float dy = sp[i].y - oldA.y;
        const float t = std::clamp((dx * ox + dy * oy) / lenSq, 0.02f, 0.98f);
        const float offX = sp[i].x - (oldA.x + ox * t);
        const float offY = sp[i].y - (oldA.y + oy * t);
        sp[i] = {
            std::clamp(newA.x + nx * t + offX, 0.002f, 0.998f),
            std::clamp(newA.y + ny * t + offY, 0.002f, 0.998f)
        };
    }
    sp.front() = newA;
    sp.back() = newB;
}

} // namespace sss
