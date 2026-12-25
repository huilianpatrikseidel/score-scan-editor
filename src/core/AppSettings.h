#pragma once

#include <string>
#include <string_view>

#include "core/CoreExport.h"
#include "engine/ScanTypes.h"

namespace sss {

class SSSCORE_EXPORT AppSettings {
public:
    static AppSettings& instance();

    void reload();
    void save() const;

    [[nodiscard]] std::string language() const { return m_language; }
    void setLanguage(std::string_view lang);

    [[nodiscard]] std::string theme() const { return m_theme; }
    void setTheme(std::string_view theme);

    [[nodiscard]] std::string appearanceJson() const { return m_appearanceJson; }
    void setAppearanceJson(std::string_view json);

    [[nodiscard]] std::string lastSourceFolder() const { return m_lastSourceFolder; }
    void setLastSourceFolder(std::string_view path);

    [[nodiscard]] std::string lastExportFolder() const { return m_lastExportFolder; }
    void setLastExportFolder(std::string_view path);

    [[nodiscard]] int32_t defaultDpi() const noexcept { return m_defaultDpi; }
    void setDefaultDpi(int32_t dpi);

    [[nodiscard]] DocumentProfile defaultProfile() const noexcept { return m_defaultProfile; }
    void setDefaultProfile(DocumentProfile profile);

    [[nodiscard]] std::string processingGpu() const { return m_processingGpu; }
    void setProcessingGpu(std::string_view gpuId);

private:
    AppSettings();
    [[nodiscard]] std::string settingsFilePath() const;

    std::string m_language{"pt-BR"};
    std::string m_theme{"system"};
    std::string m_appearanceJson;
    std::string m_lastSourceFolder;
    std::string m_lastExportFolder;
    int32_t m_defaultDpi{600};
    DocumentProfile m_defaultProfile{DocumentProfile::MusicScore};
    std::string m_processingGpu{"auto"};
};

} // namespace sss
