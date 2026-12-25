#include "ui/views/EmptyDropView.h"
#include "common/I18n.h"
#include "core/AppSettings.h"
#include "ui/AppController.h"

namespace sss {

EmptyDropView::EmptyDropView(guik::ApplicationContext& app, guik::Window* win,
                             guik::Widget* parent, AppController& controller)
    : m_app(app), m_win(win), m_ctrl(controller) {
    m_emptyState = parent->emplaceChild<guik::EmptyState>(&app);
    m_emptyState->setCardWidth(560.0f);
    m_emptyState->setIcon("folder", 42.0f);
    refreshTexts();
}

void EmptyDropView::promptOpenFolder() {
    guik::FileDialogs::openFolder(
        m_app, m_win, AppSettings::instance().lastSourceFolder(),
        [this](std::string selected) {
            if (!selected.empty()) {
                AppSettings::instance().setLastSourceFolder(selected);
                m_ctrl.openPaths({selected});
            }
        });
}

void EmptyDropView::promptOpenFiles() {
    guik::FileDialogs::openFiles(
        m_app, m_win,
        {{"Scores, Images & PDFs", "jpg;jpeg;png;bmp;tif;tiff;pdf;sss"},
         {"All files", "*"}},
        true,
        AppSettings::instance().lastSourceFolder(),
        [this](std::vector<std::string> files) {
            if (!files.empty()) m_ctrl.openPaths(files);
        });
}

void EmptyDropView::promptOpenProject() {
    guik::FileDialogs::openFiles(
        m_app, m_win,
        {{"Score Scan Project", "sss"}, {"All files", "*"}},
        false,
        AppSettings::instance().lastSourceFolder(),
        [this](std::vector<std::string> files) {
            if (!files.empty()) m_ctrl.openProjectFile(files.front());
        });
}

void EmptyDropView::refreshTexts() {
    if (!m_emptyState) return;
    m_emptyState->setTitle(tr("EmptyDropView", "Drop photos, PDFs or a project here"));
    m_emptyState->setDescription(tr("EmptyDropView",
                                    "Supports JPG, PNG, BMP, TIFF, PDF and .sse projects.\n"
                                    "Automatic orientation, gutter split, 4-corner staff dewarping and clean restoration."));
    m_emptyState->setActions({
        {"open_folder", tr("EmptyDropView", "Open folder…"), guik::ButtonVariant::Primary, "folder", 152.0f,
         [this]() { promptOpenFolder(); }},
        {"open_files", tr("EmptyDropView", "Open files / PDF…"), guik::ButtonVariant::Outline, "", 166.0f,
         [this]() { promptOpenFiles(); }},
        {"open_project", tr("EmptyDropView", "Open project (.sse)…"), guik::ButtonVariant::Secondary, "", 160.0f,
         [this]() { promptOpenProject(); }},
    });
}

} // namespace sss
