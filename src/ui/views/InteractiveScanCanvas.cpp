#include "ui/views/InteractiveScanCanvas.h"
#include "engine/StaffCylindricalDewarp.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sss {

InteractiveScanCanvas::InteractiveScanCanvas(guik::ApplicationContext* ctx)
    : guik::Control(ctx) {
    style().flex_grow = 1.0f;
    style().min_height = 120.0f;
    style().min_width = 120.0f;
    setClipChildren(true);
}

void InteractiveScanCanvas::setMode(ScanCanvasMode mode) noexcept {
    if (m_mode == mode) return;
    m_mode = mode;
    m_dragKind = DragKind::None;
    m_hasPrevStrokeEnd = false;
    markVisualDirty();
}

void InteractiveScanCanvas::setImageTexture(guik::TextureHandle tex, guik::Vec2I pixelSize) {
    m_tex = tex;
    m_imgSize = pixelSize;
    markVisualDirty();
}

void InteractiveScanCanvas::setGeometry(const PageGeometry& g) {
    if (m_dragKind == DragKind::Corner || m_dragKind == DragKind::TopSpline ||
        m_dragKind == DragKind::BotSpline || m_dragKind == DragKind::LeftSpline ||
        m_dragKind == DragKind::RightSpline) {
        return; // Don't overwrite mid-drag handle state
    }
    m_geom = g;
    ensureValidSplines(m_geom);
    syncSplineEndpointsFromCorners(m_geom);
    rebuildCachedCurves();
    markVisualDirty();
}

void InteractiveScanCanvas::rebuildCachedCurves() {
    constexpr DragKind kEdges[4] = {
        DragKind::TopSpline, DragKind::BotSpline, DragKind::LeftSpline, DragKind::RightSpline
    };
    for (size_t e = 0; e < 4; ++e) {
        const auto* sp = splineForKind(kEdges[e]);
        if (!sp || sp->size() < 2) continue;
        for (int i = 0; i <= kCurveSamples; ++i) {
            const double u = static_cast<double>(i) / static_cast<double>(kCurveSamples);
            m_curveSamples[e][static_cast<size_t>(i)] = evalEdgeSpline(*sp, u);
        }
    }
    const Vec2f c00 = m_geom.staff_corners[0];
    const Vec2f c10 = m_geom.staff_corners[1];
    const Vec2f c11 = m_geom.staff_corners[2];
    const Vec2f c01 = m_geom.staff_corners[3];
    auto evalCoonsFast = [&](size_t uIdx, size_t vIdx, float u, float v) -> Vec2f {
        const Vec2f pt = m_curveSamples[0][uIdx];
        const Vec2f pb = m_curveSamples[1][uIdx];
        const Vec2f pl = m_curveSamples[2][vIdx];
        const Vec2f pr = m_curveSamples[3][vIdx];
        const float omu = 1.0f - u;
        const float omv = 1.0f - v;
        const Vec2f bil{
            omv * (omu * c00.x + u * c10.x) + v * (omu * c01.x + u * c11.x),
            omv * (omu * c00.y + u * c10.y) + v * (omu * c01.y + u * c11.y)
        };
        return {
            omv * pt.x + v * pb.x + omu * pl.x + u * pr.x - bil.x,
            omv * pt.y + v * pb.y + omu * pl.y + u * pr.y - bil.y
        };
    };
    constexpr float kTs[3] = {0.25f, 0.50f, 0.75f};
    constexpr size_t kTIdx[3] = {12, 24, 36};
    for (size_t k = 0; k < 3; ++k) {
        for (int i = 0; i <= kGridSamples; ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(kGridSamples);
            const size_t sIdx = static_cast<size_t>(i * 2); // 0..48
            m_gridV[k][static_cast<size_t>(i)] = evalCoonsFast(kTIdx[k], sIdx, kTs[k], s);
            m_gridH[k][static_cast<size_t>(i)] = evalCoonsFast(sIdx, kTIdx[k], s, kTs[k]);
        }
    }
    m_curvesValid = true;
}

