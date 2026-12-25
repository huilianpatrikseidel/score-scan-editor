#include "io/PdfWriter.h"
#include "common/Utf8.h"
#include "io/ImageCodec.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <vector>

namespace sss {

namespace {

std::string escapePdfString(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char ch : s) {
        if (ch == '(' || ch == ')' || ch == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(ch));
        } else if (ch >= 32 && ch < 127) {
            out.push_back(static_cast<char>(ch));
        } else {
            // PDF octal escape for non-ASCII / control bytes
            char oct[8];
            std::snprintf(oct, sizeof(oct), "\\%03o", ch);
            out.append(oct);
        }
    }
    return out;
}

std::vector<uint8_t> pack1BitRowAligned(const ImageBuffer& gray) {
    const int32_t rowBytes = (gray.width + 7) / 8;
    std::vector<uint8_t> packed(static_cast<size_t>(rowBytes) * static_cast<size_t>(gray.height), 0);
    for (int32_t y = 0; y < gray.height; ++y) {
        const uint8_t* src = gray.pixels.data() + static_cast<size_t>(y) * gray.width;
        uint8_t* dst = packed.data() + static_cast<size_t>(y) * rowBytes;
        for (int32_t x = 0; x < gray.width; ++x) {
            if (src[x] >= 128) {
                dst[x >> 3] |= static_cast<uint8_t>(1u << (7 - (x & 7)));
            }
        }
    }
    return packed;
}

/// PDF standard PackBits /RunLengthDecode encoder (ends with EOD byte 0x80).
std::vector<uint8_t> encodeRunLength(const std::vector<uint8_t>& src) {
    std::vector<uint8_t> out;
    out.reserve(src.size() / 2u + 16u);
    size_t i = 0;
    const size_t n = src.size();
    while (i < n) {
        // Check for run of identical bytes >= 3
        size_t run = 1;
        while (i + run < n && run < 128 && src[i + run] == src[i]) ++run;
        if (run >= 3) {
            out.push_back(static_cast<uint8_t>(257u - run));
            out.push_back(src[i]);
            i += run;
        } else {
            const size_t litStart = i;
            size_t litLen = 0;
            while (i < n && litLen < 128) {
                if (i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                ++i;
                ++litLen;
            }
            out.push_back(static_cast<uint8_t>(litLen - 1u));
            out.insert(out.end(), src.begin() + static_cast<ptrdiff_t>(litStart),
                       src.begin() + static_cast<ptrdiff_t>(litStart + litLen));
        }
    }
    out.push_back(0x80u); // EOD marker
    return out;
}

std::string fmtPt(double v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << v;
    return oss.str();
}

} // namespace

