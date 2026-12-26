#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <guik/guik.hpp>

#include "ui/AppExport.h"
#include "ui/PageThumbnailProvider.h"

namespace sss {

class AppController;
class EmptyDropView;
class ImportWorkspaceView;
class GeometryWorkspaceView;
class OutputCleanWorkspaceView;
class ExportWorkspaceView;
class DialogsView;

class SSSAPP_EXPORT MainWindow {
public:
    MainWindow(guik::ApplicationContext& app, AppController& controller,
               bool headlessOffscreen = false);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    [[nodiscard]] guik::Window* window() const noexcept { return m_win; }
    [[nodiscard]] guik::AppWindowShell* shell() const noexcept { return m_shell.get(); }
    [[nodiscard]] const std::string& activeWorkspaceId() const noexcept { return m_activeWorkspace; }

    void setActiveWorkspace(std::string_view id);
    void applyTheme(bool animate = true);
    void refreshAllTexts();
    void syncAll();

private:
    void openFolderDialog(bool append);
    void openFilesDialog(bool append);
    void openProjectDialog();
    void saveProjectDialog();
    std::vector<guik::MenuItem> buildMenuItems(size_t menuIdx);
    void bindShortcuts();
    void updateWorkspaceVisibility();
    void syncVisibleWorkspace();
    void updateStatusBar();
    void updateTaskbarProgress();

    guik::ApplicationContext& m_app;
    AppController& m_ctrl;
    guik::Window* m_win{nullptr};
    std::unique_ptr<guik::AppWindowShell> m_shell;
    guik::Widget* m_workspaceHost{nullptr};
    guik::StatusBar* m_statusBar{nullptr};

    std::shared_ptr<PageThumbnailProvider> m_thumbProvider;
    std::unique_ptr<guik::AsyncThumbnailCache> m_thumbCache;
    std::unique_ptr<EmptyDropView> m_emptyView;
    std::unique_ptr<ImportWorkspaceView> m_importWs;
    std::unique_ptr<GeometryWorkspaceView> m_geometryWs;
    std::unique_ptr<OutputCleanWorkspaceView> m_cleanWs;
    std::unique_ptr<ExportWorkspaceView> m_exportWs;
    std::unique_ptr<DialogsView> m_dialogs;

    std::string m_activeWorkspace{"import"};
    uint64_t m_jobWatchId{0};
};

} // namespace sss
