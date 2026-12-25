#include "ui/views/OutputCleanWorkspaceView.h"
#include "common/I18n.h"
#include "core/BatchRunner.h"
#include "engine/RestoreAutoMasks.h"
#include "engine/StaffCylindricalDewarp.h"
#include "ui/AppController.h"
#include "ui/views/UiConstants.h"

#include <algorithm>
#include <span>

namespace sss {

OutputCleanWorkspaceView::OutputCleanWorkspaceView(guik::ApplicationContext& app,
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

    m_xrayBtn = header->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_xrayBtn->style().width = 200.0f;
    m_xrayBtn->style().height = 28.0f;
    m_xrayBtn->onClick.connect([this]() { toggleCheckLayerXRay(); });

    m_toolHintLbl = header->emplaceChild<guik::Label>("", &app);
    m_toolHintLbl->setFontSize(12.0f);
    m_toolHintLbl->setMuted(true);
    m_toolHintLbl->style().flex_grow = 1.0f;

    m_brushSizeStep = header->emplaceChild<guik::InputStepper>(&app);
    m_brushSizeStep->setRange(4.0, 60.0, 2.0);
    m_brushSizeStep->setValue(12.0, false);
    m_brushSizeStep->setSuffix(" px");
    m_brushSizeStep->style().width = 112.0f;
    m_brushSizeStep->style().height = 28.0f;
    m_brushSizeStep->onValueChanged.connect([this](double v, double) {
        m_canvas->setBrushRadiusNorm(static_cast<float>(v / 1000.0));
    });

    m_clearRetouchBtn = header->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_clearRetouchBtn->style().width = 118.0f;
    m_clearRetouchBtn->style().height = 28.0f;
    m_clearRetouchBtn->onClick.connect([this]() {
        m_ctrl.clearRetouchStrokesOnSelected();
        rebuildPreviewTexture(true);
    });

    m_resetZoomBtn = header->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_resetZoomBtn->style().width = 112.0f;
    m_resetZoomBtn->style().height = 28.0f;
    m_resetZoomBtn->onClick.connect([this]() { m_canvas->resetView(); });

    m_canvas = leftCol->emplaceChild<InteractiveScanCanvas>(&app);
    m_canvas->setMode(ScanCanvasMode::CleanBrush);
    m_canvas->setBrushRadiusNorm(0.012f);
    m_canvas->onBrushStrokeCommitted.connect([this](const RetouchStroke& st) {
        m_ctrl.addRetouchStrokeToSelected(st);
        const auto* p = m_ctrl.selectedPage();
        if (p && !m_cachedCleanGray.empty() && !m_cachedNormalized.empty() &&
            m_cachedPageId == p->id && m_cachedGeomRev == m_ctrl.geometryRevision()) {
            applyRetouchStrokes(m_cachedCleanGray, m_cachedNormalized, std::span<const RetouchStroke>(&st, 1));
            m_cachedRestRev = m_ctrl.restorationRevision();
            rebuildPreviewTexture(false);
        } else {
            rebuildPreviewTexture(true);
        }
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

    // Right Inspector (clean & automatic, matching ScanTailor + Musica Brasilis workflow)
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

    m_modeLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_modeLbl->setFontSize(12.0f);
    m_modeLbl->setMuted(true);

    m_modeSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_modeSeg->style().height = 30.0f;
    m_modeSeg->onSelectionChanged.connect([this](size_t) {
        if (!m_syncing) pushRestorationFromControls();
    });

    m_algoLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_algoLbl->setFontSize(12.0f);
    m_algoLbl->setMuted(true);

    m_algoSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_algoSeg->style().height = 30.0f;
    m_algoSeg->onSelectionChanged.connect([this](size_t) {
        if (!m_syncing) pushRestorationFromControls();
    });

    m_dpiLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_dpiLbl->setFontSize(12.0f);
    m_dpiLbl->setMuted(true);
    m_dpiLbl->style().margin = {6.0f, 0.0f, 0.0f, 0.0f};

    m_dpiSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_dpiSeg->setSegments({"300 DPI", "600 DPI"});
    m_dpiSeg->style().height = 30.0f;
    m_dpiSeg->onSelectionChanged.connect([this](size_t) {
        if (!m_syncing) pushRestorationFromControls();
    });

    m_intensitySlider = scroll->emplaceChild<guik::Slider>(&app);
    m_intensitySlider->setRange(0.0, 100.0, 1.0);
    m_intensitySlider->setValueSuffix("%");
    m_intensitySlider->setDecimals(0);
    m_intensitySlider->style().height = 46.0f;
    m_intensitySlider->onValueCommitted.connect([this](double) {
        if (!m_syncing) pushRestorationFromControls();
    });

    m_masksLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_masksLbl->setFontSize(12.0f);
    m_masksLbl->setMuted(true);
    m_masksLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    m_marginMaskChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    m_intersysMaskChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    m_despeckleChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    auto onMaskToggle = [this](guik::CheckState) {
        if (!m_syncing) pushRestorationFromControls();
    };
    m_marginMaskChk->onValueChanged.connect(onMaskToggle);
    m_intersysMaskChk->onValueChanged.connect(onMaskToggle);
    m_despeckleChk->onValueChanged.connect(onMaskToggle);

    m_applyBatchBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_applyBatchBtn->style().height = 30.0f;
    m_applyBatchBtn->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};
    m_applyBatchBtn->onClick.connect([this]() {
        if (const auto* p = m_ctrl.selectedPage()) m_ctrl.applyRestorationToBatch(p->restoration);
    });

    auto* footer = rightPanel->emplaceChild<guik::Widget>(&app);
    footer->style().flex_shrink = 0.0f;
    footer->style().padding = {ui::kActionFooterPadTop, ui::kActionFooterPadSide,
                               ui::kActionFooterPadBottom, ui::kActionFooterPadSide};
    m_nextBtn = footer->emplaceChild<guik::Button>("", guik::ButtonVariant::Primary, &app);
    m_nextBtn->style().height = ui::kActionFooterButtonHeight;
    m_nextBtn->onClick.connect([this]() { if (m_onNext) m_onNext(); });

    refreshTexts();
}

OutputCleanWorkspaceView::~OutputCleanWorkspaceView() {
    releasePreviewTexture();
}

void OutputCleanWorkspaceView::releasePreviewTexture() {
    if (m_previewTex != 0 && m_app.renderer()) {
        m_app.renderer()->destroyTexture(m_previewTex);
        m_previewTex = 0;
    }
}

void OutputCleanWorkspaceView::setActive(bool active) {
    m_active = active;
    m_root->setVisible(active);
    if (active) syncFromController();
}

void OutputCleanWorkspaceView::toggleCheckLayerXRay() {
    m_checkLayer = !m_checkLayer;
    m_xrayBtn->setVariant(m_checkLayer ? guik::ButtonVariant::Primary : guik::ButtonVariant::Outline);
    rebuildPreviewTexture(false);
}

void OutputCleanWorkspaceView::adjustBrushRadius(float delta) {
    const float next = std::clamp(m_canvas->brushRadiusNorm() + delta, 0.004f, 0.060f);
    m_canvas->setBrushRadiusNorm(next);
    m_brushSizeStep->setValue(static_cast<double>(next * 1000.0f), false);
}

void OutputCleanWorkspaceView::refreshTexts() {
    m_syncing = true;
    m_xrayBtn->setLabel(tr("Clean", "Check Layer (X-Ray) [C]"));
    m_toolHintLbl->setText(tr("Clean", "Brush: Clean (Alt=Restore, Shift=Line)"));
    m_clearRetouchBtn->setLabel(tr("Clean", "Clear retouch"));
    m_resetZoomBtn->setLabel(tr("Clean", "Reset zoom"));
    m_modeLbl->setText(tr("Clean", "Color mode"));
    m_modeSeg->setSegments({
        tr("Clean", "Grayscale"),
        tr("Clean", "B&W"),
        tr("Clean", "Mixed")
    });
    m_algoLbl->setText(tr("Clean", "Binarization"));
    m_algoSeg->setSegments({tr("Clean", "Sauvola"), tr("Clean", "Wolf")});
    m_dpiLbl->setText(tr("Clean", "Resolution"));
    m_intensitySlider->setLabel(tr("Clean", "Intensity"));
    m_masksLbl->setText(tr("Clean", "Automatic masks"));
    m_marginMaskChk->setLabel(tr("Clean", "Clean outer margins & spine"));
    m_intersysMaskChk->setLabel(tr("Clean", "Clean inter-system corridors"));
    m_despeckleChk->setLabel(tr("Clean", "Auto-despeckle isolated noise"));
    m_applyBatchBtn->setLabel(tr("Clean", "Apply mode to batch"));
    m_nextBtn->setLabel(tr("Clean", "Review & Export →"));
    m_syncing = false;
}

void OutputCleanWorkspaceView::pushRestorationFromControls() {
    const auto* p = m_ctrl.selectedPage();
    if (!p) return;
    RestorationParams r = p->restoration;
    r.color_mode = static_cast<OutputColorMode>(std::min<size_t>(m_modeSeg->selectedIndex(), 2));
    r.bw_algo = static_cast<BwAlgorithm>(std::min<size_t>(m_algoSeg->selectedIndex(), 1));
    r.target_dpi = (m_dpiSeg->selectedIndex() == 1) ? 600 : 300;
    r.intensity = static_cast<float>(m_intensitySlider->value() / 100.0);
    r.auto_margin_clean = (m_marginMaskChk->checkState() == guik::CheckState::Checked);
    r.auto_intersystem_clean = (m_intersysMaskChk->checkState() == guik::CheckState::Checked);
    r.auto_despeckle = (m_despeckleChk->checkState() == guik::CheckState::Checked);
    m_ctrl.updateSelectedRestoration(r, "Update restoration");
    rebuildPreviewTexture(true);
}

void OutputCleanWorkspaceView::syncFilmstrip() {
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
        items.push_back(std::move(it));
    }
    m_filmstrip->setItems(std::move(items));
    m_filmstrip->setSelectedId(m_ctrl.selectedPageId(), false);
    m_syncing = false;
    requestVisibleThumbs(0, std::min(pages.size(), ui::kInitialThumbPrefetch));
}

void OutputCleanWorkspaceView::syncFromController() {
    m_syncing = true;
    const auto* p = m_ctrl.selectedPage();
    if (p) {
        const auto& r = p->restoration;
        m_modeSeg->setSelectedIndex(static_cast<size_t>(r.color_mode), false);
        m_algoSeg->setSelectedIndex(static_cast<size_t>(r.bw_algo), false);
        const bool showAlgo = (r.color_mode != OutputColorMode::NormalizedGrayscale);
        m_algoLbl->setVisible(showAlgo);
        m_algoSeg->setVisible(showAlgo);
        m_dpiSeg->setSelectedIndex(r.target_dpi >= 450 ? 1 : 0, false);
        m_intensitySlider->setValue(static_cast<double>(r.intensity * 100.0f), false);
        m_marginMaskChk->setCheckState(r.auto_margin_clean ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
        m_intersysMaskChk->setCheckState(r.auto_intersystem_clean ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
        m_despeckleChk->setCheckState(r.auto_despeckle ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
        m_filmstrip->setSelectedId(p->id, false);
    }
    m_syncing = false;
    if (m_active) {
        const bool stale = p && (p->id != m_cachedPageId ||
                                 m_cachedGeomRev != m_ctrl.geometryRevision() ||
                                 m_cachedRestRev != m_ctrl.restorationRevision());
        rebuildPreviewTexture(stale);
    }
}

void OutputCleanWorkspaceView::rebuildPreviewTexture(bool forceRecompute) {
    const auto* p = m_ctrl.selectedPage();
    if (!p || !m_app.renderer()) {
        releasePreviewTexture();
        m_canvas->setImageTexture(0, {0, 0});
        m_cachedPageId = 0;
        m_cachedGeomRev = 0;
        m_cachedRestRev = 0;
        m_cachedDewarped = {};
        m_cachedNormalized = {};
        m_cachedCleanGray = {};
        return;
    }
    const uint64_t geomRev = m_ctrl.geometryRevision();
    const uint64_t restRev = m_ctrl.restorationRevision();
    const bool needDewarp = (m_cachedPageId != p->id) ||
                            (m_cachedGeomRev != geomRev) ||
                            m_cachedDewarped.empty();
    const bool needRestore = forceRecompute || needDewarp ||
                             (m_cachedRestRev != restRev) ||
                             m_cachedCleanGray.empty();
    if (needDewarp) {
        const auto* src = m_ctrl.session().findSource(p->source_id);
        if (!src) return;
        const ImageBuffer upright = loadUprightPageSource(*src, p->half_index);
        if (upright.empty()) return;
        m_cachedDewarped = dewarpPage(upright, p->geometry, p->restoration.target_dpi, 1280);
        m_cachedPageId = p->id;
        m_cachedGeomRev = geomRev;
    }
    if (needRestore) {
        auto rendered = restoreAndCleanPage(m_cachedDewarped, p->restoration, p->retouch_strokes);
        m_cachedCleanGray = std::move(rendered.clean_gray_or_bw);
        m_cachedNormalized = std::move(rendered.normalized_unmasked);
        m_cachedRestRev = restRev;
    }
    if (m_cachedCleanGray.empty()) return;

    const ImageBuffer rgba = m_checkLayer ? renderCheckLayerXRay(m_cachedCleanGray)
                                          : m_cachedCleanGray.toRgba8();
    releasePreviewTexture();
    m_previewTex = m_app.renderer()->createTextureRgba8(
        rgba.width, rgba.height, std::span<const uint8_t>(rgba.pixels.data(), rgba.pixels.size()));
    m_canvas->setImageTexture(m_previewTex, {rgba.width, rgba.height});
}

void OutputCleanWorkspaceView::requestVisibleThumbs(size_t first, size_t last) {
    const auto pages = m_ctrl.filteredPages();
    const size_t end = std::min(pages.size(), last + 4);
    for (size_t i = first; i < end; ++i) {
        const auto* p = pages[i];
        const auto* s = m_ctrl.session().findSource(p->source_id);
        if (s && !s->is_duplicate_skipped) m_thumbCache.requestThumbnail(p->id, *s, p->half_index);
    }
}

} // namespace sss
