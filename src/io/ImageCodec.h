#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "io/ImageBuffer.h"
#include "io/IoExport.h"

namespace sss {

struct ImageInfo {
    int32_t width{0};
    int32_t height{0};
    int32_t channels{0};
    bool valid{false};
};

SSSIO_EXPORT bool isSupportedImageExtension(std::string_view pathUtf8);
SSSIO_EXPORT bool isPdfExtension(std::string_view pathUtf8);

SSSIO_EXPORT ImageInfo probeImageHeader(std::string_view pathUtf8);
/// Decodes JPEG/PNG/BMP/TIFF ignoring unreliable EXIF orientation tags.
SSSIO_EXPORT ImageBuffer loadImageRaw(std::string_view pathUtf8);

SSSIO_EXPORT std::vector<uint8_t> encodeJpegToMemory(const ImageBuffer& img, int quality = 92, int dpi = 300);
SSSIO_EXPORT std::vector<uint8_t> encodePngToMemory(const ImageBuffer& img, int dpi = 300);

SSSIO_EXPORT bool saveJpeg(std::string_view pathUtf8, const ImageBuffer& img, int dpi = 300, int quality = 92);
SSSIO_EXPORT bool savePng(std::string_view pathUtf8, const ImageBuffer& img, int dpi = 300);
SSSIO_EXPORT bool saveTiff(std::string_view pathUtf8, const ImageBuffer& img, int dpi = 300);

} // namespace sss
