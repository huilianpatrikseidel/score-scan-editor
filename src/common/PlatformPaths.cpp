#include "common/PlatformPaths.h"
#include "common/Utf8.h"

#include <cstdlib>
#include <filesystem>
#include <mutex>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shlobj.h>
#elif defined(__APPLE__)
#  include <mach-o/dyld.h>
#else
#  include <unistd.h>
#endif

namespace sss {

namespace {
std::mutex g_dirMutex;
std::string g_overrideDir;
} // namespace

void setAppLocalDataDirOverride(std::string_view dirUtf8) {
    std::lock_guard lock(g_dirMutex);
    g_overrideDir = std::string(dirUtf8);
}

std::string appLocalDataDir() {
    {
        std::lock_guard lock(g_dirMutex);
        if (!g_overrideDir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(u8path(g_overrideDir), ec);
            return g_overrideDir;
        }
    }

    std::string dir;
#if defined(_WIN32)
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw)) && raw) {
        dir = fromWide(raw) + "\\ScoreScanEditor";
        CoTaskMemFree(raw);
    } else if (const char* env = std::getenv("LOCALAPPDATA")) {
        dir = std::string(env) + "\\ScoreScanEditor";
    } else {
        dir = ".";
    }
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    dir = home ? std::string(home) + "/Library/Application Support/ScoreScanEditor" : ".";
#else
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && xdg[0] != '\0') {
        dir = std::string(xdg) + "/ScoreScanEditor";
    } else if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        dir = std::string(home) + "/.local/share/ScoreScanEditor";
    } else {
        dir = ".";
    }
#endif
    std::error_code ec;
    std::filesystem::create_directories(u8path(dir), ec);
    return dir;
}

std::string executableDir() {
#if defined(_WIN32)
    std::wstring buf(32768, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len > 0) {
        buf.resize(len);
        return pathToUtf8(std::filesystem::path(buf).parent_path());
    }
    return ".";
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(buf.data(), &size) == 0) {
        return pathToUtf8(std::filesystem::path(buf.c_str()).parent_path());
    }
    return ".";
#else
    std::error_code ec;
    const auto p = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? "." : pathToUtf8(p.parent_path());
#endif
}

std::string detectSystemLanguageCode() {
#if defined(_WIN32)
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0) {
        const std::string loc = toLowerAscii(fromWide(name));
        if (loc.starts_with("pt")) return "pt-BR";
    }
    return "en-US";
#else
    for (const char* envName : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        if (const char* v = std::getenv(envName); v && v[0] != '\0') {
            const std::string loc = toLowerAscii(v);
            if (loc.starts_with("pt")) return "pt-BR";
        }
    }
    return "en-US";
#endif
}

} // namespace sss
