#pragma once

#include <span>

#include "engine/EngineExport.h"
#include "engine/ScanTypes.h"
#include "io/ImageBuffer.h"

namespace sss {

struct RenderedPageResult {
    ImageBuffer clean_gray_or_bw;
    ImageBuffer normalized_unmasked; // Kept for instant Alt+Restore brush replay
    bool is_binary_1bit{false};
};

/// Multi-scale background normalization, ScanTailor output modes (Normalized Grayscale,
/// Sauvola / Wolf-Jolion B&W, Mixed), 100% automatic non-destructive masks (outer margins,
/// inter-system corridors, auto-despeckle), and sparse user RetouchStroke replay.
SSSENGINE_EXPORT RenderedPageResult restoreAndCleanPage(
    const ImageBuffer& dewarpedGray,
    const RestorationParams& params,
    std::span<const RetouchStroke> strokes = {});

/// Replays sparse retouch strokes onto an existing clean buffer using normalized_unmasked for Alt+Restore.
SSSENGINE_EXPORT void applyRetouchStrokes(
    ImageBuffer& targetGray,
    const ImageBuffer& normalizedUnmasked,
    std::span<const RetouchStroke> strokes);

/// Photoshop-inspired Check Layer (Solarize / X-Ray diagnostic visualization).
/// Highlights faint near-white background residues [180..254] in amber/magenta on dark charcoal.
SSSENGINE_EXPORT ImageBuffer renderCheckLayerXRay(const ImageBuffer& cleanedGray);

} // namespace sss
