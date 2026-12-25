#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include <guik/guik.hpp>

#include "engine/ScanTypes.h"
#include "ui/AppExport.h"

namespace sss {

enum class ScanCanvasMode : uint8_t {
    Geometry = 0,
    CleanBrush = 1
};

/// Custom guik::Control rendering a zoomed/pannable page texture plus SDF overlays:
/// - Geometry mode: 4 staff-area corner pins, 4 variable-node Coons-patch edge splines (top/bottom/left/right),
///   3x3 interior Coons iso-grid, 4x corner/node magnifier loupe, node insert/remove interaction,
///   and draggable horizontal multi-work split lines (e.g., 400A).
/// - CleanBrush mode: live CleanToWhite / Alt+RestoreOriginal brush with Shift+Click straight lines.
class SSSAPP_EXPORT InteractiveScanCanvas : public guik::Control {
public:
    explicit InteractiveScanCanvas(guik::ApplicationContext* ctx = nullptr);

    void setMode(ScanCanvasMode mode) noexcept;
    [[nodiscard]] ScanCanvasMode mode() const noexcept { return m_mode; }

    void setImageTexture(guik::TextureHandle tex, guik::Vec2I pixelSize);
    void setShowHandles(bool show) noexcept { m_showHandles = show; markVisualDirty(); }
    void setAddNodeMode(bool on) noexcept { m_addNodeMode = on; markVisualDirty(); }
    [[nodiscard]] bool addNodeMode() const noexcept { return m_addNodeMode; }
    void setGeometry(const PageGeometry& g);
    [[nodiscard]] const PageGeometry& geometry() const noexcept { return m_geom; }
    void setVerticalSplits(const std::vector<float>& splits);
    void setBrushRadiusNorm(float r) noexcept { m_brushRadiusNorm = std::clamp(r, 0.002f, 0.08f); markVisualDirty(); }
    [[nodiscard]] float brushRadiusNorm() const noexcept { return m_brushRadiusNorm; }
    void resetView() noexcept;

    [[nodiscard]] bool isFocusable() const noexcept override { return true; }
    void onWheelEvent(guik::WheelEvent& ev) override;
    void onPointerEvent(guik::PointerEvent& ev) override;
    void onRender(guik::DrawList& dl, const guik::ThemeTokens& theme) override;

    guik::Signal<const PageGeometry&> onGeometryCommitted;
    guik::Signal<size_t, float> onVerticalSplitCommitted;
    guik::Signal<const RetouchStroke&> onBrushStrokeCommitted;

private:
    enum class DragKind : uint8_t {
        None = 0,
        Pan,
        Corner,      // m_dragIdx 0..3
        TopSpline,   // m_dragIdx 1..size-2
        BotSpline,   // m_dragIdx 1..size-2
        LeftSpline,  // m_dragIdx 1..size-2
        RightSpline, // m_dragIdx 1..size-2
        VertSplit,   // m_dragIdx 0..splits.size()-1
        Brush
    };

    [[nodiscard]] std::vector<Vec2f>* splineForKind(DragKind kind) noexcept;
    [[nodiscard]] const std::vector<Vec2f>* splineForKind(DragKind kind) const noexcept;
    [[nodiscard]] guik::RectF fittedImageRect() const noexcept;
    [[nodiscard]] guik::Vec2F normToScreen(Vec2f n) const noexcept;
    [[nodiscard]] Vec2f screenToNorm(guik::Vec2F s) const noexcept;
    [[nodiscard]] bool hitTestHandle(guik::Vec2F pos, DragKind& outKind, size_t& outIdx) const noexcept;
    [[nodiscard]] bool hitTestEdgeCurve(guik::Vec2F pos, DragKind& outEdgeKind,
                                        size_t& outInsertIdx, Vec2f& outNormPt) const;
    void drawMagnifierLoupe(guik::DrawList& dl, const guik::ThemeTokens& theme,
                            guik::Vec2F cursorPos, Vec2f uvCenter) const;
    void rebuildCachedCurves();

    static constexpr int kCurveSamples = 48;
    static constexpr int kGridSamples = 24;
    std::array<std::array<Vec2f, kCurveSamples + 1>, 4> m_curveSamples{};
    std::array<std::array<Vec2f, kGridSamples + 1>, 3> m_gridV{};
    std::array<std::array<Vec2f, kGridSamples + 1>, 3> m_gridH{};
    bool m_curvesValid{false};

    ScanCanvasMode m_mode{ScanCanvasMode::Geometry};
    guik::TextureHandle m_tex{0};
    guik::Vec2I m_imgSize{0, 0};
    float m_zoom{1.0f};
    guik::Vec2F m_pan{0.0f, 0.0f};
    bool m_showHandles{true};
    bool m_addNodeMode{false};
    bool m_ctrlHeld{false};

    PageGeometry m_geom{};
    std::vector<float> m_vertSplits;

    DragKind m_dragKind{DragKind::None};
    size_t m_dragIdx{0};
    bool m_geometryMutatedOnDown{false};
    guik::Vec2F m_dragLastPos{0.0f, 0.0f};
    guik::Vec2F m_hoverPos{-100.0f, -100.0f};
    bool m_pointerInside{false};

    // Brush state
    float m_brushRadiusNorm{0.012f};
    RetouchStroke m_activeStroke{};
    bool m_hasPrevStrokeEnd{false};
    Vec2f m_prevStrokeEnd{0.5f, 0.5f};
};

} // namespace sss
