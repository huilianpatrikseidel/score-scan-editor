#include "io/PdfReader.h"
#include "common/PlatformPaths.h"
#include "common/Utf8.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <vector>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

namespace sss {

namespace {

using FPDF_DOCUMENT = void*;
using FPDF_PAGE = void*;
using FPDF_BITMAP = void*;
using FPDF_DWORD = unsigned long;

constexpr int kFpdfBitmapBGRA = 4;
constexpr int kFpdfAnnot = 0x01;
constexpr int kFpdfPrinting = 0x800;

using FnInitLibrary = void (*)();
using FnDestroyLibrary = void (*)();
using FnLoadMemDocument = FPDF_DOCUMENT (*)(const void*, int, const char*);
using FnCloseDocument = void (*)(FPDF_DOCUMENT);
using FnGetPageCount = int (*)(FPDF_DOCUMENT);
using FnLoadPage = FPDF_PAGE (*)(FPDF_DOCUMENT, int);
using FnClosePage = void (*)(FPDF_PAGE);
using FnGetPageWidthF = float (*)(FPDF_PAGE);
using FnGetPageHeightF = float (*)(FPDF_PAGE);
using FnBitmapCreateEx = FPDF_BITMAP (*)(int, int, int, void*, int);
using FnBitmapFillRect = void (*)(FPDF_BITMAP, int, int, int, int, FPDF_DWORD);
using FnBitmapGetBuffer = void* (*)(FPDF_BITMAP);
using FnBitmapGetStride = int (*)(FPDF_BITMAP);
using FnRenderPageBitmap = void (*)(FPDF_BITMAP, FPDF_PAGE, int, int, int, int, int, int);
using FnBitmapDestroy = void (*)(FPDF_BITMAP);

std::vector<uint8_t> readFileBytes(std::string_view pathUtf8) {
#if defined(_WIN32)
    FILE* f = _wfopen(toWide(pathUtf8).c_str(), L"rb");
#else
    FILE* f = std::fopen(std::string(pathUtf8).c_str(), "rb");
#endif
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        std::fclose(f);
        return {};
    }
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    const size_t got = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    buf.resize(got);
    return buf;
}

template <typename Fn>
bool loadSym(void* lib, const char* name, Fn& out) {
#if defined(_WIN32)
    auto* sym = GetProcAddress(reinterpret_cast<HMODULE>(lib), name);
    out = reinterpret_cast<Fn>(sym);
#else
    out = reinterpret_cast<Fn>(dlsym(lib, name));
#endif
    return out != nullptr;
}

} // namespace

struct PdfReader::Impl {
    std::mutex mutex;
    void* libHandle{nullptr};
    std::string libPath;
    bool available{false};

    FnInitLibrary initLib{nullptr};
    FnDestroyLibrary destroyLib{nullptr};
    FnLoadMemDocument loadMemDoc{nullptr};
    FnCloseDocument closeDoc{nullptr};
    FnGetPageCount getPageCount{nullptr};
    FnLoadPage loadPage{nullptr};
    FnClosePage closePage{nullptr};
    FnGetPageWidthF getPageWidthF{nullptr};
    FnGetPageHeightF getPageHeightF{nullptr};
    FnBitmapCreateEx bitmapCreateEx{nullptr};
    FnBitmapFillRect bitmapFillRect{nullptr};
    FnBitmapGetBuffer bitmapGetBuffer{nullptr};
    FnBitmapGetStride bitmapGetStride{nullptr};
    FnRenderPageBitmap renderPageBitmap{nullptr};
    FnBitmapDestroy bitmapDestroy{nullptr};

    Impl() {
        const std::filesystem::path exeDir = u8path(executableDir());
#if defined(_WIN32)
        const char* libName = "pdfium.dll";
#elif defined(__APPLE__)
        const char* libName = "libpdfium.dylib";
#else
        const char* libName = "libpdfium.so";
#endif
        const std::vector<std::filesystem::path> candidates = {
            exeDir / libName,
            exeDir / "pdfium" / libName,
            exeDir / "vendor" / "pdfium" / "bin" / libName,
            exeDir.parent_path() / "vendor" / "pdfium" / "bin" / libName,
            exeDir.parent_path().parent_path() / "vendor" / "pdfium" / "bin" / libName,
            std::filesystem::path("vendor") / "pdfium" / "bin" / libName,
        };

        for (const auto& cand : candidates) {
            std::error_code ec;
            if (!std::filesystem::exists(cand, ec)) continue;
#if defined(_WIN32)
            libHandle = reinterpret_cast<void*>(LoadLibraryW(cand.wstring().c_str()));
#else
            libHandle = dlopen(cand.c_str(), RTLD_LAZY);
#endif
            if (!libHandle) continue;

            const bool ok =
                loadSym(libHandle, "FPDF_InitLibrary", initLib) &&
                loadSym(libHandle, "FPDF_DestroyLibrary", destroyLib) &&
                loadSym(libHandle, "FPDF_LoadMemDocument", loadMemDoc) &&
                loadSym(libHandle, "FPDF_CloseDocument", closeDoc) &&
                loadSym(libHandle, "FPDF_GetPageCount", getPageCount) &&
                loadSym(libHandle, "FPDF_LoadPage", loadPage) &&
                loadSym(libHandle, "FPDF_ClosePage", closePage) &&
                loadSym(libHandle, "FPDF_GetPageWidthF", getPageWidthF) &&
                loadSym(libHandle, "FPDF_GetPageHeightF", getPageHeightF) &&
                loadSym(libHandle, "FPDFBitmap_CreateEx", bitmapCreateEx) &&
                loadSym(libHandle, "FPDFBitmap_FillRect", bitmapFillRect) &&
                loadSym(libHandle, "FPDFBitmap_GetBuffer", bitmapGetBuffer) &&
                loadSym(libHandle, "FPDFBitmap_GetStride", bitmapGetStride) &&
                loadSym(libHandle, "FPDF_RenderPageBitmap", renderPageBitmap) &&
                loadSym(libHandle, "FPDFBitmap_Destroy", bitmapDestroy);

            if (ok) {
                initLib();
                libPath = pathToUtf8(cand);
                available = true;
                return;
            }
#if defined(_WIN32)
            FreeLibrary(reinterpret_cast<HMODULE>(libHandle));
#else
            dlclose(libHandle);
#endif
            libHandle = nullptr;
        }
    }

