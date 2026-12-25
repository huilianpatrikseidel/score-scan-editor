#include "ui/views/ExportWorkspaceView.h"
#include "common/I18n.h"
#include "core/AppSettings.h"
#include "ui/AppController.h"
#include "ui/views/UiConstants.h"

#include <algorithm>
#include <vector>

namespace sss {

ExportWorkspaceView::ExportWorkspaceView(guik::ApplicationContext& app,
                                         guik::Window* win,
                                         guik::Widget* parent,
                                         AppController& controller,
                                         std::function<void()> onRequestExport,
                                         std::function<void()> onRequestSaveProject)
    : m_app(app)
    , m_win(win)
    , m_ctrl(controller)
    , m_onRequestExport(std::move(onRequestExport))
    , m_onRequestSaveProject(std::move(onRequestSaveProject)) {
    m_root = parent->emplaceChild<guik::Widget>(&app);
    m_root->style().direction = guik::FlexDirection::Row;
    m_root->style().flex_grow = 1.0f;
    m_root->style().min_height = 0.0f;
    m_root->style().min_width = 0.0f;
    m_root->setVisible(false);

    // Left: Virtualized DataTable of planned output documents
    m_table = m_root->emplaceChild<guik::DataTable>(&app);
    m_table->style().flex_grow = 1.0f;
    m_table->style().min_height = 0.0f;
    m_table->style().min_width = 0.0f;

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

    m_outDirLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_outDirLbl->setFontSize(12.0f);
    m_outDirLbl->setMuted(true);

    m_outDirPicker = scroll->emplaceChild<guik::PathPicker>("", &app);
    m_outDirPicker->style().height = 34.0f;
    m_outDirPicker->onPathChanged.connect([this](std::string_view) {
        if (!m_syncing) pushExportConfig();
    });
    m_outDirPicker->onBrowseRequested.connect([this]() {
        guik::FileDialogs::openFolder(
            m_app, m_win, m_outDirPicker->path(),
            [this](std::string sel) {
                if (!sel.empty()) {
                    m_outDirPicker->setPath(sel, true);
                    AppSettings::instance().setLastExportFolder(sel);
                }
            });
    });

    m_groupLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_groupLbl->setFontSize(12.0f);
    m_groupLbl->setMuted(true);
    m_groupLbl->style().margin = {6.0f, 0.0f, 0.0f, 0.0f};

    m_groupDrop = scroll->emplaceChild<guik::DropdownList>(&app);
    m_groupDrop->style().height = 32.0f;
    m_groupDrop->onSelectionChanged.connect([this](size_t, std::string_view) {
        if (!m_syncing) pushExportConfig();
    });

    m_subfolderChk = scroll->emplaceChild<guik::Checkbox>("", &app);
    m_subfolderChk->onValueChanged.connect([this](guik::CheckState) {
        if (!m_syncing) pushExportConfig();
    });

    m_imgFmtLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_imgFmtLbl->setFontSize(12.0f);
    m_imgFmtLbl->setMuted(true);

    m_imgFmtSeg = scroll->emplaceChild<guik::SegmentedButton>(&app);
    m_imgFmtSeg->setSegments({"PNG", "JPG", "TIFF"});
    m_imgFmtSeg->style().height = 30.0f;
    m_imgFmtSeg->onSelectionChanged.connect([this](size_t) {
        if (!m_syncing) pushExportConfig();
    });

    m_titleLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_titleLbl->setFontSize(12.0f);
    m_titleLbl->setMuted(true);
    m_titleLbl->style().margin = {6.0f, 0.0f, 0.0f, 0.0f};

    m_titleBox = scroll->emplaceChild<guik::Textbox>("", &app);
    m_titleBox->style().height = 32.0f;
    m_titleBox->onValueCommitted.connect([this](std::string_view) {
        if (!m_syncing) pushExportConfig();
    });

    m_authorLbl = scroll->emplaceChild<guik::Label>("", &app);
    m_authorLbl->setFontSize(12.0f);
    m_authorLbl->setMuted(true);

    m_authorBox = scroll->emplaceChild<guik::Textbox>("", &app);
    m_authorBox->style().height = 32.0f;
    m_authorBox->onValueCommitted.connect([this](std::string_view) {
        if (!m_syncing) pushExportConfig();
    });

    // Footer: Save .sss + Export Batch CTA
    auto* footer = rightPanel->emplaceChild<guik::Widget>(&app);
    footer->style().flex_shrink = 0.0f;
    footer->style().direction = guik::FlexDirection::Column;
    footer->style().gap = ui::kActionFooterGap;
    footer->style().padding = {ui::kActionFooterPadTop, ui::kActionFooterPadSide,
                               ui::kActionFooterPadBottom, ui::kActionFooterPadSide};

    m_saveProjBtn = footer->emplaceChild<guik::Button>("", guik::ButtonVariant::Outline, &app);
    m_saveProjBtn->style().height = 32.0f;
    m_saveProjBtn->onClick.connect([this]() { if (m_onRequestSaveProject) m_onRequestSaveProject(); });

    m_exportBtn = footer->emplaceChild<guik::Button>("", guik::ButtonVariant::Primary, &app);
    m_exportBtn->style().height = ui::kActionFooterButtonHeight;
    m_exportBtn->onClick.connect([this]() { if (m_onRequestExport) m_onRequestExport(); });

    refreshTexts();
}

void ExportWorkspaceView::refreshTexts() {
    m_syncing = true;
    m_table->setColumns({
        {"idx", "#", 48.0f, true},
        {"doc", tr("Export", "Document / Work"), 220.0f, false},
        {"pages", tr("Export", "Pages"), 76.0f, true},
        {"mode", tr("Export", "Mode & DPI"), 130.0f, true},
        {"dst", tr("Export", "Destination"), 360.0f, true}
    });
    m_outDirLbl->setText(tr("Export", "Output folder"));
    m_outDirPicker->setButtonLabel(tr("Export", "Browse"));
    m_groupLbl->setText(tr("Export", "Grouping mode"));
    m_groupDrop->setOptions({
        tr("Export", "Single PDF"),
        tr("Export", "One PDF per work"),
        tr("Export", "Images only"),
        tr("Export", "PDF + Images")
    });
    m_subfolderChk->setLabel(tr("Export", "Create subfolder per work (<slug>/<slug>.pdf)"));
    m_imgFmtLbl->setText(tr("Export", "Image format"));
    m_titleLbl->setText(tr("Export", "PDF Title"));
    m_authorLbl->setText(tr("Export", "PDF Author"));
    m_saveProjBtn->setLabel(tr("Export", "Save project (.sse)"));
    m_exportBtn->setLabel(tr("Export", "Export batch"));
    m_syncing = false;
    syncFromController();
}

void ExportWorkspaceView::pushExportConfig() {
    ExportConfig cfg = m_ctrl.session().export_config;
    cfg.output_dir = m_outDirPicker->path();
    cfg.grouping = static_cast<ExportGroupingMode>(std::min<size_t>(m_groupDrop->selectedIndex(), 3));
    cfg.subfolder_per_work = (m_subfolderChk->checkState() == guik::CheckState::Checked);
    cfg.image_format = static_cast<ExportImageFormat>(std::min<size_t>(m_imgFmtSeg->selectedIndex(), 2));
    cfg.pdf_title = m_titleBox->text();
    cfg.pdf_author = m_authorBox->text();
    m_ctrl.updateExportConfig(cfg);
}

void ExportWorkspaceView::syncFromController() {
    m_syncing = true;
    const auto& cfg = m_ctrl.session().export_config;
    m_outDirPicker->setPath(cfg.output_dir, false);
    m_groupDrop->setSelectedIndex(static_cast<size_t>(cfg.grouping), false);
    m_subfolderChk->setCheckState(cfg.subfolder_per_work ? guik::CheckState::Checked : guik::CheckState::Unchecked, false);
    m_imgFmtSeg->setSelectedIndex(static_cast<size_t>(cfg.image_format), false);
    m_titleBox->setText(cfg.pdf_title, false);
    m_authorBox->setText(cfg.pdf_author, false);

    const auto plan = m_ctrl.plannedExports();
    std::vector<guik::TableRow> rows;
    rows.reserve(plan.size());
    for (size_t i = 0; i < plan.size(); ++i) {
        const auto& it = plan[i];
        rows.push_back({
            static_cast<guik::RowId>(i + 1),
            {std::to_string(i + 1), it.slug_or_name, it.pages_summary, it.mode_dpi_summary, it.destination_path}
        });
    }
    m_table->setRows(std::move(rows));
    m_syncing = false;
}

} // namespace sss
