#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "common/CommonExport.h"

namespace sss {

SSSCOMMON_EXPORT std::wstring toWide(std::string_view utf8);
SSSCOMMON_EXPORT std::string fromWide(std::wstring_view wide);
SSSCOMMON_EXPORT std::filesystem::path u8path(std::string_view utf8);
SSSCOMMON_EXPORT std::string pathToUtf8(const std::filesystem::path& p);
SSSCOMMON_EXPORT std::string toLowerAscii(std::string_view s);
SSSCOMMON_EXPORT std::string slugifyAscii(std::string_view text);
SSSCOMMON_EXPORT bool naturalLess(std::string_view a, std::string_view b) noexcept;

} // namespace sss
