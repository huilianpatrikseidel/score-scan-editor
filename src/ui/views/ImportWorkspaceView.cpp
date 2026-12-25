#include "ui/views/ImportWorkspaceView.h"
#include "common/I18n.h"
#include "ui/AppController.h"
#include "ui/views/UiConstants.h"

#include <algorithm>
#include <vector>

namespace sss {

ImportWorkspaceView::ImportWorkspaceView(guik::ApplicationContext& app,
                                         guik::Widget* parent,
                                         AppController& controller,
                                         AsyncThumbnailCache& sharedCache,
                                         std::function<void()> onNextWorkspace)
    : m_ctrl(controller)
    , m_thumbCache(sharedCache)
    , m_onNext(std::move(onNextWorkspace)) {
    m_root = parent->emplaceChild<guik::Widget>(&app);
    m_root->style().direction = guik::FlexDirection::Row;
    m_root->style().flex_grow = 1.0f;
    m_root->style().min_height = 0.0f;
    m_root->style().min_width = 0.0f;

    // Left: FilterBar + ThumbnailGrid
    auto* leftCol = m_root->emplaceChild<guik::Widget>(&app);
    leftCol->style().direction = guik::FlexDirection::Column;
    leftCol->style().flex_grow = 1.0f;
    leftCol->style().min_height = 0.0f;
    leftCol->style().min_width = 0.0f;

    auto* filterBar = leftCol->emplaceChild<guik::Container>(&app);
    filterBar->setVariant(guik::ContainerVariant::Surface);
    filterBar->style().height = 46.0f;
    filterBar->style().flex_shrink = 0.0f;
    filterBar->style().direction = guik::FlexDirection::Row;
    filterBar->style().align_items = guik::AlignItems::Center;
    filterBar->style().padding = {6.0f, 12.0f, 6.0f, 12.0f};
    filterBar->style().gap = 10.0f;

    m_searchBox = filterBar->emplaceChild<guik::Textbox>("", &app);
    m_searchBox->setClearable(true);
    m_searchBox->style().width = 210.0f;
    m_searchBox->style().height = 30.0f;
    m_searchBox->onValueChanged.connect([this](std::string_view q) {
        if (!m_syncing) m_ctrl.setSearchQuery(q);
    });
    m_searchBox->onClear.connect([this]() { m_ctrl.setSearchQuery({}); });

    m_filterSeg = filterBar->emplaceChild<guik::SegmentedButton>(&app);
    m_filterSeg->style().width = 340.0f;
    m_filterSeg->style().height = 30.0f;
    m_filterSeg->onSelectionChanged.connect([this](size_t idx) {
        if (!m_syncing) m_ctrl.setFilterMode(static_cast<ImportFilterMode>(std::min<size_t>(idx, 3)));
    });

    m_countLbl = filterBar->emplaceChild<guik::Label>("", &app);
    m_countLbl->setFontSize(12.0f);
    m_countLbl->setMuted(true);
    m_countLbl->setAlign(guik::TextAlignH::Right);
    m_countLbl->style().flex_grow = 1.0f;

    m_grid = leftCol->emplaceChild<guik::ThumbnailGrid>(&app);
    m_grid->style().flex_grow = 1.0f;
    m_grid->style().min_height = 0.0f;
    m_grid->setCellSize(148.0f, 184.0f);
    m_grid->setMultiSelectEnabled(true);
    m_grid->onMultiSelectionChanged.connect([this](const std::vector<uint64_t>& ids) {
        if (!m_syncing) m_ctrl.setSelectedPageIds(ids, m_grid->selectedId());
    });
    m_grid->onVisibleRangeChanged.connect([this](size_t first, size_t last) {
        requestVisibleThumbs(first, last);
    });
    m_thumbCache.onThumbnailReady.connect([this](uint64_t id, guik::TextureHandle tex, guik::Vec2I pxSize) {
        m_grid->setItemTexture(id, tex, pxSize);
    });

    // Right: Fixed 348dp Inspector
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

    m_profileLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_profileLbl->setFontSize(12.0f);
    m_profileLbl->setMuted(true);

    m_profileDrop = scroll->emplaceChild<guik::DropdownList>(&app);
    m_profileDrop->style().height = 32.0f;
    m_profileDrop->onSelectionChanged.connect([this](size_t idx, std::string_view) {
        if (!m_syncing) m_ctrl.setDocumentProfile(static_cast<DocumentProfile>(std::min<size_t>(idx, 2)), false);
    });

    m_applyProfileBtn = scroll->emplaceChild<guik::Button>("", guik::ButtonVariant::Secondary, &app);
    m_applyProfileBtn->style().height = 30.0f;
    m_applyProfileBtn->onClick.connect([this]() {
        m_ctrl.setDocumentProfile(m_ctrl.session().profile, true);
    });

    m_rotLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_rotLbl->setFontSize(12.0f);
    m_rotLbl->setMuted(true);
    m_rotLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    m_rotSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_rotSeg->setSegments({"0°", "90°", "180°", "270°"});
    m_rotSeg->style().height = 30.0f;
    m_rotSeg->onSelectionChanged.connect([this](size_t idx) {
        if (!m_syncing) m_ctrl.setSelectedRotation(static_cast<int>(idx) * 90);
    });

    m_splitLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_splitLbl->setFontSize(12.0f);
    m_splitLbl->setMuted(true);
    m_splitLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    m_splitSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_splitSeg->style().height = 30.0f;
    m_splitSeg->onSelectionChanged.connect([this](size_t idx) {
        if (!m_syncing) m_ctrl.setSelectedSplitMode(static_cast<PageSplitMode>(std::min<size_t>(idx, 2)));
    });

    m_spineStep = scroll->emplaceChild<guik::InputStepper>(&app);
    m_spineStep->setRange(35.0, 65.0, 0.5);
    m_spineStep->setDecimals(1);
    m_spineStep->setSuffix(" %");
    m_spineStep->style().height = 34.0f;
    m_spineStep->onValueCommitted.connect([this](double v) {
        if (!m_syncing) m_ctrl.setSelectedSpineNorm(static_cast<float>(v / 100.0));
    });

    m_workLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_workLbl->setFontSize(12.0f);
    m_workLbl->setMuted(true);
    m_workLbl->style().margin = {8.0f, 0.0f, 0.0f, 0.0f};

    m_startsNewWorkChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    m_startsNewWorkChk->onValueChanged.connect([this](guik::CheckState st) {
        if (!m_syncing) m_ctrl.setSelectedWorkGrouping(st == guik::CheckState::Checked, m_workSlugBox->text());
    });

    m_workSlugBox = scroll->emplaceChild<guik::Textbox>("", &app);
    m_workSlugBox->style().height = 32.0f;
    m_workSlugBox->onValueCommitted.connect([this](std::string_view t) {
        if (!m_syncing) m_ctrl.setSelectedWorkGrouping(m_startsNewWorkChk->checkState() == guik::CheckState::Checked, t);
    });

    m_excludeChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    m_excludeChk->onValueChanged.connect([this](guik::CheckState st) {
        if (!m_syncing) m_ctrl.setSelectedExcluded(st == guik::CheckState::Checked);
    });

    // Footer CTA
    auto* footer = rightPanel->emplaceChild<guik::Widget>(&app);
    footer->style().flex_shrink = 0.0f;
    footer->style().padding = {ui::kActionFooterPadTop, ui::kActionFooterPadSide,
                               ui::kActionFooterPadBottom, ui::kActionFooterPadSide};
    m_nextBtn = footer->emplaceChild<guik::Button>("", guik::ButtonVariant::Primary, &app);
    m_nextBtn->style().height = ui::kActionFooterButtonHeight;
    m_nextBtn->onClick.connect([this]() { if (m_onNext) m_onNext(); });

    refreshTexts();
}

void ImportWorkspaceView::refreshTexts() {
    m_syncing = true;
    m_searchBox->setPlaceholder(tr("Import", "Search pages…"));
    m_filterSeg->setSegments({
        tr("Import", "All"),
        tr("Import", "Spreads"),
        tr("Import", "Review"),
        tr("Import", "Duplicates")
    });
    m_profileLbl->setText(tr("Import", "Document profile"));
    m_profileDrop->setOptions({
        tr("Import", "Music score / hymnal"),
        tr("Import", "Manuscript (Musica Brasilis)"),
        tr("Import", "Book / text & index")
    });
    m_applyProfileBtn->setLabel(tr("Import", "Apply profile to all"));
    m_rotLbl->setText(tr("Import", "Source rotation"));
    m_splitLbl->setText(tr("Import", "Page split"));
    m_splitSeg->setSegments({
        tr("Import", "Auto"),
        tr("Import", "Single"),
        tr("Import", "Spread (L|R)")
    });
    m_spineStep->setLabel(tr("Import", "Spine position (%)"));
    m_workLbl->setText(tr("Import", "Work grouping"));
    m_startsNewWorkChk->setLabel(tr("Import", "Starts new work / song"));
    m_workSlugBox->setPlaceholder(tr("Import", "Work slug / title"));
    m_excludeChk->setLabel(tr("Import", "Exclude from export"));
    m_nextBtn->setLabel(tr("Import", "Geometry & Margins →"));
    m_syncing = false;
    syncInspector();
}

void ImportWorkspaceView::syncGridItems() {
    m_syncing = true;
    const auto pages = m_ctrl.filteredPages();
    std::vector<guik::ThumbnailItem> items;
    items.reserve(pages.size());

    int dupCount = 0;
    for (const auto& s : m_ctrl.session().sources) if (s.is_duplicate_skipped) ++dupCount;

    for (const auto* p : pages) {
        const auto* src = m_ctrl.session().findSource(p->source_id);
        guik::ThumbnailItem it;
        it.id = p->id;
        it.filename = p->display_name;
        it.texture = m_thumbCache.getTexture(p->id);
        it.texture_size = m_thumbCache.getSize(p->id);
        if (src && src->is_spread_detected) it.badge_text = (p->half_index == 0) ? "L" : "R";
        else if (src && src->rotation_cw != 0) it.badge_text = std::to_string(src->rotation_cw) + "°";
        if (p->geometry.flagged_for_review) {
            it.left_badge_text = "!";
            it.secondary_text = tr("Import", "Review");
            it.secondary_color = guik::Color::fromHex("#F59E0B");
        } else if (p->starts_new_work) {
            it.left_badge_text = "♪";
            it.secondary_text = p->work_slug_or_title;
        }
        items.push_back(std::move(it));
    }

    m_grid->setItems(std::move(items));
    m_grid->setSelectedIds(m_ctrl.selectedPageIds(), m_ctrl.selectedPageId(), false);

    std::string cnt = trn("App", "%n page(s)", static_cast<int>(pages.size()));
    if (dupCount > 0) cnt += " · " + trn("App", "%n duplicate skipped", dupCount);
    m_countLbl->setText(cnt);
    m_syncing = false;

    requestVisibleThumbs(0, std::min(pages.size(), ui::kInitialThumbPrefetch));
}

void ImportWorkspaceView::syncInspector() {
    m_syncing = true;
    m_filterSeg->setSelectedIndex(static_cast<size_t>(m_ctrl.filterMode()), false);
    m_profileDrop->setSelectedIndex(static_cast<size_t>(m_ctrl.session().profile), false);

    const auto* p = m_ctrl.selectedPage();
    const auto* s = m_ctrl.selectedSource();
    if (p && s) {
        m_rotSeg->setSelectedIndex(static_cast<size_t>((s->rotation_cw / 90) % 4), false);
        m_splitSeg->setSelectedIndex(static_cast<size_t>(s->split_mode), false);
        m_spineStep->setValue(static_cast<double>(s->spine_x_norm * 100.0f), false);
        m_startsNewWorkChk->setCheckState(p->starts_new_work ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
        m_excludeChk->setCheckState(p->excluded ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
        m_workSlugBox->setText(p->work_slug_or_title, false);
    }
    m_syncing = false;
}

void ImportWorkspaceView::requestVisibleThumbs(size_t first, size_t last) {
    const auto pages = m_ctrl.filteredPages();
    const size_t end = std::min(pages.size(), last + 4);
    for (size_t i = first; i < end; ++i) {
        const auto* p = pages[i];
        const auto* s = m_ctrl.session().findSource(p->source_id);
        if (s && !s->is_duplicate_skipped) m_thumbCache.requestThumbnail(p->id, *s, p->half_index);
    }
}

} // namespace sss