void InteractiveScanCanvas::setVerticalSplits(const std::vector<float>& splits) {
    if (m_dragKind == DragKind::VertSplit) return;
    m_vertSplits = splits;
    markVisualDirty();
}

void InteractiveScanCanvas::resetView() noexcept {
    m_zoom = 1.0f;
    m_pan = {0.0f, 0.0f};
    markVisualDirty();
}

std::vector<Vec2f>* InteractiveScanCanvas::splineForKind(DragKind kind) noexcept {
    switch (kind) {
    case DragKind::TopSpline:   return &m_geom.top_spline;
    case DragKind::BotSpline:   return &m_geom.bottom_spline;
    case DragKind::LeftSpline:  return &m_geom.left_spline;
    case DragKind::RightSpline: return &m_geom.right_spline;
    default:                    return nullptr;
    }
}

const std::vector<Vec2f>* InteractiveScanCanvas::splineForKind(DragKind kind) const noexcept {
    switch (kind) {
    case DragKind::TopSpline:   return &m_geom.top_spline;
    case DragKind::BotSpline:   return &m_geom.bottom_spline;
    case DragKind::LeftSpline:  return &m_geom.left_spline;
    case DragKind::RightSpline: return &m_geom.right_spline;
    default:                    return nullptr;
    }
}

guik::RectF InteractiveScanCanvas::fittedImageRect() const noexcept {
    const guik::RectF b = bounds();
    if (m_imgSize.x <= 0 || m_imgSize.y <= 0 || b.w <= 4.0f || b.h <= 4.0f) return b;
    const float pad = 20.0f;
    const float availW = std::max(10.0f, b.w - pad * 2.0f);
    const float availH = std::max(10.0f, b.h - pad * 2.0f);
    const float scale = std::min(availW / static_cast<float>(m_imgSize.x),
                                 availH / static_cast<float>(m_imgSize.y)) * m_zoom;
    const float rw = static_cast<float>(m_imgSize.x) * scale;
    const float rh = static_cast<float>(m_imgSize.y) * scale;
    return {
        b.x + (b.w - rw) * 0.5f + m_pan.x,
        b.y + (b.h - rh) * 0.5f + m_pan.y,
        rw,
        rh
    };
}

guik::Vec2F InteractiveScanCanvas::normToScreen(Vec2f n) const noexcept {
    const guik::RectF r = fittedImageRect();
    return {r.x + n.x * r.w, r.y + n.y * r.h};
}

Vec2f InteractiveScanCanvas::screenToNorm(guik::Vec2F s) const noexcept {
    const guik::RectF r = fittedImageRect();
    if (r.w <= 1e-3f || r.h <= 1e-3f) return {0.5f, 0.5f};
    return {
        std::clamp((s.x - r.x) / r.w, 0.0f, 1.0f),
        std::clamp((s.y - r.y) / r.h, 0.0f, 1.0f)
    };
}

