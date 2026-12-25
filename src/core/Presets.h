#pragma once

#include <string>
#include <vector>

#include "core/CoreExport.h"
#include "engine/ScanTypes.h"

namespace sss {

struct ScanPreset {
    std::string id;
    std::string name;
    DocumentProfile profile{DocumentProfile::MusicScore};
    RestorationParams restoration{};
    float margin_mm{8.0f};
};

SSSCORE_EXPORT std::vector<ScanPreset> builtInPresets();
SSSCORE_EXPORT ScanPreset presetForProfile(DocumentProfile profile, int32_t defaultDpi = 300);

} // namespace sss
