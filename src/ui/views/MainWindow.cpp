#include "ui/views/MainWindow.h"
#include "common/I18n.h"
#include "core/AppSettings.h"
#include "ui/AppController.h"
#include "ui/views/DialogsView.h"
#include "ui/views/EmptyDropView.h"
#include "ui/views/ExportWorkspaceView.h"
#include "ui/views/GeometryWorkspaceView.h"
#include "ui/views/ImportWorkspaceView.h"
#include "ui/views/OutputCleanWorkspaceView.h"
#include "ui/views/UiConstants.h"
#include "sss_version.hpp"

#include <SDL3/SDL_scancode.h>

namespace sss {

MainWindow::MainWindow(guik::ApplicationContext& app, AppController& controller,
                       bool headlessOffscreen)
    : m_app(app)
    , m_ctrl(controller)
    , m_thumbProvider(std::make_shared<PageThumbnailProvider>())
    , m_thumbCache(std::make_unique<guik::AsyncThumbnailCache>(app)) {
    m_thumbCache->setProvider(m_thumbProvider);
    m_app.theme().setAccentColor(guik::Color::fromHex(ui::kBrandAccentHex));

    m_win = m_app.windows().createWindow({
        .title = "Score Scan Editor",
        .size = {1280, 800},
        .min_size = {960, 620},
        .chrome_mode = guik::WindowChromeMode::CustomStandard,
        .headless_offscreen = headlessOffscreen,
    });

    m_shell = std::make_unique<guik::AppWindowShell>(m_app, m_win, headlessOffscreen);
    auto* tb = m_win->titleBar();
    tb->setTitle("score scan editor");
    if (auto* sw = tb->workspaceSwitcher()) {
        sw->onSelectionChanged.connect([this](std::string_view newId, std::string_view) {
            setActiveWorkspace(newId);
        });
    }

    m_win->onFilesDropped.connect([this](const std::vector<std::string>& paths) {
        m_ctrl.openPaths(paths, m_ctrl.hasPages());
    });

    auto* host = m_win->contentHost();
    host->style().direction = guik::FlexDirection::Column;
    host->style().flex_grow = 1.0f;

    m_emptyView = std::make_unique<EmptyDropView>(m_app, m_win, host, m_ctrl);

    m_workspaceHost = host->emplaceChild<guik::Widget>(&m_app);
    m_workspaceHost->style().direction = guik::FlexDirection::Column;
    m_workspaceHost->style().flex_grow = 1.0f;
    m_workspaceHost->style().min_height = 0.0f;
    m_workspaceHost->style().min_width = 0.0f;
    m_workspaceHost->setVisible(false);

    m_importWs = std::make_unique<ImportWorkspaceView>(
        m_app, m_workspaceHost, m_ctrl, *m_thumbCache, m_thumbProvider,
        [this]() { setActiveWorkspace("geometry"); });

    m_geometryWs = std::make_unique<GeometryWorkspaceView>(
        m_app, m_workspaceHost, m_ctrl, *m_thumbCache, m_thumbProvider,
        [this]() { setActiveWorkspace("clean"); });

    m_cleanWs = std::make_unique<OutputCleanWorkspaceView>(
        m_app, m_workspaceHost, m_ctrl, *m_thumbCache, m_thumbProvider,
        [this]() { setActiveWorkspace("export"); });

    m_exportWs = std::make_unique<ExportWorkspaceView>(
        m_app, m_win, m_workspaceHost, m_ctrl,
        [this]() { if (m_dialogs) m_dialogs->openExportConfirm(); },
        [this]() { saveProjectDialog(); });

    m_statusBar = host->emplaceChild<guik::StatusBar>(&m_app);
    m_statusBar->style().flex_shrink = 0.0f;

    m_dialogs = std::make_unique<DialogsView>(m_app, m_win->rootWidget(), m_ctrl);

    // Wire controller signals
    m_ctrl.onSessionChanged.connect([this]() {
        m_thumbProvider->clear();
        m_thumbCache->clear();
        syncAll();
    });
    m_ctrl.onSelectionChanged.connect([this]() {
        syncVisibleWorkspace();
        updateStatusBar();
        if (m_win) m_win->requestRepaint();
    });
    m_ctrl.onStateChanged.connect([this]() {
        syncAll();
    });
    m_ctrl.onUndoChanged.connect([this]() {
        updateWorkspaceVisibility();
        if (m_win) m_win->requestRepaint();
    });
    m_ctrl.onThumbnailInvalidated.connect([this](uint64_t pageId) {
        if (const auto* p = m_ctrl.session().findPage(pageId)) {
            if (const auto* s = m_ctrl.session().findSource(p->source_id)) {
                m_thumbProvider->registerPage(pageId, *s, p->half_index);
            }
        }
        m_thumbCache->invalidate(PageThumbnailProvider::makeKey(pageId));
    });
    m_ctrl.onJobChanged.connect([this]() {
        m_app.setRealtimeWatchArmed(m_jobWatchId, m_ctrl.busy());
        if (m_dialogs) m_dialogs->syncJobProgress();
        updateTaskbarProgress();
        updateStatusBar();
        if (m_win) m_win->requestRepaint();
    });
    m_ctrl.onExportFinished.connect([this](const std::string& summary, bool hadErr) {
        m_app.setRealtimeWatchArmed(m_jobWatchId, false);
        updateTaskbarProgress();
        if (m_dialogs) {
            m_dialogs->syncJobProgress();
            m_dialogs->showAlert(hadErr ? tr("App", "Export finished with errors")
                                        : tr("App", "Export complete"),
                                 summary);
        }
    });
    m_ctrl.onProblem.connect([this](const std::string& title, const std::string& msg) {
        if (m_dialogs) m_dialogs->showAlert(title, msg);
    });
    m_ctrl.onThemeChanged.connect([this]() { applyTheme(true); });
    m_ctrl.onLanguageChanged.connect([this]() { refreshAllTexts(); });

    // Hybrid Power Loop: disarmed while idle -> true 0% CPU Sleeping
    m_jobWatchId = m_app.registerRealtimeWatch([this]() -> bool {
        if (!m_ctrl.busy()) return false;
        if (m_dialogs) m_dialogs->syncJobProgress();
        return true;
    });
    m_app.setRealtimeWatchArmed(m_jobWatchId, false);

    bindShortcuts();
    applyTheme(false);
    refreshAllTexts();
    syncAll();
}

MainWindow::~MainWindow() {
    if (m_jobWatchId != 0) {
        m_app.unregisterRealtimeWatch(m_jobWatchId);
        m_jobWatchId = 0;
    }
    m_cleanWs.reset();
    m_geometryWs.reset();
    m_thumbCache.reset();
    m_shell.reset();
}

void MainWindow::bindShortcuts() {
    auto& sc = m_app.shortcuts();
    sc.bind({"sss.file.open_folder", "Open folder", {SDL_SCANCODE_O, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { openFolderDialog(false); return true; }});
    sc.bind({"sss.file.open_files", "Open files",
             {SDL_SCANCODE_O, guik::KeyMod::Primary | guik::KeyMod::Shift},
             guik::ShortcutScope::Global, [this]() { openFilesDialog(false); return true; }});
    sc.bind({"sss.file.save", "Save project", {SDL_SCANCODE_S, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { saveProjectDialog(); return true; }});
    sc.bind({"sss.file.export", "Export", {SDL_SCANCODE_E, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() {
                 if (m_ctrl.hasPages() && m_dialogs) m_dialogs->openExportConfirm();
                 return true;
             }});
    sc.bind({"sss.file.settings", "Settings", {SDL_SCANCODE_COMMA, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() {
                 if (m_dialogs) m_dialogs->openSettings();
                 return true;
             }});
    sc.bind({"sss.edit.undo", "Undo", {SDL_SCANCODE_Z, guik::KeyMod::Primary},
             guik::ShortcutScope::ActiveWindow, [this]() { return m_ctrl.undo(); }, true});
    sc.bind({"sss.edit.redo", "Redo", {SDL_SCANCODE_Z, guik::KeyMod::Primary | guik::KeyMod::Shift},
             guik::ShortcutScope::ActiveWindow, [this]() { return m_ctrl.redo(); }, true});
    sc.bind({"sss.edit.redo_y", "Redo", {SDL_SCANCODE_Y, guik::KeyMod::Primary},
             guik::ShortcutScope::ActiveWindow, [this]() { return m_ctrl.redo(); }, true});
    sc.bind({"sss.edit.select_all", "Select all", {SDL_SCANCODE_A, guik::KeyMod::Primary},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (!m_ctrl.hasPages()) return false;
                 m_ctrl.selectAllVisiblePages();
                 return true;
             }, true});
    sc.bind({"sss.ws.1", "Workspace 1", {SDL_SCANCODE_1, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { setActiveWorkspace("import"); return true; }});
    sc.bind({"sss.ws.2", "Workspace 2", {SDL_SCANCODE_2, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { setActiveWorkspace("geometry"); return true; }});
    sc.bind({"sss.ws.3", "Workspace 3", {SDL_SCANCODE_3, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { setActiveWorkspace("clean"); return true; }});
    sc.bind({"sss.ws.4", "Workspace 4", {SDL_SCANCODE_4, guik::KeyMod::Primary},
             guik::ShortcutScope::Global, [this]() { setActiveWorkspace("export"); return true; }});
    sc.bind({"sss.clean.xray", "Toggle Check Layer", {SDL_SCANCODE_C, guik::KeyMod::None},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (m_activeWorkspace == "clean" && m_cleanWs) {
                     m_cleanWs->toggleCheckLayerXRay();
                     return true;
                 }
                 return false;
             }, true});
    sc.bind({"sss.clean.brush_dec", "Decrease brush", {SDL_SCANCODE_LEFTBRACKET, guik::KeyMod::None},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (m_activeWorkspace == "clean" && m_cleanWs) { m_cleanWs->adjustBrushRadius(-0.002f); return true; }
                 return false;
             }, true});
    sc.bind({"sss.clean.brush_inc", "Increase brush", {SDL_SCANCODE_RIGHTBRACKET, guik::KeyMod::None},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (m_activeWorkspace == "clean" && m_cleanWs) { m_cleanWs->adjustBrushRadius(0.002f); return true; }
                 return false;
             }, true});
    sc.bind({"sss.nav.prev", "Previous page", {SDL_SCANCODE_LEFT, guik::KeyMod::None},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (!m_ctrl.hasPages()) return false;
                 m_ctrl.selectAdjacentPage(-1);
                 return true;
             }, true});
    sc.bind({"sss.nav.next", "Next page", {SDL_SCANCODE_RIGHT, guik::KeyMod::None},
             guik::ShortcutScope::ActiveWindow, [this]() {
                 if (!m_ctrl.hasPages()) return false;
                 m_ctrl.selectAdjacentPage(1);
                 return true;
             }, true});
}

void MainWindow::openFolderDialog(bool append) {
    guik::FileDialogs::openFolder(
        m_app, m_win, AppSettings::instance().lastSourceFolder(),
        [this, append](std::string sel) {
            if (!sel.empty()) {
                AppSettings::instance().setLastSourceFolder(sel);
                m_ctrl.openPaths({sel}, append && m_ctrl.hasPages());
            }
        });
}

void MainWindow::openFilesDialog(bool append) {
    guik::FileDialogs::openFiles(
        m_app, m_win,
        {{"Scores, Images & PDFs", "jpg;jpeg;png;bmp;tif;tiff;pdf;sse;sss"}, {"All files", "*"}},
        true, AppSettings::instance().lastSourceFolder(),
        [this, append](std::vector<std::string> files) {
            if (!files.empty()) m_ctrl.openPaths(files, append && m_ctrl.hasPages());
        });
}

void MainWindow::openProjectDialog() {
    guik::FileDialogs::openFiles(
        m_app, m_win,
        {{"Score Scan Project", "sse;sss"}, {"All files", "*"}},
        false, AppSettings::instance().lastSourceFolder(),
        [this](std::vector<std::string> files) {
            if (!files.empty()) m_ctrl.openProjectFile(files.front());
        });
}

void MainWindow::saveProjectDialog() {
    if (!m_ctrl.projectFilePath().empty()) {
        m_ctrl.saveProjectFile(m_ctrl.projectFilePath());
        return;
    }
    guik::FileDialogs::saveFile(
        m_app, m_win,
        {{"Score Scan Project", "sse"}, {"All files", "*"}},
        AppSettings::instance().lastSourceFolder(),
        [this](std::string path) {
            if (!path.empty()) {
                if (!path.ends_with(".sse") && !path.ends_with(".sss")) path += ".sse";
                m_ctrl.saveProjectFile(path);
            }
        });
}

std::vector<guik::MenuItem> MainWindow::buildMenuItems(size_t menuIdx) {
    std::vector<guik::MenuItem> items;
    const bool has = m_ctrl.hasPages();

    if (menuIdx == 0) {
        items.push_back({"open_folder", tr("MenuBar", "Open folder…"),
                         guik::Platform::primaryShortcutLabel("O"), "", true, false, false, {},
                         [this]() { openFolderDialog(false); }});
        items.push_back({"open_files", tr("MenuBar", "Open files / PDF…"),
                         guik::Platform::primaryShortcutLabel("O", true), "", true, false, false, {},
                         [this]() { openFilesDialog(false); }});
        items.push_back({"add_folder", tr("MenuBar", "Add folder to project…"), "", "", has, false, false, {},
                         [this]() { openFolderDialog(true); }});
        items.push_back({"open_proj", tr("MenuBar", "Open project (.sse)…"), "", "", true, false, false, {},
                         [this]() { openProjectDialog(); }});
        items.push_back({"save_proj", tr("MenuBar", "Save project (.sse)…"),
                         guik::Platform::primaryShortcutLabel("S"), "", has, false, false, {},
                         [this]() { saveProjectDialog(); }});
        items.push_back({"sep1", "", "", "", false, false, true, {}, {}});
        items.push_back({"clear", tr("MenuBar", "Clear session"), "", "", has, false, false, {},
                         [this]() { m_ctrl.clearSession(); }});
        items.push_back({"export", tr("MenuBar", "Export…"),
                         guik::Platform::primaryShortcutLabel("E"), "", has, false, false, {},
                         [this]() { if (m_dialogs) m_dialogs->openExportConfirm(); }});
        items.push_back({"settings", tr("MenuBar", "Settings…"),
                         guik::Platform::primaryShortcutLabel(","), "", true, false, false, {},
                         [this]() { if (m_dialogs) m_dialogs->openSettings(); }});
        items.push_back({"sep2", "", "", "", false, false, true, {}, {}});
        items.push_back({"quit", tr("MenuBar", "Quit"),
                         guik::Platform::quitShortcutLabel(), "", true, false, false, {},
                         [this]() { if (m_win) m_win->requestClose(); }});
    } else if (menuIdx == 1) {
        const bool canUndo = m_ctrl.canUndo();
        const bool canRedo = m_ctrl.canRedo();
        items.push_back({"undo", canUndo ? arg1(tr("MenuBar", "Undo %1"), m_ctrl.undoDescription()) : tr("MenuBar", "Undo"),
                         guik::Platform::primaryShortcutLabel("Z"), "", canUndo, false, false, {},
                         [this]() { m_ctrl.undo(); }});
        items.push_back({"redo", canRedo ? arg1(tr("MenuBar", "Redo %1"), m_ctrl.redoDescription()) : tr("MenuBar", "Redo"),
                         guik::Platform::primaryShortcutLabel("Z", true), "", canRedo, false, false, {},
                         [this]() { m_ctrl.redo(); }});

        std::vector<guik::MenuItem> hist;
        const auto descs = m_ctrl.historyDescriptions();
        const size_t cur = m_ctrl.historyCursor();
        hist.push_back({"h0", tr("History", "Initial state"), "", "", !descs.empty(), cur == 0, false, {},
                        [this]() { m_ctrl.jumpToHistory(0); }});
        for (size_t i = 0; i < descs.size(); ++i) {
            const size_t tgt = i + 1;
            hist.push_back({"h" + std::to_string(tgt), std::to_string(tgt) + ". " + descs[i],
                            "", "", true, cur == tgt, false, {},
                            [this, tgt]() { m_ctrl.jumpToHistory(tgt); }});
        }
        items.push_back({"history", tr("MenuBar", "History"), "", "", !descs.empty(), false, false, std::move(hist), {}});
        items.push_back({"sep1", "", "", "", false, false, true, {}, {}});
        items.push_back({"select_all", tr("MenuBar", "Select all"),
                         guik::Platform::primaryShortcutLabel("A"), "", has, false, false, {},
                         [this]() { m_ctrl.selectAllVisiblePages(); }});
        items.push_back({"redetect", tr("MenuBar", "Re-detect all pages"), "", "", has, false, false, {},
                         [this]() { m_ctrl.redetectAllPages(); }});
    } else {
        items.push_back({"ws_import", tr("Workspace", "1. Import & Split"),
                         guik::Platform::primaryShortcutLabel("1"), "", true, m_activeWorkspace == "import", false, {},
                         [this]() { setActiveWorkspace("import"); }});
        items.push_back({"ws_geometry", tr("Workspace", "2. Geometry & Margins"),
                         guik::Platform::primaryShortcutLabel("2"), "", has, m_activeWorkspace == "geometry", false, {},
                         [this]() { setActiveWorkspace("geometry"); }});
        items.push_back({"ws_clean", tr("Workspace", "3. Clean & Restore"),
                         guik::Platform::primaryShortcutLabel("3"), "", has, m_activeWorkspace == "clean", false, {},
                         [this]() { setActiveWorkspace("clean"); }});
        items.push_back({"ws_export", tr("Workspace", "4. Review & Export"),
                         guik::Platform::primaryShortcutLabel("4"), "", has, m_activeWorkspace == "export", false, {},
                         [this]() { setActiveWorkspace("export"); }});
        items.push_back({"sep1", "", "", "", false, false, true, {}, {}});
        items.push_back({"xray", tr("MenuBar", "Toggle Check Layer (X-Ray)"), "C", "",
                         has && m_activeWorkspace == "clean", m_cleanWs && m_cleanWs->isCheckLayerActive(), false, {},
                         [this]() { if (m_cleanWs) m_cleanWs->toggleCheckLayerXRay(); }});
        const bool isDark = m_app.tokens().is_dark;
        items.push_back({"theme", isDark ? tr("MenuBar", "Switch to Light theme")
                                         : tr("MenuBar", "Switch to Dark theme"),
                         "", "", true, false, false, {},
                         [this, isDark]() { m_ctrl.setTheme(isDark ? "light" : "dark"); }});
    }
    return items;
}

void MainWindow::setActiveWorkspace(std::string_view id) {
    if (id != "import" && id != "geometry" && id != "clean" && id != "export") return;
    if (m_activeWorkspace == id) {
        updateWorkspaceVisibility();
        return;
    }
    m_activeWorkspace = std::string(id);
    if (auto* sw = m_win->titleBar()->workspaceSwitcher()) sw->setActiveId(m_activeWorkspace, false);
    updateWorkspaceVisibility();
    syncVisibleWorkspace();
    updateStatusBar();
    if (m_win) m_win->requestRepaint();
}

void MainWindow::updateWorkspaceVisibility() {
    const bool has = m_ctrl.hasPages();
    if (!has && m_activeWorkspace != "import") m_activeWorkspace = "import";
    if (m_emptyView) m_emptyView->root()->setVisible(!has);
    if (m_workspaceHost) m_workspaceHost->setVisible(has);

    if (auto* sw = m_win->titleBar()->workspaceSwitcher()) {
        sw->setVisible(true);
        sw->setActiveId(m_activeWorkspace, false);
        sw->setWorkspaceEnabled("import", true);
        sw->setWorkspaceEnabled("geometry", has);
        sw->setWorkspaceEnabled("clean", has);
        sw->setWorkspaceEnabled("export", has);
    }
    if (m_importWs) m_importWs->root()->setVisible(has && m_activeWorkspace == "import");
    if (m_geometryWs) m_geometryWs->setActive(has && m_activeWorkspace == "geometry");
    if (m_cleanWs) m_cleanWs->setActive(has && m_activeWorkspace == "clean");
    if (m_exportWs) m_exportWs->root()->setVisible(has && m_activeWorkspace == "export");
}

void MainWindow::applyTheme(bool animate) {
    const std::string th = m_ctrl.theme();
    bool useDark = true;
    if (th == "light") useDark = false;
    else if (th == "system") useDark = guik::Platform::systemPrefersDark();
    m_app.theme().setPreset(
        useDark ? guik::ThemePreset::DarkStudio : guik::ThemePreset::LightDaylight, animate);
    if (m_win) m_win->requestRepaint();
}

void MainWindow::refreshAllTexts() {
    m_app.i18n().setLocale(I18n::instance().activeLanguage());
    if (m_shell) {
        m_shell->setMenus(
            {tr("MenuBar", "File"), tr("MenuBar", "Edit"), tr("MenuBar", "View")},
            [this](size_t idx) { return buildMenuItems(idx); });
        m_shell->setSettingsAction(tr("Settings", "Settings"), [this]() {
            if (m_dialogs) m_dialogs->openSettings();
        });
        m_shell->setAboutInfo({
            .app_name = "score scan editor",
            .subtitle = tr("About", "Clean-room sheet music, manuscript and book scanning editor."),
            .version_text = std::string("v") + sss::appVersionString(),
            .engine_tag = "C++20 · Gauderio UI Kit",
            .copyright_text = "© 2026 Huilian Patrik Seidel",
            .license_text = "GNU LGPL v3",
            .version_label = "Version",
            .copyright_label = "Copyright",
            .license_label = "License",
            .extra_info_rows = {{"PDF Engine", "Native PDF 1.7 + PDFium (BSD-3)"}},
            .app_summary = tr("About", "Clean-room sheet music, manuscript and book scanning editor."),
            .app_license_body =
                "Score Scan Editor — GNU Lesser General Public License (LGPL) Version 3\n"
                "Copyright (C) 2026 Huilian Patrik Seidel / Gauderio Tools.\n\n"
                "100% clean-room implementation — zero Qt, zero GPLv3 scanner source copied.",
            .third_party = {
                {"PDFium", "Dynamic Binary", "BSD-3-Clause", "The PDFium Authors", "Direct PDF input rasterization"},
                {"stb_image / stb_image_write", "Public Domain", "MIT / Unlicense", "Sean Barrett", "Zero-dependency raster image codec"}
            },
            .close_label = tr("Dialogs", "Close"),
            .tab_about_label = "About",
            .tab_third_party_label = "Third-Party",
            .tab_licenses_label = "Licenses",
        });
    }
    if (auto* sw = m_win->titleBar()->workspaceSwitcher()) {
        const bool has = m_ctrl.hasPages();
        sw->setWorkspaces({
            {"import",   tr("Workspace", "1. Import & Split"),     false, true},
            {"geometry", tr("Workspace", "2. Geometry & Margins"), false, has},
            {"clean",    tr("Workspace", "3. Clean & Restore"),     false, has},
            {"export",   tr("Workspace", "4. Review & Export"),    false, has},
        });
    }
    if (m_emptyView) m_emptyView->refreshTexts();
    if (m_importWs) m_importWs->refreshTexts();
    if (m_geometryWs) m_geometryWs->refreshTexts();
    if (m_cleanWs) m_cleanWs->refreshTexts();
    if (m_exportWs) m_exportWs->refreshTexts();
    if (m_dialogs) m_dialogs->refreshTexts();
    updateStatusBar();
}

void MainWindow::syncVisibleWorkspace() {
    if (m_activeWorkspace == "import" && m_importWs) m_importWs->syncInspector();
    else if (m_activeWorkspace == "geometry" && m_geometryWs) m_geometryWs->syncFromController();
    else if (m_activeWorkspace == "clean" && m_cleanWs) m_cleanWs->syncFromController();
    else if (m_activeWorkspace == "export" && m_exportWs) m_exportWs->syncFromController();
}

void MainWindow::syncAll() {
    updateWorkspaceVisibility();
    if (m_importWs) m_importWs->syncGridItems();
    if (m_geometryWs) m_geometryWs->syncFilmstrip();
    if (m_cleanWs) m_cleanWs->syncFilmstrip();
    syncVisibleWorkspace();
    updateStatusBar();
    if (m_win) m_win->requestRepaint();
}

void MainWindow::updateStatusBar() {
    if (!m_statusBar) return;
    if (m_ctrl.busy()) {
        m_statusBar->setLeftText(m_ctrl.jobStatusText());
        m_statusBar->setRightText("ACTIVE");
        return;
    }
    if (!m_ctrl.hasPages()) {
        m_statusBar->setLeftText(tr("App", "No files loaded."));
    } else {
        int flagged = 0;
        for (const auto& p : m_ctrl.session().pages) if (p.geometry.flagged_for_review) ++flagged;
        std::string txt = trn("App", "%n page(s)", static_cast<int>(m_ctrl.session().pages.size()));
        if (flagged > 0) txt += " · " + trn("App", "%n flagged for review", flagged);
        m_statusBar->setLeftText(txt);
    }
    m_statusBar->setRightText("SLEEPING <0.1% CPU");
}

void MainWindow::updateTaskbarProgress() {
    if (!m_shell) return;
    if (m_ctrl.busy()) {
        m_shell->setTaskbarProgress(guik::TaskbarProgressState::Normal,
                                    static_cast<uint64_t>(m_ctrl.jobProgress() * 100.0f), 100);
    } else {
        m_shell->setTaskbarProgress(guik::TaskbarProgressState::None, 0, 0);
    }
}

} // namespace sss