bool InteractiveScanCanvas::hitTestHandle(guik::Vec2F pos, DragKind& outKind, size_t& outIdx) const noexcept {
    if (!m_showHandles || m_mode != ScanCanvasMode::Geometry || m_imgSize.x <= 0) return false;
    constexpr float kCornerHitR = 13.0f;
    constexpr float kNodeHitR = 11.5f;

    // 1. 4 staff corners take priority
    for (size_t i = 0; i < 4; ++i) {
        const auto sp = normToScreen(m_geom.staff_corners[i]);
        if (std::hypot(pos.x - sp.x, pos.y - sp.y) <= kCornerHitR) {
            outKind = DragKind::Corner;
            outIdx = i;
            return true;
        }
    }
    // 2. Intermediate spline knots on all 4 edges (1..size-2)
    constexpr DragKind kEdges[4] = {
        DragKind::TopSpline, DragKind::BotSpline, DragKind::LeftSpline, DragKind::RightSpline
    };
    for (DragKind ek : kEdges) {
        const auto* sp = splineForKind(ek);
        if (!sp || sp->size() < 3) continue;
        for (size_t i = 1; i + 1 < sp->size(); ++i) {
            const auto pt = normToScreen((*sp)[i]);
            if (std::hypot(pos.x - pt.x, pos.y - pt.y) <= kNodeHitR) {
                outKind = ek;
                outIdx = i;
                return true;
            }
        }
    }
    // 3. Horizontal multi-work split lines
    const guik::RectF ir = fittedImageRect();
    for (size_t i = 0; i < m_vertSplits.size(); ++i) {
        const float sy = ir.y + m_vertSplits[i] * ir.h;
        if (pos.x >= ir.x - 10.0f && pos.x <= ir.right() + 10.0f && std::fabs(pos.y - sy) <= 8.0f) {
            outKind = DragKind::VertSplit;
            outIdx = i;
            return true;
        }
    }
    return false;
}

bool InteractiveScanCanvas::hitTestEdgeCurve(guik::Vec2F pos, DragKind& outEdgeKind,
                                             size_t& outInsertIdx, Vec2f& outNormPt) const {
    if (!m_showHandles || m_mode != ScanCanvasMode::Geometry || m_imgSize.x <= 0) return false;
    constexpr float kCurveHitPx = 11.0f;
    constexpr int kSamples = 48;
    constexpr DragKind kEdges[4] = {
        DragKind::TopSpline, DragKind::BotSpline, DragKind::LeftSpline, DragKind::RightSpline
    };

    float bestDist = kCurveHitPx;
    bool found = false;

    for (size_t e = 0; e < 4; ++e) {
        const DragKind ek = kEdges[e];
        const auto* sp = splineForKind(ek);
        if (!sp || sp->size() < 2 || sp->size() >= kMaxEdgeSplineNodes) continue;

        Vec2f prevN = m_curvesValid ? m_curveSamples[e][0] : evalEdgeSpline(*sp, 0.0);
        guik::Vec2F prevS = normToScreen(prevN);
        for (int i = 1; i <= kSamples; ++i) {
            const Vec2f curN = m_curvesValid
                ? m_curveSamples[e][static_cast<size_t>(i)]
                : evalEdgeSpline(*sp, static_cast<double>(i) / static_cast<double>(kSamples));
            const guik::Vec2F curS = normToScreen(curN);
            const float dx = curS.x - prevS.x;
            const float dy = curS.y - prevS.y;
            const float lenSq = std::max(1e-4f, dx * dx + dy * dy);
            const float segT = std::clamp(((pos.x - prevS.x) * dx + (pos.y - prevS.y) * dy) / lenSq, 0.0f, 1.0f);
            const float px = prevS.x + dx * segT;
            const float py = prevS.y + dy * segT;
            const float dist = std::hypot(pos.x - px, pos.y - py);
            if (dist < bestDist) {
                const Vec2f candN{
                    prevN.x + (curN.x - prevN.x) * segT,
                    prevN.y + (curN.y - prevN.y) * segT
                };
                // Compute ordered chord projection index 1..sp->size()-1
                const Vec2f a = sp->front();
                const Vec2f b = sp->back();
                const float abx = b.x - a.x;
                const float aby = b.y - a.y;
                const float abLenSq = std::max(1e-6f, abx * abx + aby * aby);
                auto chordT = [&](Vec2f p) -> float {
                    return ((p.x - a.x) * abx + (p.y - a.y) * aby) / abLenSq;
                };
                const float tCand = chordT(candN);
                size_t insIdx = 1;
                bool tooClose = false;
                for (size_t k = 0; k < sp->size(); ++k) {
                    const float tk = chordT((*sp)[k]);
                    if (std::fabs(tCand - tk) < 0.012f) { tooClose = true; break; }
                    if (tk < tCand) insIdx = k + 1;
                }
                if (!tooClose) {
                    insIdx = std::clamp<size_t>(insIdx, 1, sp->size() - 1);
                    bestDist = dist;
                    outEdgeKind = ek;
                    outInsertIdx = insIdx;
                    outNormPt = candN;
                    found = true;
                }
            }
            prevN = curN;
            prevS = curS;
        }
    }
    return found;
}

