#include "ui/views/GeometryWorkspaceView.h"
#include "common/I18n.h"
#include "core/BatchRunner.h"
#include "engine/StaffCylindricalDewarp.h"
#include "ui/AppController.h"
#include "ui/views/UiConstants.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace sss {

GeometryWorkspaceView::GeometryWorkspaceView(guik::ApplicationContext& app,
                                             guik::Widget* parent,
                                             AppController& controller,
                                             AsyncThumbnailCache& sharedCache,
                                             std::function<void()> onNextWorkspace)
    : m_app(app)
    , m_ctrl(controller)
    , m_thumbCache(sharedCache)
    , m_onNext(std::move(onNextWorkspace)) {
    m_root = parent->emplaceChild<guik::Widget>(&app);
    m_root->style().direction = guik::FlexDirection::Row;
    m_root->style().flex_grow = 1.0f;
    m_root->style().min_height = 0.0f;
    m_root->style().min_width = 0.0f;
    m_root->setVisible(false);

    auto* leftCol = m_root->emplaceChild<guik::Widget>(&app);
    leftCol->style().direction = guik::FlexDirection::Column;
    leftCol->style().flex_grow = 1.0f;
    leftCol->style().min_height = 0.0f;
    leftCol->style().min_width = 0.0f;

    auto* header = leftCol->emplaceChild<guik::Container>(&app);
    header->setVariant(guik::ContainerVariant::Surface);
    header->style().height = 42.0f;
    header->style().flex_shrink = 0.0f;
    header->style().direction = guik::FlexDirection::Row;
    header->style().align_items = guik::AlignItems::Center;
    header->style().padding = {4.0f, 12.0f, 4.0f, 14.0f};
    header->style().gap = 8.0f;

    m_pageLbl = header->emplaceChild<guik::Label>("", &app);
    m_pageLbl->setFontWeight(600);
    m_pageLbl->style().flex_grow = 1.0f;

    m_toggleDewarpBtn = header->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_toggleDewarpBtn->style().width = 166.0f;
    m_toggleDewarpBtn->style().height = 28.0f;
    m_toggleDewarpBtn->onClick.connect([this]() {
        m_showDewarped = !m_showDewarped;
        m_toggleDewarpBtn->setVariant(m_showDewarped ? guik::ButtonVariant::Primary : guik::ButtonVariant::Outline);
        m_canvas->setShowHandles(!m_showDewarped);
        reloadCanvasTexture();
    });

    m_resetZoomBtn = header->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_resetZoomBtn->style().width = 120.0f;
    m_resetZoomBtn->style().height = 28.0f;
    m_resetZoomBtn->onClick.connect([this]() { m_canvas->resetView(); });

    m_canvas = leftCol->emplaceChild<InteractiveScanCanvas>(&app);
    m_canvas->setMode(ScanCanvasMode::Geometry);
    m_canvas->onGeometryCommitted.connect([this](const PageGeometry& g) {
        m_ctrl.updateSelectedGeometry(g, true, "Adjust staff corners");
        m_loadedPageId = 0; // Force refresh if previewing dewarped
        if (m_showDewarped) reloadCanvasTexture();
    });
    m_canvas->onVerticalSplitCommitted.connect([this](size_t idx, float yNorm) {
        m_ctrl.moveVerticalSplitOnSelected(idx, yNorm);
    });

    m_filmstrip = leftCol->emplaceChild<guik::ThumbnailGrid>(&app);
    m_filmstrip->setLayoutMode(guik::ThumbnailLayoutMode::Filmstrip);
    m_filmstrip->style().height = 104.0f;
    m_filmstrip->style().flex_shrink = 0.0f;
    m_filmstrip->setCellSize(96.0f, 84.0f);
    m_filmstrip->onSelectionChanged.connect([this](uint64_t id) {
        if (!m_syncing && id != 0) m_ctrl.setSelectedPageId(id);
    });
    m_filmstrip->onVisibleRangeChanged.connect([this](size_t first, size_t last) {
        requestVisibleThumbs(first, last);
    });
    m_thumbCache.onThumbnailReady.connect([this](uint64_t id, guik::TextureHandle tex, guik::Vec2I pxSize) {
        m_filmstrip->setItemTexture(id, tex, pxSize);
    });

    // Right Inspector
    auto* rightPanel = m_root->emplaceChild<guik::Container>(&app);
    rightPanel->setVariant(guik::ContainerVariant::Surface);
    rightPanel->style().width = ui::kInspectorPanelWidth;
    rightPanel->style().min_height = 0.0f;
    rightPanel->style().direction = guik::FlexDirection::Column;

    auto* scroll = rightPanel->emplaceChild<guik::ScrollView>(&app);
    scroll->style().flex_grow = 1.0f;
    scroll->style().min_height = 0.0f;
    scroll->style().direction = guik::FlexDirection::Column;
    scroll->style().padding = guik::Insets::all(14.0f);
    scroll->style().gap = 10.0f;

    m_hintLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_hintLbl->setFontSize(12.0f);
    m_hintLbl->setMuted(true);
    m_hintLbl->setWordWrap(true);

    m_redetectBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Secondary, &app);
    m_redetectBtn->style().height = 32.0f;
    m_redetectBtn->onClick.connect([this]() {
        m_ctrl.redetectSelectedGeometry();
        m_loadedPageId = 0;
        reloadCanvasTexture();
    });

    m_nodesLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_nodesLbl->setFontSize(12.0f);
    m_nodesLbl->setMuted(true);
    m_nodesLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    m_addNodeBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_addNodeBtn->style().height = 30.0f;
    m_addNodeBtn->onClick.connect([this]() {
        const bool next = !m_canvas->addNodeMode();
        m_canvas->setAddNodeMode(next);
        m_addNodeBtn->setVariant(next ? guik::ButtonVariant::Primary : guik::ButtonVariant::Outline);
        m_addNodeBtn->setLabel(next ? tr("Geometry", "Adding node… (click edge)")
                                    : tr("Geometry", "Add node (click curve)"));
    });

    auto* nodesRow = scroll->emplaceChild<guik::Widget>(&app);
    nodesRow->style().direction = guik::FlexDirection::Row;
    nodesRow->style().gap = 8.0f;

    m_subdivideBtn = nodesRow->emplaceChild<guik::Button>("", guik::ButtonVariant::Secondary, &app);
    m_subdivideBtn->style().flex_grow = 1.0f;
    m_subdivideBtn->style().height = 30.0f;
    m_subdivideBtn->onClick.connect([this]() {
        const auto* p = m_ctrl.selectedPage();
        if (!p) return;
        PageGeometry g = p->geometry;
        subdividePageSplines(g, kMaxEdgeSplineNodes);
        m_ctrl.updateSelectedGeometry(g, true, "Subdivide curve nodes");
        m_canvas->setGeometry(g);
        if (m_showDewarped) { m_loadedPageId = 0; reloadCanvasTexture(); }
    });

    m_resetCurvesBtn = nodesRow->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_resetCurvesBtn->style().flex_grow = 1.0f;
    m_resetCurvesBtn->style().height = 30.0f;
    m_resetCurvesBtn->onClick.connect([this]() {
        const auto* p = m_ctrl.selectedPage();
        if (!p) return;
        PageGeometry g = p->geometry;
        resetSplinesLinearFromCorners(g, kDefaultEdgeSplineNodes);
        m_ctrl.updateSelectedGeometry(g, true, "Reset edge curves");
        m_canvas->setGeometry(g);
        if (m_showDewarped) { m_loadedPageId = 0; reloadCanvasTexture(); }
    });

    m_marginLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_marginLbl->setFontSize(12.0f);
    m_marginLbl->setMuted(true);
    m_marginLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    auto makeMarginRow = [&](guik::InputStepper*& a, guik::InputStepper*& b) {
        auto* row = scroll->emplaceChild<guik::Widget>(&m_app);
        row->style().direction = guik::FlexDirection::Row;
        row->style().gap = 8.0f;
        a = row->emplaceChild<guik::InputStepper>(&m_app);
        a->setRange(0.0, 35.0, 1.0);
        a->setSuffix(" mm");
        a->style().flex_grow = 1.0f;
        a->style().height = 34.0f;
        b = row->emplaceChild<guik::InputStepper>(&m_app);
        b->setRange(0.0, 35.0, 1.0);
        b->setSuffix(" mm");
        b->style().flex_grow = 1.0f;
        b->style().height = 34.0f;
    };
    makeMarginRow(m_topMm, m_botMm);
    makeMarginRow(m_leftMm, m_rightMm);

    auto onMarginChanged = [this](double) {
        if (m_syncing) return;
        const auto* p = m_ctrl.selectedPage();
        if (!p) return;
        PageGeometry g = p->geometry;
        g.margin_top_mm = static_cast<float>(m_topMm->value());
        g.margin_right_mm = static_cast<float>(m_rightMm->value());
        g.margin_bottom_mm = static_cast<float>(m_botMm->value());
        g.margin_left_mm = static_cast<float>(m_leftMm->value());
        m_ctrl.updateSelectedGeometry(g, true, "Adjust margins");
        if (m_showDewarped) { m_loadedPageId = 0; reloadCanvasTexture(); }
    };
    m_topMm->onValueCommitted.connect(onMarginChanged);
    m_botMm->onValueCommitted.connect(onMarginChanged);
    m_leftMm->onValueCommitted.connect(onMarginChanged);
    m_rightMm->onValueCommitted.connect(onMarginChanged);

    m_applyMarginsBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_applyMarginsBtn->style().height = 30.0f;
    m_applyMarginsBtn->onClick.connect([this]() {
        m_ctrl.applyMarginsToBatch(static_cast<float>(m_topMm->value()),
                                   static_cast<float>(m_rightMm->value()),
                                   static_cast<float>(m_botMm->value()),
                                   static_cast<float>(m_leftMm->value()));
    });

    m_splitsLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_splitsLbl->setFontSize(12.0f);
    m_splitsLbl->setMuted(true);
    m_splitsLbl->style().margin = {10.0f, 0.0f, 0.0f, 0.0f};

    m_addSplitBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Secondary, &app);
    m_addSplitBtn->style().height = 30.0f;
    m_addSplitBtn->onClick.connect([this]() {
        const auto* p = m_ctrl.selectedPage();
        const float nextY = p ? std::clamp(0.25f + 0.22f * static_cast<float>(p->vertical_splits_y.size()), 0.15f, 0.85f) : 0.50f;
        m_ctrl.addVerticalSplitToSelected(nextY);
    });

    m_clearSplitsBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_clearSplitsBtn->style().height = 30.0f;
    m_clearSplitsBtn->onClick.connect([this]() { m_ctrl.clearVerticalSplitsOnSelected(); });

    auto* footer = rightPanel->emplaceChild<guik::Widget>(&app);
    footer->style().flex_shrink = 0.0f;
    footer->style().padding = {ui::kActionFooterPadTop, ui::kActionFooterPadSide,
                               ui::kActionFooterPadBottom, ui::kActionFooterPadSide};
    m_nextBtn = footer->emplaceChild<guik::Button>("", guik::ButtonVariant::Primary, &app);
    m_nextBtn->style().height = ui::kActionFooterButtonHeight;
    m_nextBtn->onClick.connect([this]() { if (m_onNext) m_onNext(); });

    refreshTexts();
}

