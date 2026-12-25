#pragma once

#include <string>
#include <string_view>

#include "common/CommonExport.h"

namespace sss {

SSSCOMMON_EXPORT std::string appLocalDataDir();
SSSCOMMON_EXPORT void setAppLocalDataDirOverride(std::string_view dirUtf8);
SSSCOMMON_EXPORT std::string executableDir();
SSSCOMMON_EXPORT std::string detectSystemLanguageCode();

} // namespace sss