void InteractiveScanCanvas::onWheelEvent(guik::WheelEvent& ev) {
    const float prevZoom = m_zoom;
    const float factor = (ev.scroll_delta.y > 0.0f) ? 1.15f : (1.0f / 1.15f);
    m_zoom = std::clamp(m_zoom * factor, 0.25f, 24.0f);
    if (std::fabs(m_zoom - prevZoom) > 1e-4f) {
        const guik::RectF b = bounds();
        const float cx = b.x + b.w * 0.5f;
        const float cy = b.y + b.h * 0.5f;
        const float k = m_zoom / prevZoom;
        m_pan.x = (ev.pos.x - cx) - ((ev.pos.x - cx) - m_pan.x) * k;
        m_pan.y = (ev.pos.y - cy) - ((ev.pos.y - cy) - m_pan.y) * k;
        ev.consume();
        markVisualDirty();
    }
}

void InteractiveScanCanvas::onPointerEvent(guik::PointerEvent& ev) {
    m_hoverPos = ev.pos;
    m_ctrlHeld = guik::hasMod(ev.mods, guik::KeyMod::Ctrl);
    if (ev.kind == guik::PointerEventKind::Enter) {
        m_pointerInside = true;
        markVisualDirty();
        return;
    }
    if (ev.kind == guik::PointerEventKind::Leave) {
        m_pointerInside = false;
        markVisualDirty();
        return;
    }

    if (ev.kind == guik::PointerEventKind::Down) {
        m_dragLastPos = ev.pos;
        m_geometryMutatedOnDown = false;
        const bool altDown = guik::hasMod(ev.mods, guik::KeyMod::Alt);
        const bool ctrlDown = guik::hasMod(ev.mods, guik::KeyMod::Ctrl);

        // Right-click OR Alt+Left-click on an interior spline node removes it
        if (m_mode == ScanCanvasMode::Geometry &&
            (ev.button == guik::PointerButton::Right || (ev.button == guik::PointerButton::Left && altDown))) {
            DragKind hk = DragKind::None;
            size_t hIdx = 0;
            if (hitTestHandle(ev.pos, hk, hIdx)) {
                if (auto* sp = splineForKind(hk); sp && sp->size() > kMinEdgeSplineNodes &&
                    hIdx > 0 && hIdx + 1 < sp->size()) {
                    sp->erase(sp->begin() + static_cast<ptrdiff_t>(hIdx));
                    rebuildCachedCurves();
                    onGeometryCommitted.emit(m_geom);
                    ev.consume();
                    markVisualDirty();
                    return;
                }
            }
        }

        if (ev.button == guik::PointerButton::Middle || ev.button == guik::PointerButton::Right) {
            m_dragKind = DragKind::Pan;
            ev.consume();
            return;
        }
        if (ev.button == guik::PointerButton::Left) {
            DragKind hk = DragKind::None;
            size_t hIdx = 0;
            if (m_mode == ScanCanvasMode::Geometry) {
                if (hitTestHandle(ev.pos, hk, hIdx)) {
                    m_dragKind = hk;
                    m_dragIdx = hIdx;
                    ev.consume();
                    markVisualDirty();
                    return;
                }
                if (m_addNodeMode || ev.click_count >= 2 || ctrlDown) {
                    DragKind ek = DragKind::None;
                    size_t insIdx = 0;
                    Vec2f normPt{};
                    if (hitTestEdgeCurve(ev.pos, ek, insIdx, normPt)) {
                        if (auto* sp = splineForKind(ek)) {
                            sp->insert(sp->begin() + static_cast<ptrdiff_t>(insIdx), normPt);
                            rebuildCachedCurves();
                            m_dragKind = ek;
                            m_dragIdx = insIdx;
                            m_geometryMutatedOnDown = true;
                            ev.consume();
                            markVisualDirty();
                            return;
                        }
                    }
                }
                m_dragKind = DragKind::Pan;
                ev.consume();
                return;
            }
            // CleanBrush mode
            if (m_imgSize.x > 0) {
                const bool shiftDown = guik::hasMod(ev.mods, guik::KeyMod::Shift);
                const Vec2f pt = screenToNorm(ev.pos);
                m_dragKind = DragKind::Brush;
                m_activeStroke = RetouchStroke{};
                m_activeStroke.restore_original = altDown;
                m_activeStroke.radius_norm = m_brushRadiusNorm;
                if (shiftDown && m_hasPrevStrokeEnd) {
                    m_activeStroke.points.push_back(m_prevStrokeEnd);
                }
                m_activeStroke.points.push_back(pt);
                ev.consume();
                markVisualDirty();
            }
        }
        return;
    }

    if (ev.kind == guik::PointerEventKind::Move) {
        if (m_dragKind == DragKind::Pan) {
            m_pan.x += ev.pos.x - m_dragLastPos.x;
            m_pan.y += ev.pos.y - m_dragLastPos.y;
            m_dragLastPos = ev.pos;
            ev.consume();
            markVisualDirty();
            return;
        }
        if (m_dragKind == DragKind::Corner) {
            // Move ONLY the dragged corner endpoint — keep interior nodes untouched.
            m_geom.staff_corners[m_dragIdx] = screenToNorm(ev.pos);
            syncSplineEndpointsFromCorners(m_geom);
            rebuildCachedCurves();
            ev.consume();
            markVisualDirty();
            return;
        }
        if (auto* sp = splineForKind(m_dragKind); sp && m_dragIdx > 0 && m_dragIdx + 1 < sp->size()) {
            const Vec2f n = screenToNorm(ev.pos);
            const Vec2f a = sp->front();
            const Vec2f b = sp->back();
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float len = std::max(1e-4f, std::hypot(dx, dy));
            const float ux = dx / len;
            const float uy = dy / len;
            const float nx = -uy;
            const float ny = ux;
            auto projT = [&](Vec2f p) -> float { return ((p.x - a.x) * ux + (p.y - a.y) * uy) / len; };
            const float tPrev = projT((*sp)[m_dragIdx - 1]);
            const float tNext = projT((*sp)[m_dragIdx + 1]);
            const float tRaw = projT(n);
            const float t = std::clamp(tRaw, tPrev + 0.012f, std::max(tPrev + 0.012f, tNext - 0.012f));
            const float perpRaw = (n.x - a.x) * nx + (n.y - a.y) * ny;
            const float perp = std::clamp(perpRaw, -0.25f, 0.25f);
            (*sp)[m_dragIdx] = {
                std::clamp(a.x + ux * (t * len) + nx * perp, 0.002f, 0.998f),
                std::clamp(a.y + uy * (t * len) + ny * perp, 0.002f, 0.998f)
            };
            rebuildCachedCurves();
            ev.consume();
            markVisualDirty();
            return;
        }
        if (m_dragKind == DragKind::VertSplit && m_dragIdx < m_vertSplits.size()) {
            m_vertSplits[m_dragIdx] = std::clamp(screenToNorm(ev.pos).y, 0.06f, 0.94f);
            ev.consume();
            markVisualDirty();
            return;
        }
        if (m_dragKind == DragKind::Brush) {
            const Vec2f pt = screenToNorm(ev.pos);
            if (m_activeStroke.points.empty() ||
                std::hypot(pt.x - m_activeStroke.points.back().x, pt.y - m_activeStroke.points.back().y) > 0.002f) {
                m_activeStroke.points.push_back(pt);
            }
            ev.consume();
            markVisualDirty();
            return;
        }
        if (m_mode == ScanCanvasMode::CleanBrush || (m_mode == ScanCanvasMode::Geometry && (m_addNodeMode || m_ctrlHeld))) {
            markVisualDirty(); // Update brush cursor or add-node ghost preview
        }
        return;
    }

    if (ev.kind == guik::PointerEventKind::Up) {
        const DragKind finished = m_dragKind;
        const size_t idx = m_dragIdx;
        const bool mutated = m_geometryMutatedOnDown;
        m_dragKind = DragKind::None;
        m_geometryMutatedOnDown = false;
        if (finished == DragKind::Corner || finished == DragKind::TopSpline ||
            finished == DragKind::BotSpline || finished == DragKind::LeftSpline ||
            finished == DragKind::RightSpline || mutated) {
            onGeometryCommitted.emit(m_geom);
            ev.consume();
        } else if (finished == DragKind::VertSplit && idx < m_vertSplits.size()) {
            onVerticalSplitCommitted.emit(idx, m_vertSplits[idx]);
            ev.consume();
        } else if (finished == DragKind::Brush && !m_activeStroke.points.empty()) {
            m_prevStrokeEnd = m_activeStroke.points.back();
            m_hasPrevStrokeEnd = true;
            onBrushStrokeCommitted.emit(m_activeStroke);
            m_activeStroke.points.clear();
            ev.consume();
        }
        markVisualDirty();
    }
}