GeometryWorkspaceView::~GeometryWorkspaceView() {
    releasePreviewTexture();
}

void GeometryWorkspaceView::releasePreviewTexture() {
    if (m_previewTex != 0 && m_app.renderer()) {
        m_app.renderer()->destroyTexture(m_previewTex);
        m_previewTex = 0;
    }
}

void GeometryWorkspaceView::setActive(bool active) {
    m_active = active;
    m_root->setVisible(active);
    if (active) {
        syncFromController();
    }
}

void GeometryWorkspaceView::refreshTexts() {
    m_toggleDewarpBtn->setLabel(tr("Geometry", "Dewarped preview"));
    m_resetZoomBtn->setLabel(tr("Geometry", "Reset zoom"));
    m_hintLbl->setText(tr("Geometry", "Drag 4 corners onto the staff area; drag mid-spline pins to flatten book bow."));
    m_redetectBtn->setLabel(tr("Geometry", "Auto-detect geometry"));
    m_nodesLbl->setText(tr("Geometry", "Curve nodes"));
    m_addNodeBtn->setLabel(m_canvas->addNodeMode() ? tr("Geometry", "Adding node… (click edge)")
                                                   : tr("Geometry", "Add node (click curve)"));
    m_subdivideBtn->setLabel(tr("Geometry", "Subdivide (+)"));
    m_resetCurvesBtn->setLabel(tr("Geometry", "Straighten edges"));
    m_marginLbl->setText(tr("Geometry", "Page margins (mm)"));
    m_topMm->setLabel(tr("Geometry", "Top"));
    m_botMm->setLabel(tr("Geometry", "Bottom"));
    m_leftMm->setLabel(tr("Geometry", "Left"));
    m_rightMm->setLabel(tr("Geometry", "Right"));
    m_applyMarginsBtn->setLabel(tr("Geometry", "Apply margins to batch"));
    m_splitsLbl->setText(tr("Geometry", "Multi-work vertical splits"));
    m_addSplitBtn->setLabel(tr("Geometry", "Add horizontal cut"));
    m_clearSplitsBtn->setLabel(tr("Geometry", "Clear cuts"));
    m_nextBtn->setLabel(tr("Geometry", "Clean & Restore →"));
}

