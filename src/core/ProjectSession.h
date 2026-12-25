#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/CoreExport.h"
#include "engine/ScanTypes.h"

namespace sss {

enum class ExportGroupingMode : uint8_t {
    SinglePdf = 0,
    PdfPerWork = 1,
    ImagesOnly = 2,
    PdfAndImages = 3
};

enum class ExportImageFormat : uint8_t {
    Png = 0,
    Jpeg = 1,
    Tiff = 2
};

struct SourceItem {
    uint64_t id{0};
    std::string path;
    std::string sha256;
    bool is_duplicate_skipped{false};
    int32_t source_pdf_page{-1}; // -1 for image file, 0..N-1 for PDF source page
    int32_t width_px{0};
    int32_t height_px{0};
    int rotation_cw{0};
    bool rotation_overridden{false};
    PageSplitMode split_mode{PageSplitMode::Auto};
    bool is_spread_detected{false};
    float spine_x_norm{0.50f};
    bool spine_overridden{false};
};

struct LogicalPage {
    uint64_t id{0};
    uint64_t source_id{0};
    int half_index{0}; // 0=full or left, 1=right
    std::string display_name;
    bool excluded{false};
    bool starts_new_work{false};
    std::string work_slug_or_title;
    PageGeometry geometry{};
    bool geometry_overridden{false};
    /// Normalized horizontal cut lines y in (0.05, 0.95) for multi-work single pages (e.g., 400A).
    std::vector<float> vertical_splits_y;
    RestorationParams restoration{};
    bool restoration_overridden{false};
    std::vector<RetouchStroke> retouch_strokes;
};

struct ExportConfig {
    std::string output_dir;
    ExportGroupingMode grouping{ExportGroupingMode::SinglePdf};
    bool subfolder_per_work{false};
    ExportImageFormat image_format{ExportImageFormat::Png};
    std::string pdf_title{"Score Scan Editor Output"};
    std::string pdf_author;
    int32_t jpeg_quality{92};
};

/// Non-destructive .sse JSON v1 project state (also reads legacy .sss files).
struct SSSCORE_EXPORT ProjectSession {
    int version{1};
    DocumentProfile profile{DocumentProfile::MusicScore};
    uint64_t next_source_id{1};
    uint64_t next_page_id{1};
    std::vector<SourceItem> sources;
    std::vector<LogicalPage> pages;
    ExportConfig export_config{};

    void clear();
    [[nodiscard]] SourceItem* findSource(uint64_t id) noexcept;
    [[nodiscard]] const SourceItem* findSource(uint64_t id) const noexcept;
    [[nodiscard]] LogicalPage* findPage(uint64_t id) noexcept;
    [[nodiscard]] const LogicalPage* findPage(uint64_t id) const noexcept;

    bool saveToFile(std::string_view pathUtf8) const;
    bool loadFromFile(std::string_view pathUtf8);
    [[nodiscard]] std::string toJsonString() const;
    bool fromJsonString(std::string_view json);
};

} // namespace sss
