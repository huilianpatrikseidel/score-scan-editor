#pragma once

#include <utility>

#include "engine/EngineExport.h"
#include "engine/ScanTypes.h"
#include "io/ImageBuffer.h"

namespace sss {

struct OrientationSplitResult {
    int rotation_cw{0}; // 0, 90, 180, 270
    bool is_spread{false};
    float spine_x_norm{0.50f};
    float confidence{1.0f};
};

/// Detects 0/90 orientation and single vs two-page book spread using integral-image local ink
/// energy and zero-ink corridor spine crease detection.
SSSENGINE_EXPORT OrientationSplitResult detectOrientationAndSplit(
    const ImageBuffer& rawImage,
    DocumentProfile profile = DocumentProfile::MusicScore);

/// Splits an upright two-page spread image into left & right halves along spine_x_norm.
SSSENGINE_EXPORT std::pair<ImageBuffer, ImageBuffer> splitSpread(
    const ImageBuffer& uprightImage,
    float spineXNorm);

/// Removes outer dark cover/table borders, adjacent-page gutter slivers (when !isFromSpread),
/// and border finger/thumb invasions while bypassing clean digital/synthetic pages untouched.
SSSENGINE_EXPORT ImageBuffer trimAndCleanUprightPaper(
    const ImageBuffer& upright,
    bool isFromSpread = false);

} // namespace sss