void InteractiveScanCanvas::drawMagnifierLoupe(guik::DrawList& dl,
                                               const guik::ThemeTokens& theme,
                                               guik::Vec2F cursorPos,
                                               Vec2f uvCenter) const {
    if (m_tex == 0 || m_imgSize.x <= 0 || m_imgSize.y <= 0) return;
    constexpr float kSize = 156.0f;
    const guik::RectF b = bounds();
    float lx = cursorPos.x + 26.0f;
    float ly = cursorPos.y - kSize - 22.0f;
    if (lx + kSize > b.right() - 8.0f) lx = cursorPos.x - kSize - 26.0f;
    if (ly < b.y + 8.0f) ly = cursorPos.y + 26.0f;

    const guik::RectF card{lx, ly, kSize, kSize};
    dl.drawShadow(card, guik::CornerRadii::all(10.0f), 14.0f, {0.0f, 4.0f}, guik::Color{0.0f, 0.0f, 0.0f, 0.45f});
    dl.drawRoundedRect(card, 10.0f, theme.color.bg.surface, theme.color.accent.primary, 2.0f);

    constexpr float kUvSpan = 0.09f; // ~4x local zoom window around pin
    const float u0 = std::clamp(uvCenter.x - kUvSpan * 0.5f, 0.0f, 1.0f - kUvSpan);
    const float v0 = std::clamp(uvCenter.y - kUvSpan * 0.5f, 0.0f, 1.0f - kUvSpan);
    dl.drawImage({lx + 3.0f, ly + 3.0f, kSize - 6.0f, kSize - 6.0f}, m_tex, 7.0f,
                 {u0, v0, kUvSpan, kUvSpan});

    // Crosshair anchored at exact handle UV inside loupe
    const float cx = lx + 3.0f + ((uvCenter.x - u0) / kUvSpan) * (kSize - 6.0f);
    const float cy = ly + 3.0f + ((uvCenter.y - v0) / kUvSpan) * (kSize - 6.0f);
    const guik::Color chCol = theme.color.accent.primary.withAlpha(0.92f);
    dl.drawLine({lx + 6.0f, cy}, {lx + kSize - 6.0f, cy}, 1.2f, chCol);
    dl.drawLine({cx, ly + 6.0f}, {cx, ly + kSize - 6.0f}, 1.2f, chCol);
    dl.drawCircle({cx, cy}, 3.5f, guik::Color::transparent(), chCol, 1.5f);
}

