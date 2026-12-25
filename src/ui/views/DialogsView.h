#pragma once

#include <string>
#include <vector>

#include <guik/guik.hpp>

#include "ui/AppExport.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT DialogsView {
public:
    DialogsView(guik::ApplicationContext& app, guik::Widget* rootParent, AppController& controller);

    void openSettings();
    void openExportConfirm();
    void syncJobProgress();
    void showAlert(const std::string& title, const std::string& message);
    void refreshTexts();

private:
    AppController& m_ctrl;

    // Settings dialog
    guik::Dialog* m_settingsDlg{nullptr};
    guik::Label* m_langLbl{nullptr};
    guik::DropdownList* m_langDrop{nullptr};
    guik::Label* m_themeLbl{nullptr};
    guik::SegmentedButton* m_themeSeg{nullptr};
    guik::Label* m_dpiLbl{nullptr};
    guik::SegmentedButton* m_dpiSeg{nullptr};
    guik::Label* m_gpuLbl{nullptr};
    guik::DropdownList* m_gpuDrop{nullptr};
    std::vector<std::string> m_gpuIds;

    // Export confirmation dialog
    guik::Dialog* m_exportConfirmDlg{nullptr};

    // Progress dialog
    guik::Dialog* m_progressDlg{nullptr};
    guik::ProgressBar* m_progressBar{nullptr};
    guik::Label* m_progressLbl{nullptr};

    // Alert dialog
    guik::MessageDialog* m_alertDlg{nullptr};
};

} // namespace sss