bool writePdf(std::string_view outputPathUtf8,
              std::span<const PdfPageInput> pages,
              const PdfMetadata& metadata) {
    if (pages.empty()) return false;

    const auto outPath = u8path(outputPathUtf8);
    if (outPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
    }

#if defined(_WIN32)
    FILE* f = _wfopen(outPath.wstring().c_str(), L"wb");
#else
    FILE* f = std::fopen(outPath.string().c_str(), "wb");
#endif
    if (!f) return false;

    size_t bytePos = 0;
    auto writeRaw = [&](const void* data, size_t len) -> bool {
        if (len == 0) return true;
        const size_t wrote = std::fwrite(data, 1, len, f);
        bytePos += wrote;
        return wrote == len;
    };
    auto writeStr = [&](std::string_view s) -> bool {
        return writeRaw(s.data(), s.size());
    };

    // Object numbering:
    // 1: Catalog
    // 2: Pages
    // 3: Info
    // For page i (0..N-1):
    //   imgObj     = 4 + i * 3 + 0
    //   contentObj = 4 + i * 3 + 1
    //   pageObj    = 4 + i * 3 + 2
    const size_t nPages = pages.size();
    const size_t numObjects = 3 + nPages * 3;
    std::vector<size_t> offsets(numObjects + 1, 0);

    bool ok = writeStr("%PDF-1.7\n%\xE2\xE3\xCF\xD3\n");

    auto beginObj = [&](size_t objId) {
        offsets[objId] = bytePos;
        ok = ok && writeStr(std::to_string(objId) + " 0 obj\n");
    };
    auto endObj = [&]() {
        ok = ok && writeStr("\nendobj\n");
    };

    // Obj 1: Catalog
    beginObj(1);
    ok = ok && writeStr("<< /Type /Catalog /Pages 2 0 R >>");
    endObj();

    // Obj 2: Pages
    beginObj(2);
    {
        std::string kids;
        for (size_t i = 0; i < nPages; ++i) {
            if (i > 0) kids.push_back(' ');
            kids += std::to_string(4 + i * 3 + 2) + " 0 R";
        }
        ok = ok && writeStr("<< /Type /Pages /Count " + std::to_string(nPages) +
                            " /Kids [ " + kids + " ] >>");
    }
    endObj();

    // Obj 3: Info
    beginObj(3);
    {
        std::string info = "<<";
        if (!metadata.title.empty()) info += " /Title (" + escapePdfString(metadata.title) + ")";
        if (!metadata.author.empty()) info += " /Author (" + escapePdfString(metadata.author) + ")";
        info += " /Creator (" + escapePdfString(metadata.creator) + ")";
        info += " /Producer (" + escapePdfString(metadata.creator) + ") >>";
        ok = ok && writeStr(info);
    }
    endObj();

    for (size_t i = 0; i < nPages && ok; ++i) {
        const auto& pg = pages[i];
        if (!pg.image || pg.image->empty()) { ok = false; break; }
        const int32_t dpi = std::clamp(pg.dpi > 0 ? pg.dpi : pg.image->dpi, 72, 2400);
        const double wPt = 72.0 * static_cast<double>(pg.image->width) / static_cast<double>(dpi);
        const double hPt = 72.0 * static_cast<double>(pg.image->height) / static_cast<double>(dpi);

        const size_t imgObj = 4 + i * 3 + 0;
        const size_t contentObj = 4 + i * 3 + 1;
        const size_t pageObj = 4 + i * 3 + 2;

        // Image XObject stream
        beginObj(imgObj);
        if (pg.is_binary_1bit) {
            const ImageBuffer gray = pg.image->toGray8();
            const auto packed = pack1BitRowAligned(gray);
            const auto rle = encodeRunLength(packed);
            std::string dict = "<< /Type /XObject /Subtype /Image"
                               " /Width " + std::to_string(gray.width) +
                               " /Height " + std::to_string(gray.height) +
                               " /ColorSpace /DeviceGray /BitsPerComponent 1"
                               " /Filter /RunLengthDecode"
                               " /Length " + std::to_string(rle.size()) + " >>\nstream\n";
            ok = ok && writeStr(dict) && writeRaw(rle.data(), rle.size()) && writeStr("\nendstream");
        } else {
            const bool isGray = (pg.image->channels == 1 || pg.image->channels == 2);
            const auto jpg = encodeJpegToMemory(*pg.image, pg.jpeg_quality, dpi);
            if (jpg.empty()) { ok = false; break; }
            std::string dict = "<< /Type /XObject /Subtype /Image"
                               " /Width " + std::to_string(pg.image->width) +
                               " /Height " + std::to_string(pg.image->height) +
                               " /ColorSpace " + std::string(isGray ? "/DeviceGray" : "/DeviceRGB") +
                               " /BitsPerComponent 8 /Filter /DCTDecode"
                               " /Length " + std::to_string(jpg.size()) + " >>\nstream\n";
            ok = ok && writeStr(dict) && writeRaw(jpg.data(), jpg.size()) && writeStr("\nendstream");
        }
        endObj();

        // Content stream
        const std::string content = "q\n" + fmtPt(wPt) + " 0 0 " + fmtPt(hPt) + " 0 0 cm\n/Im0 Do\nQ\n";
        beginObj(contentObj);
        ok = ok && writeStr("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" +
                            content + "endstream");
        endObj();

        // Page dictionary
        beginObj(pageObj);
        ok = ok && writeStr("<< /Type /Page /Parent 2 0 R"
                            " /MediaBox [ 0 0 " + fmtPt(wPt) + " " + fmtPt(hPt) + " ]"
                            " /Resources << /XObject << /Im0 " + std::to_string(imgObj) + " 0 R >> >>"
                            " /Contents " + std::to_string(contentObj) + " 0 R >>");
        endObj();
    }

    // xref table
    const size_t xrefPos = bytePos;
    ok = ok && writeStr("xref\n0 " + std::to_string(numObjects + 1) + "\n");
    ok = ok && writeStr("0000000000 65535 f \n");
    for (size_t id = 1; id <= numObjects; ++id) {
        char entry[32];
        std::snprintf(entry, sizeof(entry), "%010zu 00000 n \n", offsets[id]);
        ok = ok && writeStr(entry);
    }

    ok = ok && writeStr("trailer\n<< /Size " + std::to_string(numObjects + 1) +
                        " /Root 1 0 R /Info 3 0 R >>\nstartxref\n" +
                        std::to_string(xrefPos) + "\n%%EOF\n");

    std::fclose(f);
    return ok;
}

} // namespace sss
