#pragma once

#include <span>
#include <string>
#include <string_view>

#include "io/ImageBuffer.h"
#include "io/IoExport.h"

namespace sss {

struct PdfMetadata {
    std::string title;
    std::string author;
    std::string creator{"Score Scan Editor - Gauderio Tools"};
};

struct PdfPageInput {
    const ImageBuffer* image{nullptr};
    int32_t dpi{300};
    bool is_binary_1bit{false};
    int jpeg_quality{92};
};

/// Pure C++20 native PDF 1.7 writer.
/// Embeds Grayscale JPEG directly via /DCTDecode (zero double recompression)
/// and 1-bit B&W losslessly via /RunLengthDecode.
SSSIO_EXPORT bool writePdf(std::string_view outputPathUtf8,
                           std::span<const PdfPageInput> pages,
                           const PdfMetadata& metadata = {});

} // namespace sss
