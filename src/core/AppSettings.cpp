#include "core/AppSettings.h"
#include "common/PlatformPaths.h"
#include "common/Utf8.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace sss {

AppSettings& AppSettings::instance() {
    static AppSettings inst;
    return inst;
}

AppSettings::AppSettings() {
    reload();
}

std::string AppSettings::settingsFilePath() const {
    return pathToUtf8(u8path(appLocalDataDir()) / "settings.json");
}

void AppSettings::reload() {
    m_language = detectSystemLanguageCode();
    m_theme = "system";
    m_appearanceJson.clear();
    m_lastSourceFolder.clear();
    m_lastExportFolder.clear();
    m_defaultDpi = 600;
    m_defaultProfile = DocumentProfile::MusicScore;
    m_processingGpu = "auto";

    std::ifstream in(u8path(settingsFilePath()), std::ios::binary);
    if (!in.is_open()) return;
    nlohmann::json j = nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) return;

    if (j.contains("language") && j["language"].is_string()) m_language = j["language"].get<std::string>();
    if (j.contains("theme") && j["theme"].is_string()) m_theme = j["theme"].get<std::string>();
    if (j.contains("appearance_json") && j["appearance_json"].is_string()) m_appearanceJson = j["appearance_json"].get<std::string>();
    if (j.contains("last_source_folder") && j["last_source_folder"].is_string()) m_lastSourceFolder = j["last_source_folder"].get<std::string>();
    if (j.contains("last_export_folder") && j["last_export_folder"].is_string()) m_lastExportFolder = j["last_export_folder"].get<std::string>();
    if (j.contains("default_dpi") && j["default_dpi"].is_number_integer()) {
        m_defaultDpi = (j["default_dpi"].get<int32_t>() >= 450) ? 600 : 300;
    }
    if (j.contains("default_profile") && j["default_profile"].is_number_integer()) {
        const int p = std::clamp(j["default_profile"].get<int>(), 0, 2);
        m_defaultProfile = static_cast<DocumentProfile>(p);
    }
    if (j.contains("processing_gpu") && j["processing_gpu"].is_string()) {
        m_processingGpu = j["processing_gpu"].get<std::string>();
    }
}

void AppSettings::save() const {
    nlohmann::json j;
    j["language"] = m_language;
    j["theme"] = m_theme;
    j["appearance_json"] = m_appearanceJson;
    j["last_source_folder"] = m_lastSourceFolder;
    j["last_export_folder"] = m_lastExportFolder;
    j["default_dpi"] = m_defaultDpi;
    j["default_profile"] = static_cast<int>(m_defaultProfile);
    j["processing_gpu"] = m_processingGpu;

    const auto p = u8path(settingsFilePath());
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (out.is_open()) {
        out << j.dump(2);
    }
}

void AppSettings::setLanguage(std::string_view lang) { m_language = std::string(lang); save(); }
void AppSettings::setTheme(std::string_view theme) { m_theme = std::string(theme); save(); }
void AppSettings::setAppearanceJson(std::string_view json) { m_appearanceJson = std::string(json); save(); }
void AppSettings::setLastSourceFolder(std::string_view path) { m_lastSourceFolder = std::string(path); save(); }
void AppSettings::setLastExportFolder(std::string_view path) { m_lastExportFolder = std::string(path); save(); }
void AppSettings::setDefaultDpi(int32_t dpi) { m_defaultDpi = (dpi >= 450) ? 600 : 300; save(); }
void AppSettings::setDefaultProfile(DocumentProfile profile) { m_defaultProfile = profile; save(); }
void AppSettings::setProcessingGpu(std::string_view gpuId) { m_processingGpu = std::string(gpuId); save(); }

} // namespace sss
