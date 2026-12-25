#include <catch2/catch_all.hpp>

#include <SDL3/SDL_scancode.h>
#include <guik/guik.hpp>
#include <thread>

#include "common/I18n.h"
#include "common/PlatformPaths.h"
#include "core/AppSettings.h"
#include "io/ImageCodec.h"
#include "ui/AppController.h"
#include "ui/UiDispatcher.h"
#include "ui/views/MainWindow.h"
#include "test_helpers.h"

TEST_CASE("MainWindow renders all 4 workspaces offscreen in Dark & Light themes with WCAG AA+ contrast", "[ui][wcag]") {
    sss_test::TempDir cfgDir;
    sss::setAppLocalDataDirOverride(cfgDir.path);
    sss::AppSettings::instance().reload();
    sss::AppSettings::instance().setLanguage("pt-BR");
    sss::I18n::instance().setLanguage("pt-BR");

    guik::ApplicationContext app({
        .initial_theme = guik::ThemePreset::DarkStudio,
        .headless = true,
    });
    auto offscreen = std::make_unique<guik::OffscreenSdfRenderer>();
    auto* offPtr = offscreen.get();
    app.setRenderer(std::move(offscreen));

    sss::GuikUiDispatcher dispatcher(app);
    sss::AppController ctrl(&dispatcher);
    sss::MainWindow mainWin(app, ctrl, /*headlessOffscreen=*/true);

    const auto checkWcag = [](const guik::ThemeTokens& t) {
        CHECK(guik::Color::contrastRatio(t.color.text.primary, t.color.bg.canvas) >= 4.5f);
        CHECK(guik::Color::contrastRatio(t.color.text.primary, t.color.bg.surface) >= 4.5f);
        CHECK(guik::Color::contrastRatio(t.color.accent.on_primary, t.color.accent.primary) >= 4.5f);
        CHECK(guik::Color::contrastRatio(t.color.status.on_danger, t.color.status.danger) >= 4.5f);
    };

    // Dark Studio EmptyDropView frame
    checkWcag(app.tokens());
    CHECK(guik::ThemeManager::auditWcag(app.tokens()).empty());
    CHECK(guik::resolveSplashPatternForAccent(app.tokens().color.accent.primary) ==
          guik::SplashBackdropPattern::HarmonicWaves);
    const auto statsDark = mainWin.window()->renderFrame(*offPtr, app.tokens());
    CHECK(statsDark.glyph_quads > 15);
    CHECK(statsDark.sdf_primitives > 5);
    CHECK(app.computePowerState() == guik::LoopPowerState::Sleeping);

    // 4-item WorkspaceSwitcher visible even when empty
    auto* sw = mainWin.window()->titleBar()->workspaceSwitcher();
    REQUIRE(sw != nullptr);
    CHECK(sw->visible());
    REQUIRE(sw->workspaces().size() == 4);
    CHECK(sw->workspaces()[0].enabled);
    CHECK_FALSE(sw->workspaces()[1].enabled);

    // Live OKLab theme fade to Light Daylight preserving emerald green accent
    ctrl.setTheme("light");
    CHECK(app.theme().isMorphing());
    for (int i = 0; i < 20; ++i) app.pumpOnce(16.0f);
    CHECK_FALSE(app.theme().isMorphing());
    CHECK_FALSE(app.tokens().is_dark);
    CHECK(app.tokens().color.accent.primary.g > app.tokens().color.accent.primary.r);
    CHECK(app.tokens().color.accent.primary.g > app.tokens().color.accent.primary.b);
    CHECK(guik::resolveSplashPatternForAccent(app.tokens().color.accent.primary) ==
          guik::SplashBackdropPattern::HarmonicWaves);
    CHECK(guik::ThemeManager::auditWcag(app.tokens()).empty());
    checkWcag(app.tokens());

    // Live language switch to English
    ctrl.setLanguage("en-US");
    CHECK(sss::I18n::instance().activeLanguage() == "en-US");
    CHECK(sss::tr("Workspace", "1. Import & Split") == "1. Import & Split");
    CHECK(sss::tr("Workspace", "3. Clean & Restore") == "3. Clean & Restore");
    CHECK(sss::tr("Clean", "Color mode") == "Color mode");

    // Verify Portuguese translation for Workspace 3
    CHECK(sss::tr("Workspace", "3. Clean & Restore") == "3. Clean & Restore");
    ctrl.setLanguage("pt-BR");
    CHECK(sss::tr("Workspace", "3. Clean & Restore") == "3. Limpeza & Restauro");
    ctrl.setLanguage("en-US");

    // Brand click opens AboutDialog and Escape closes it
    const auto brandRect = mainWin.window()->titleBar()->brandRect();
    {
        guik::PointerEvent dn{};
        dn.kind = guik::PointerEventKind::Down;
        dn.button = guik::PointerButton::Left;
        dn.pos = brandRect.center();
        mainWin.window()->eventRouter().dispatchPointer(mainWin.window()->rootWidget(), dn);
        guik::PointerEvent up{};
        up.kind = guik::PointerEventKind::Up;
        up.button = guik::PointerButton::Left;
        up.pos = brandRect.center();
        mainWin.window()->eventRouter().dispatchPointer(mainWin.window()->rootWidget(), up);
    }
    REQUIRE(mainWin.shell()->aboutDialog()->isOpen());
    const auto statsAbout = mainWin.window()->renderFrame(*offPtr, app.tokens());
    CHECK(statsAbout.glyph_quads > statsDark.glyph_quads);
    {
        guik::KeyEvent esc{};
        esc.pressed = true;
        esc.scancode = SDL_SCANCODE_ESCAPE;
        CHECK(mainWin.window()->eventRouter().dispatchKey(mainWin.window()->rootWidget(), esc));
    }
    CHECK_FALSE(mainWin.shell()->aboutDialog()->isOpen());
    for (int i = 0; i < 20; ++i) app.pumpOnce(16.0f);

    // Load a synthetic score page and render all 4 workspaces
    sss_test::TempDir mediaDir;
    const auto imgPath = mediaDir.filePath("004_score.png");
    REQUIRE(sss::savePng(imgPath, sss_test::makeSyntheticScorePage(500, 700), 300));
    ctrl.openPaths({imgPath});
    for (int i = 0; i < 400 && (!ctrl.hasPages() || ctrl.loading()); ++i) {
        app.pumpOnce(16.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(ctrl.hasPages());

    for (const char* ws : {"import", "geometry", "clean", "export"}) {
        mainWin.setActiveWorkspace(ws);
        CHECK(mainWin.activeWorkspaceId() == ws);
        const auto st = mainWin.window()->renderFrame(*offPtr, app.tokens());
        CHECK(st.glyph_quads > 10);
    }

    // Check Layer (X-Ray) shortcut 'C' works in Workspace 3
    mainWin.setActiveWorkspace("clean");
    CHECK(app.shortcuts().dispatch(SDL_SCANCODE_C, guik::KeyMod::None, false));
    mainWin.window()->renderFrame(*offPtr, app.tokens());

    // Undo / Redo check
    ctrl.setSelectedExcluded(true);
    CHECK(ctrl.selectedPage()->excluded);
    CHECK(ctrl.undo());
    CHECK_FALSE(ctrl.selectedPage()->excluded);
    CHECK(ctrl.redo());
    CHECK(ctrl.selectedPage()->excluded);
}
