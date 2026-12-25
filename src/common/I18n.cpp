#include "common/I18n.h"
#include "common/PlatformPaths.h"
#include "sss_embedded_locales.hpp"

#include <nlohmann/json.hpp>

namespace sss {

I18n& I18n::instance() {
    static I18n inst;
    return inst;
}

I18n::I18n() {
    loadTableLocked(detectSystemLanguageCode());
}

void I18n::setLanguage(std::string_view langCode) {
    std::lock_guard lock(m_mutex);
    if (langCode == "system" || langCode.empty()) {
        loadTableLocked(detectSystemLanguageCode());
    } else if (langCode.starts_with("pt")) {
        loadTableLocked("pt-BR");
    } else {
        loadTableLocked("en-US");
    }
}

std::string I18n::activeLanguage() const {
    std::lock_guard lock(m_mutex);
    return m_activeLang;
}

void I18n::loadTableLocked(std::string_view lang) {
    m_activeLang = (lang == "pt-BR") ? "pt-BR" : "en-US";
    m_table.clear();
    const std::string_view jsonStr =
        (m_activeLang == "pt-BR") ? embedded::localePtBrJson() : embedded::localeEnUsJson();
    auto doc = nlohmann::json::parse(jsonStr.begin(), jsonStr.end(), nullptr, /*allow_exceptions=*/false);
    if (doc.is_object()) {
        for (auto it = doc.begin(); it != doc.end(); ++it) {
            if (it.value().is_string()) {
                m_table.emplace(it.key(), it.value().get<std::string>());
            }
        }
    }
}

std::string I18n::translate(std::string_view context, std::string_view source) const {
    std::string key;
    key.reserve(context.size() + 1 + source.size());
    key.append(context);
    key.push_back('|');
    key.append(source);

    std::lock_guard lock(m_mutex);
    if (auto it = m_table.find(key); it != m_table.end()) {
        return it->second;
    }
    return std::string(source);
}

std::string I18n::translatePlural(std::string_view context, std::string_view source, int count) const {
    const std::string_view form = (count == 1) ? "#one" : "#other";
    std::string key;
    key.reserve(context.size() + 1 + source.size() + form.size());
    key.append(context);
    key.push_back('|');
    key.append(source);
    key.append(form);

    std::string out;
    {
        std::lock_guard lock(m_mutex);
        if (auto it = m_table.find(key); it != m_table.end()) {
            out = it->second;
        } else {
            out = std::string(source);
        }
    }
    const std::string num = std::to_string(count);
    for (size_t pos = out.find("%n"); pos != std::string::npos; pos = out.find("%n", pos + num.size())) {
        out.replace(pos, 2, num);
    }
    return out;
}

} // namespace sss