void GeometryWorkspaceView::syncFilmstrip() {
    m_syncing = true;
    const auto pages = m_ctrl.filteredPages();
    std::vector<guik::ThumbnailItem> items;
    items.reserve(pages.size());
    for (const auto* p : pages) {
        guik::ThumbnailItem it;
        it.id = p->id;
        it.filename = p->display_name;
        it.texture = m_thumbCache.getTexture(p->id);
        it.texture_size = m_thumbCache.getSize(p->id);
        if (p->geometry.flagged_for_review) it.badge_text = "!";
        items.push_back(std::move(it));
    }
    m_filmstrip->setItems(std::move(items));
    m_filmstrip->setSelectedId(m_ctrl.selectedPageId(), false);
    m_syncing = false;
    requestVisibleThumbs(0, std::min(pages.size(), ui::kInitialThumbPrefetch));
}

void GeometryWorkspaceView::syncFromController() {
    m_syncing = true;
    const auto* p = m_ctrl.selectedPage();
    if (p) {
        m_pageLbl->setText(p->display_name);
        m_canvas->setGeometry(p->geometry);
        m_canvas->setVerticalSplits(p->vertical_splits_y);
        m_topMm->setValue(p->geometry.margin_top_mm, false);
        m_rightMm->setValue(p->geometry.margin_right_mm, false);
        m_botMm->setValue(p->geometry.margin_bottom_mm, false);
        m_leftMm->setValue(p->geometry.margin_left_mm, false);
        m_filmstrip->setSelectedId(p->id, false);
    } else {
        m_pageLbl->setText("");
    }
    m_syncing = false;
    if (m_active) reloadCanvasTexture();
}

