#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "common/CommonExport.h"

namespace sss {

SSSCOMMON_EXPORT std::string sha256Bytes(std::span<const uint8_t> data);
SSSCOMMON_EXPORT std::string sha256File(std::string_view filePathUtf8);

} // namespace sss
