#pragma once

#include <functional>

#include <guik/guik.hpp>

#include "ui/AppExport.h"

namespace sss {

class AppController;

class SSSAPP_EXPORT ExportWorkspaceView {
public:
    ExportWorkspaceView(guik::ApplicationContext& app,
                        guik::Window* win,
                        guik::Widget* parent,
                        AppController& controller,
                        std::function<void()> onRequestExport,
                        std::function<void()> onRequestSaveProject);

    [[nodiscard]] guik::Widget* root() const noexcept { return m_root; }
    void refreshTexts();
    void syncFromController();

private:
    void pushExportConfig();

    guik::ApplicationContext& m_app;
    guik::Window* m_win{nullptr};
    AppController& m_ctrl;
    std::function<void()> m_onRequestExport;
    std::function<void()> m_onRequestSaveProject;
    bool m_syncing{false};

    guik::Widget* m_root{nullptr};
    guik::DataTable* m_table{nullptr};
    guik::Label* m_outDirLbl{nullptr};
    guik::PathPicker* m_outDirPicker{nullptr};
    guik::Label* m_groupLbl{nullptr};
    guik::DropdownList* m_groupDrop{nullptr};
    guik::Checkbox* m_subfolderChk{nullptr};
    guik::Label* m_imgFmtLbl{nullptr};
    guik::SegmentedButton* m_imgFmtSeg{nullptr};
    guik::Label* m_titleLbl{nullptr};
    guik::Textbox* m_titleBox{nullptr};
    guik::Label* m_authorLbl{nullptr};
    guik::Textbox* m_authorBox{nullptr};
    guik::Button* m_saveProjBtn{nullptr};
    guik::Button* m_exportBtn{nullptr};
};

} // namespace sss