void GeometryWorkspaceView::reloadCanvasTexture() {
    const auto* p = m_ctrl.selectedPage();
    const auto* s = m_ctrl.selectedSource();
    if (!p || !s || !m_app.renderer()) {
        releasePreviewTexture();
        m_canvas->setImageTexture(0, {0, 0});
        m_loadedPageId = 0;
        return;
    }
    if (m_loadedPageId == p->id && m_loadedDewarped == m_showDewarped &&
        (!m_showDewarped || m_loadedGeomRev == m_ctrl.geometryRevision()) &&
        m_previewTex != 0) return;

    const ImageBuffer upright = loadUprightPageSource(*s, p->half_index);
    if (upright.empty()) return;

    ImageBuffer viewImg = m_showDewarped
        ? dewarpPage(upright, p->geometry, p->restoration.target_dpi, 1280)
        : upright.resizeArea(std::min(1280, upright.width),
                             std::max(64, static_cast<int32_t>(std::lround(static_cast<double>(upright.height) *
                                                                           std::min(1280, upright.width) / upright.width))));
    const ImageBuffer rgba = viewImg.toRgba8();
    releasePreviewTexture();
    m_previewTex = m_app.renderer()->createTextureRgba8(
        rgba.width, rgba.height, std::span<const uint8_t>(rgba.pixels.data(), rgba.pixels.size()));
    m_canvas->setImageTexture(m_previewTex, {rgba.width, rgba.height});
    m_loadedPageId = p->id;
    m_loadedGeomRev = m_ctrl.geometryRevision();
    m_loadedDewarped = m_showDewarped;
}

void GeometryWorkspaceView::requestVisibleThumbs(size_t first, size_t last) {
    const auto pages = m_ctrl.filteredPages();
    const size_t end = std::min(pages.size(), last + 4);
    for (size_t i = first; i < end; ++i) {
        const auto* p = pages[i];
        const auto* s = m_ctrl.session().findSource(p->source_id);
        if (s && !s->is_duplicate_skipped) m_thumbCache.requestThumbnail(p->id, *s, p->half_index);
    }
}

} // namespace sss
