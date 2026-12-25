#include <guik/guik.hpp>

#include "common/I18n.h"
#include "common/Utf8.h"
#include "core/AppSettings.h"
#include "engine/GpuComputeEngine.h"
#include "ui/AppController.h"
#include "ui/UiDispatcher.h"
#include "ui/views/MainWindow.h"
#include "ui/views/UiConstants.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace {

std::vector<std::string> collectCliPaths(int argc, char** argv) {
    std::vector<std::string> paths;
#if defined(_WIN32)
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        for (int i = 1; i < wargc; ++i) {
            const std::string arg = sss::fromWide(wargv[i]);
            if (!arg.empty() && arg[0] != '-') paths.push_back(arg);
        }
        LocalFree(wargv);
        return paths;
    }
#endif
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && argv[i][0] != '\0' && argv[i][0] != '-') paths.emplace_back(argv[i]);
    }
    return paths;
}

} // namespace

int main(int argc, char** argv) {
    sss::I18n::instance().setLanguage(sss::AppSettings::instance().language());
    sss::setPreferredProcessingGpu(sss::AppSettings::instance().processingGpu());

    const std::string savedTheme = sss::AppSettings::instance().theme();
    const bool startDark = (savedTheme == "dark") ||
                           (savedTheme == "system" && guik::Platform::systemPrefersDark());

    guik::ApplicationContext app({
        .initial_theme = startDark ? guik::ThemePreset::DarkStudio
                                   : guik::ThemePreset::LightDaylight,
        .headless = false,
    });
    app.theme().setAccentColor(guik::Color::fromHex(sss::ui::kBrandAccentHex));
    app.setRenderer(guik::createDefaultRenderer(false));

    sss::GuikUiDispatcher dispatcher(app);
    sss::AppController controller(&dispatcher);
    sss::MainWindow mainWindow(app, controller, false);

    const auto cliPaths = collectCliPaths(argc, argv);
    if (!cliPaths.empty()) {
        controller.openPaths(cliPaths);
    }
    return app.run();
}
