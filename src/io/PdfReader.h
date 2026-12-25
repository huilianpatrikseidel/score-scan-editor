#pragma once

#include <string>
#include <string_view>

#include "io/ImageBuffer.h"
#include "io/IoExport.h"

namespace sss {

/// Dynamic runtime wrapper for BSD-3-Clause PDFium (zero static/GPL link).
/// Thread-safe: internal mutex serializes PDFium library calls.
class SSSIO_EXPORT PdfReader {
public:
    static PdfReader& instance();

    [[nodiscard]] bool isAvailable() const;
    [[nodiscard]] std::string loadedLibraryPath() const;
    [[nodiscard]] int pageCount(std::string_view pdfPathUtf8) const;
    [[nodiscard]] ImageBuffer renderPage(std::string_view pdfPathUtf8, int pageIndex, int dpi = 300) const;

private:
    PdfReader();
    ~PdfReader();
    PdfReader(const PdfReader&) = delete;
    PdfReader& operator=(const PdfReader&) = delete;

    struct Impl;
    Impl* m_impl{nullptr};
};

} // namespace sss