void InteractiveScanCanvas::onRender(guik::DrawList& dl, const guik::ThemeTokens& theme) {
    const guik::RectF b = bounds();
    dl.drawRoundedRect(b, 0.0f, theme.color.bg.canvas);
    dl.pushClip(b);

    const guik::RectF ir = fittedImageRect();
    if (m_tex != 0 && m_imgSize.x > 0 && m_imgSize.y > 0) {
        dl.drawShadow(ir, guik::CornerRadii::all(4.0f), 16.0f, {0.0f, 4.0f},
                      guik::Color{0.0f, 0.0f, 0.0f, theme.is_dark ? 0.50f : 0.16f});
        dl.drawImage(ir, m_tex, 2.0f);
    } else {
        dl.drawText(b, "…", theme.color.text.muted, 14.0f,
                    guik::FontFamilyKind::UiSans, 400, guik::TextAlignH::Center, guik::TextAlignV::Middle);
    }

    if (m_mode == ScanCanvasMode::Geometry && m_showHandles && m_imgSize.x > 0) {
        const guik::Color quadCol = theme.color.accent.primary;
        const guik::Color splineCol = guik::Color::fromHex("#34D399");
        const guik::Color gridCol = splineCol.withAlpha(0.22f);
        const guik::Color splitCol = guik::Color::fromHex("#EC4899");

        if (!m_curvesValid) rebuildCachedCurves();

        // Subtle 3x3 interior Coons-patch iso-grid (cached; zero tridiagonal solves per frame)
        for (size_t k = 0; k < 3; ++k) {
            guik::Vec2F prevV = normToScreen(m_gridV[k][0]);
            guik::Vec2F prevH = normToScreen(m_gridH[k][0]);
            for (int i = 1; i <= kGridSamples; ++i) {
                const guik::Vec2F curV = normToScreen(m_gridV[k][static_cast<size_t>(i)]);
                const guik::Vec2F curH = normToScreen(m_gridH[k][static_cast<size_t>(i)]);
                dl.drawLine(prevV, curV, 1.0f, gridCol);
                dl.drawLine(prevH, curH, 1.0f, gridCol);
                prevV = curV;
                prevH = curH;
            }
        }

        // 4 smooth cubic spline boundary curves (cached)
        constexpr DragKind kEdges[4] = {
            DragKind::TopSpline, DragKind::BotSpline, DragKind::LeftSpline, DragKind::RightSpline
        };
        for (size_t e = 0; e < 4; ++e) {
            const auto* sp = splineForKind(kEdges[e]);
            if (!sp || sp->size() < 2) continue;
            guik::Vec2F prev = normToScreen(m_curveSamples[e][0]);
            for (int i = 1; i <= kCurveSamples; ++i) {
                const guik::Vec2F cur = normToScreen(m_curveSamples[e][static_cast<size_t>(i)]);
                dl.drawLine(prev, cur, 2.0f, splineCol);
                prev = cur;
            }
        }

        // Preview ghost node when Add-node mode or Ctrl is active and hovering near an edge curve
        if (m_pointerInside && m_dragKind == DragKind::None && (m_addNodeMode || m_ctrlHeld)) {
            DragKind hk = DragKind::None;
            size_t hIdx = 0;
            if (!hitTestHandle(m_hoverPos, hk, hIdx)) {
                DragKind ek = DragKind::None;
                size_t insIdx = 0;
                Vec2f normPt{};
                if (hitTestEdgeCurve(m_hoverPos, ek, insIdx, normPt)) {
                    const auto gp = normToScreen(normPt);
                    dl.drawCircle(gp, 6.0f, guik::Color::fromHex("#FBBF24").withAlpha(0.28f),
                                  guik::Color::fromHex("#FBBF24"), 1.8f);
                }
            }
        }

        // Interior spline pins on all 4 edges (1..size-2)
        for (DragKind ek : kEdges) {
            const auto* sp = splineForKind(ek);
            if (!sp || sp->size() < 3) continue;
            for (size_t i = 1; i + 1 < sp->size(); ++i) {
                const auto pt = normToScreen((*sp)[i]);
                const bool active = (m_dragKind == ek && m_dragIdx == i);
                dl.drawCircle(pt, active ? 6.5f : 5.0f, splineCol, guik::Color::white(), active ? 2.0f : 1.5f);
            }
        }

        // 4 main staff-area corner pins (TL, TR, BR, BL)
        for (size_t i = 0; i < 4; ++i) {
            const auto cp = normToScreen(m_geom.staff_corners[i]);
            const bool active = (m_dragKind == DragKind::Corner && m_dragIdx == i);
            dl.drawCircle(cp, active ? 8.5f : 7.0f, quadCol, guik::Color::white(), 2.0f);
        }

        // Horizontal multi-work split lines (e.g. 400A)
        for (size_t i = 0; i < m_vertSplits.size(); ++i) {
            const float sy = ir.y + m_vertSplits[i] * ir.h;
            dl.drawLine({ir.x - 6.0f, sy}, {ir.right() + 6.0f, sy}, 2.0f, splitCol);
            dl.drawRoundedRect({ir.x + 8.0f, sy - 10.0f, 64.0f, 20.0f}, 4.0f, splitCol);
            dl.drawText({ir.x + 8.0f, sy - 10.0f, 64.0f, 20.0f},
                        "CORTE " + std::to_string(i + 1),
                        guik::Color::white(), 10.0f, guik::FontFamilyKind::UiSans, 600,
                        guik::TextAlignH::Center, guik::TextAlignV::Middle);
        }

        // Automatic 4x magnifier loupe while dragging any corner or spline node!
        if (m_dragKind == DragKind::Corner) {
            drawMagnifierLoupe(dl, theme, m_hoverPos, m_geom.staff_corners[m_dragIdx]);
        } else if (const auto* sp = splineForKind(m_dragKind); sp && m_dragIdx < sp->size()) {
            drawMagnifierLoupe(dl, theme, m_hoverPos, (*sp)[m_dragIdx]);
        }
    }

    if (m_mode == ScanCanvasMode::CleanBrush && m_imgSize.x > 0) {
        // Active brush stroke preview
        if (!m_activeStroke.points.empty()) {
            const guik::Color strokeCol = m_activeStroke.restore_original
                ? guik::Color::fromHex("#22C55E").withAlpha(0.75f)
                : guik::Color::white().withAlpha(0.85f);
            const float rPx = std::max(3.0f, m_activeStroke.radius_norm * std::min(ir.w, ir.h));
            for (size_t i = 0; i < m_activeStroke.points.size(); ++i) {
                const auto p = normToScreen(m_activeStroke.points[i]);
                if (i > 0) dl.drawLine(normToScreen(m_activeStroke.points[i - 1]), p, rPx * 2.0f, strokeCol);
                dl.drawCircle(p, rPx, strokeCol);
            }
        }
        // Live brush ring cursor
        if (m_pointerInside) {
            const float rPx = std::max(3.0f, m_brushRadiusNorm * std::min(ir.w, ir.h));
            dl.drawCircle(m_hoverPos, rPx, guik::Color::transparent(), theme.color.accent.primary, 1.5f);
        }
    }

    // Minimal HUD pill bottom-left
    const std::string zoomTxt = std::to_string(static_cast<int>(std::lround(m_zoom * 100.0f))) + "%";
    const guik::RectF hud{b.x + 12.0f, b.bottom() - 32.0f, 62.0f, 22.0f};
    dl.drawRoundedRect(hud, 5.0f, theme.color.bg.surface.withAlpha(0.86f), theme.color.border.subtle, 1.0f);
    dl.drawText(hud, zoomTxt, theme.color.text.primary, 11.0f, guik::FontFamilyKind::DisplayMono, 500,
                guik::TextAlignH::Center, guik::TextAlignV::Middle);

    dl.popClip();
}

} // namespace sss