    ~Impl() {
        if (available && destroyLib) destroyLib();
        if (libHandle) {
#if defined(_WIN32)
            FreeLibrary(reinterpret_cast<HMODULE>(libHandle));
#else
            dlclose(libHandle);
#endif
            libHandle = nullptr;
        }
    }
};

PdfReader& PdfReader::instance() {
    static PdfReader inst;
    return inst;
}

PdfReader::PdfReader() : m_impl(new Impl()) {}
PdfReader::~PdfReader() { delete m_impl; }

bool PdfReader::isAvailable() const {
    return m_impl && m_impl->available;
}

std::string PdfReader::loadedLibraryPath() const {
    return m_impl ? m_impl->libPath : std::string{};
}

int PdfReader::pageCount(std::string_view pdfPathUtf8) const {
    if (!isAvailable()) return 0;
    const auto bytes = readFileBytes(pdfPathUtf8);
    if (bytes.empty()) return 0;
    std::lock_guard lock(m_impl->mutex);
    FPDF_DOCUMENT doc = m_impl->loadMemDoc(bytes.data(), static_cast<int>(bytes.size()), nullptr);
    if (!doc) return 0;
    const int count = m_impl->getPageCount(doc);
    m_impl->closeDoc(doc);
    return count > 0 ? count : 0;
}

ImageBuffer PdfReader::renderPage(std::string_view pdfPathUtf8, int pageIndex, int dpi) const {
    if (!isAvailable() || pageIndex < 0) return {};
    const auto bytes = readFileBytes(pdfPathUtf8);
    if (bytes.empty()) return {};
    const int targetDpi = std::clamp(dpi, 72, 600);

    std::lock_guard lock(m_impl->mutex);
    FPDF_DOCUMENT doc = m_impl->loadMemDoc(bytes.data(), static_cast<int>(bytes.size()), nullptr);
    if (!doc) return {};
    const int total = m_impl->getPageCount(doc);
    if (pageIndex >= total) {
        m_impl->closeDoc(doc);
        return {};
    }
    FPDF_PAGE page = m_impl->loadPage(doc, pageIndex);
    if (!page) {
        m_impl->closeDoc(doc);
        return {};
    }

    const double wPt = m_impl->getPageWidthF(page);
    const double hPt = m_impl->getPageHeightF(page);
    const int32_t wPx = std::max(1, static_cast<int32_t>(std::lround(wPt * targetDpi / 72.0)));
    const int32_t hPx = std::max(1, static_cast<int32_t>(std::lround(hPt * targetDpi / 72.0)));

    std::vector<uint8_t> bgra(static_cast<size_t>(wPx) * static_cast<size_t>(hPx) * 4u, 255);
    FPDF_BITMAP bmp = m_impl->bitmapCreateEx(wPx, hPx, kFpdfBitmapBGRA, bgra.data(), wPx * 4);
    if (!bmp) {
        m_impl->closePage(page);
        m_impl->closeDoc(doc);
        return {};
    }
    m_impl->bitmapFillRect(bmp, 0, 0, wPx, hPx, 0xFFFFFFFFu);
    m_impl->renderPageBitmap(bmp, page, 0, 0, wPx, hPx, 0, kFpdfAnnot | kFpdfPrinting);
    m_impl->bitmapDestroy(bmp);
    m_impl->closePage(page);
    m_impl->closeDoc(doc);

    ImageBuffer out;
    out.width = wPx;
    out.height = hPx;
    out.channels = 3;
    out.dpi = targetDpi;
    const size_t n = static_cast<size_t>(wPx) * static_cast<size_t>(hPx);
    out.pixels.resize(n * 3u);
    for (size_t i = 0; i < n; ++i) {
        // BGRA -> RGB
        out.pixels[i * 3 + 0] = bgra[i * 4 + 2];
        out.pixels[i * 3 + 1] = bgra[i * 4 + 1];
        out.pixels[i * 3 + 2] = bgra[i * 4 + 0];
    }
    return out;
}

} // namespace sss
