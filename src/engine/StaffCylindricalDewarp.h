#pragma once

#include <span>

#include "engine/EngineExport.h"
#include "engine/ScanTypes.h"
#include "io/ImageBuffer.h"

namespace sss {

/// Evaluates an arbitrary-length (2..24) edge spline at normalized chord parameter u.
SSSENGINE_EXPORT Vec2f evalEdgeSpline(std::span<const Vec2f> pts, double u);

/// Inserts smooth curve midpoints along all 4 edge splines (preserving curve shape),
/// capped at `maxNodesPerEdge`.
SSSENGINE_EXPORT void subdividePageSplines(PageGeometry& geom, size_t maxNodesPerEdge = kMaxEdgeSplineNodes);

/// Auto-detects the 4 outer corners anchored on the printed staff/content block,
/// 4 variable-node Coons-patch splines modeling horizontal & vertical page curl,
/// and full content bounds (including headers, titles, curiosity boxes, and footers)
/// with anti-italic orthogonality safeguards.
SSSENGINE_EXPORT PageGeometry detectPageGeometry(
    const ImageBuffer& uprightPage,
    DocumentProfile profile = DocumentProfile::MusicScore);

/// Flattens the page using the 4-corner staff quad + 4-edge variable-node Coons-patch splines
/// with cylindrical arc-length foreshortening compensation, smoothly extrapolated
/// across headers and footers plus physical margins in mm.
/// Multithreaded across row strips.
SSSENGINE_EXPORT ImageBuffer dewarpPage(
    const ImageBuffer& uprightPage,
    const PageGeometry& geom,
    int32_t targetDpi = 300,
    int32_t targetWidthPx = 0);

} // namespace sss
