#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "core/CoreExport.h"
#include "core/ProjectSession.h"
#include "engine/RestoreAutoMasks.h"
#include "io/ImageBuffer.h"

namespace sss {

struct PlannedExportItem {
    std::string slug_or_name;
    std::string pages_summary;
    std::string mode_dpi_summary;
    std::string destination_path;
    struct SliceRef {
        uint64_t page_id{0};
        int slice_index{0};
        int slice_count{1};
        float y0_norm{0.0f};
        float y1_norm{1.0f};
    };
    std::vector<SliceRef> slices;
};

struct ExportResult {
    size_t exported_files{0};
    size_t failed_files{0};
    bool cancelled{false};
    std::vector<std::string> written_paths;
    std::vector<std::string> errors;
};

struct AnalysisProgress {
    size_t current{0};
    size_t total{0};
    std::string label;
};

/// Expands input files/folders (images and PDFs via PDFium) into natural-sorted paths.
SSSCORE_EXPORT std::vector<std::string> collectInputPaths(const std::vector<std::string>& rawInputs);

/// Loads raw upright source half for a LogicalPage (handles both image files and PDFium pages).
SSSCORE_EXPORT ImageBuffer loadUprightPageSource(const SourceItem& src, int halfIndex);

/// Renders full restoration pipeline (dewarp + restore + auto-masks + strokes) for one LogicalPage.
SSSCORE_EXPORT RenderedPageResult renderLogicalPage(
    const ProjectSession& session,
    const LogicalPage& page,
    int32_t previewMaxWidthPx = 0);

/// Analyzes input files/folders into a ProjectSession (SHA-256 dedupe, orientation, spine split, 4-corner dewarp).
SSSCORE_EXPORT bool analyzeInputsIntoSession(
    ProjectSession& session,
    const std::vector<std::string>& inputPaths,
    DocumentProfile profile,
    const RestorationParams& defaultParams,
    const std::atomic<bool>* cancelFlag = nullptr,
    const std::function<void(const AnalysisProgress&)>& onProgress = nullptr,
    std::vector<std::string>* outWarnings = nullptr);

/// Re-runs auto-detection of orientation/split/geometry for one source or page.
SSSCORE_EXPORT bool redetectPageGeometry(ProjectSession& session, uint64_t pageId);
SSSCORE_EXPORT void rebuildPagesForSource(ProjectSession& session, uint64_t sourceId);

/// Plans output documents (handles SinglePdf, PdfPerWork, vertical multi-work slicing, ImagesOnly, PdfAndImages).
SSSCORE_EXPORT std::vector<PlannedExportItem> buildExportPlan(const ProjectSession& session);

/// Executes batch export according to session.export_config, writing optional manifest.json.
SSSCORE_EXPORT ExportResult executeBatchExport(
    const ProjectSession& session,
    const std::atomic<bool>* cancelFlag = nullptr,
    const std::function<void(const AnalysisProgress&)>& onProgress = nullptr,
    std::string_view manifestOutPathUtf8 = {});

} // namespace sss
