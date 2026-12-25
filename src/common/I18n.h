#pragma once

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "common/CommonExport.h"

namespace sss {

class SSSCOMMON_EXPORT I18n {
public:
    static I18n& instance();

    /// Sets language: "system", "pt_BR"/"pt-BR", or "en"/"en-US".
    void setLanguage(std::string_view langCode);
    [[nodiscard]] std::string activeLanguage() const;

    [[nodiscard]] std::string translate(std::string_view context, std::string_view source) const;
    [[nodiscard]] std::string translatePlural(std::string_view context, std::string_view source, int count) const;

private:
    I18n();
    void loadTableLocked(std::string_view lang);

    mutable std::mutex m_mutex;
    std::string m_activeLang{"pt-BR"};
    std::unordered_map<std::string, std::string> m_table;
};

[[nodiscard]] inline std::string tr(std::string_view context, std::string_view source) {
    return I18n::instance().translate(context, source);
}

[[nodiscard]] inline std::string trn(std::string_view context, std::string_view source, int count) {
    return I18n::instance().translatePlural(context, source, count);
}

[[nodiscard]] inline std::string arg1(std::string pattern, std::string_view v1) {
    if (const size_t pos = pattern.find("%1"); pos != std::string::npos) {
        pattern.replace(pos, 2, v1);
    }
    return pattern;
}

[[nodiscard]] inline std::string arg2(std::string pattern, std::string_view v1, std::string_view v2) {
    if (const size_t pos = pattern.find("%1"); pos != std::string::npos) {
        pattern.replace(pos, 2, v1);
    }
    if (const size_t pos = pattern.find("%2"); pos != std::string::npos) {
        pattern.replace(pos, 2, v2);
    }
    return pattern;
}

} // namespace sss
