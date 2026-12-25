#include "ui/views/DialogsView.h"
#include "common/I18n.h"
#include "core/AppSettings.h"
#include "engine/GpuComputeEngine.h"
#include "ui/AppController.h"

namespace sss {

DialogsView::DialogsView(guik::ApplicationContext& app, guik::Widget* rootParent, AppController& controller)
    : m_ctrl(controller) {
    // 1. Settings modal
    m_settingsDlg = rootParent->emplaceChild<guik::Dialog>("", &app);
    m_settingsDlg->setDialogSize(440.0f, 400.0f);
    auto* body = m_settingsDlg->bodyHost();
    body->style().direction = guik::FlexDirection::Column;
    body->style().gap = 10.0f;

    m_langLbl = body->emplaceChild<guik::Label>("", &app);
    m_langLbl->setFontSize(12.0f);
    m_langLbl->setMuted(true);

    m_langDrop = body->emplaceChild<guik::DropdownList>(&app);
    m_langDrop->setOptions({"Português (Brasil)", "English"});
    m_langDrop->style().height = 32.0f;

    m_themeLbl = body->emplaceChild<guik::Label>("", &app);
    m_themeLbl->setFontSize(12.0f);
    m_themeLbl->setMuted(true);

    m_themeSeg = body->emplaceChild<guik::SegmentedButton>(&app);
    m_themeSeg->style().height = 30.0f;

    m_dpiLbl = body->emplaceChild<guik::Label>("", &app);
    m_dpiLbl->setFontSize(12.0f);
    m_dpiLbl->setMuted(true);

    m_dpiSeg = body->emplaceChild<guik::SegmentedButton>(&app);
    m_dpiSeg->setSegments({"300 DPI", "600 DPI"});
    m_dpiSeg->style().height = 30.0f;

    m_gpuLbl = body->emplaceChild<guik::Label>("", &app);
    m_gpuLbl->setFontSize(12.0f);
    m_gpuLbl->setMuted(true);

    m_gpuDrop = body->emplaceChild<guik::DropdownList>(&app);
    m_gpuDrop->style().height = 32.0f;

    m_settingsDlg->onConfirmed.connect([this](bool confirmed) {
        if (!confirmed) return;
        const std::string lang = (m_langDrop->selectedIndex() == 0) ? "pt-BR" : "en-US";
        const size_t ti = m_themeSeg->selectedIndex();
        const std::string theme = (ti == 0) ? "dark" : (ti == 1 ? "light" : "system");
        const int32_t dpi = (m_dpiSeg->selectedIndex() == 1) ? 600 : 300;
        const size_t gi = m_gpuDrop->selectedIndex();
        const std::string gpuId = (gi < m_gpuIds.size()) ? m_gpuIds[gi] : std::string("auto");
        m_ctrl.setDefaultDpi(dpi);
        m_ctrl.setProcessingGpu(gpuId);
        m_ctrl.setTheme(theme);
        m_ctrl.setLanguage(lang);
    });

    // 2. Export confirm modal
    m_exportConfirmDlg = rootParent->emplaceChild<guik::Dialog>("", &app);
    m_exportConfirmDlg->setDialogSize(460.0f, 210.0f);
    m_exportConfirmDlg->onConfirmed.connect([this](bool confirmed) {
        if (confirmed) m_ctrl.startBatchExport();
    });

    // 3. Progress modal
    m_progressDlg = rootParent->emplaceChild<guik::Dialog>("", &app);
    m_progressDlg->setDialogSize(440.0f, 180.0f);
    auto* pBody = m_progressDlg->bodyHost();
    pBody->style().direction = guik::FlexDirection::Column;
    pBody->style().gap = 10.0f;
    m_progressLbl = pBody->emplaceChild<guik::Label>("", &app);
    m_progressLbl->setFontSize(12.0f);
    m_progressBar = pBody->emplaceChild<guik::ProgressBar>(&app);
    m_progressBar->style().height = 20.0f;
    m_progressDlg->onConfirmed.connect([this](bool) {
        m_ctrl.cancelActiveJob();
    });

    // 4. Alert dialog
    m_alertDlg = rootParent->emplaceChild<guik::MessageDialog>(&app);

    refreshTexts();
}

void DialogsView::refreshTexts() {
    m_settingsDlg->setTitle(tr("Settings", "Settings"));
    m_settingsDlg->setButtons(tr("Settings", "Save"), tr("Settings", "Cancel"));
    m_langLbl->setText(tr("Settings", "Language"));
    m_themeLbl->setText(tr("Settings", "Theme"));
    m_themeSeg->setSegments({
        tr("Settings", "Dark"),
        tr("Settings", "Light"),
        tr("Settings", "System")
    });
    m_dpiLbl->setText(tr("Settings", "Default DPI"));
    m_gpuLbl->setText(tr("Settings", "Processing GPU"));
    m_exportConfirmDlg->setTitle(tr("Dialogs", "Export confirmation"));
    m_exportConfirmDlg->setButtons(tr("Dialogs", "Export"), tr("Dialogs", "Cancel"));
    m_progressDlg->setTitle(tr("Dialogs", "Exporting…"));
    m_progressDlg->setButtons("", tr("Dialogs", "Cancel"));
}

void DialogsView::openSettings() {
    const std::string curLang = m_ctrl.language();
    m_langDrop->setSelectedIndex(curLang.starts_with("pt") ? 0 : 1, false);
    const std::string curTheme = m_ctrl.theme();
    m_themeSeg->setSelectedIndex(curTheme == "light" ? 1 : (curTheme == "system" ? 2 : 0), false);
    m_dpiSeg->setSelectedIndex(AppSettings::instance().defaultDpi() >= 450 ? 1 : 0, false);

    m_gpuIds.clear();
    std::vector<std::string> gpuLabels;
    const std::string curGpu = m_ctrl.processingGpu();
    size_t selectedGpuIdx = 0;
    for (const auto& ad : enumerateProcessingAdapters()) {
        if (ad.id == curGpu) selectedGpuIdx = m_gpuIds.size();
        m_gpuIds.push_back(ad.id);
        if (ad.id == "auto") {
            gpuLabels.push_back(tr("Settings", "Auto (Best GPU)"));
        } else if (ad.is_cpu_fallback) {
            gpuLabels.push_back(tr("Settings", "CPU Only (Multithreaded)"));
        } else if (ad.dedicated_vram_mb > 0) {
            gpuLabels.push_back(ad.name + " (" + std::to_string(ad.dedicated_vram_mb) + " MB)");
        } else {
            gpuLabels.push_back(ad.name);
        }
    }
    m_gpuDrop->setOptions(gpuLabels);
    m_gpuDrop->setSelectedIndex(selectedGpuIdx, false);
    m_settingsDlg->open();
}

void DialogsView::openExportConfirm() {
    const auto plan = m_ctrl.plannedExports();
    if (plan.empty()) {
        showAlert(tr("App", "Error"), tr("Dialogs", "No pages to export."));
        return;
    }
    const std::string dst = m_ctrl.session().export_config.output_dir;
    m_exportConfirmDlg->setBodyText(
        arg2(tr("Dialogs", "Ready to export %1 output item(s) to:\n%2\n\nContinue?"),
             std::to_string(plan.size()), dst));
    m_exportConfirmDlg->open();
}

void DialogsView::syncJobProgress() {
    if (m_ctrl.busy()) {
        if (!m_progressDlg->isOpen()) m_progressDlg->open();
        m_progressLbl->setText(m_ctrl.jobStatusText());
        m_progressBar->setProgress(m_ctrl.jobProgress());
    } else if (m_progressDlg->isOpen()) {
        m_progressDlg->close();
    }
}

void DialogsView::showAlert(const std::string& title, const std::string& message) {
    m_alertDlg->showMessage(title, message, guik::MessageButtons::Ok, guik::MessageSeverity::Info);
}

} // namespace sss
