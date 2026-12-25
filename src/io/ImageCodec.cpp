#include "io/ImageCodec.h"
#include "common/Utf8.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace sss {

namespace {

FILE* openUtf8File(std::string_view pathUtf8, const char* mode) {
#if defined(_WIN32)
    return _wfopen(toWide(pathUtf8).c_str(), toWide(mode).c_str());
#else
    return std::fopen(std::string(pathUtf8).c_str(), mode);
#endif
}

std::vector<uint8_t> readAllBytes(std::string_view pathUtf8) {
    FILE* f = openUtf8File(pathUtf8, "rb");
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

bool writeAllBytes(std::string_view pathUtf8, const std::vector<uint8_t>& data) {
    const auto p = u8path(pathUtf8);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    FILE* f = openUtf8File(pathUtf8, "wb");
    if (!f) return false;
    const size_t wrote = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
    return wrote == data.size();
}

uint16_t readU16(const uint8_t* p, bool le) noexcept {
    return le ? static_cast<uint16_t>(p[0] | (p[1] << 8))
              : static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t readU32(const uint8_t* p, bool le) noexcept {
    if (le) {
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void writeU16LE(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void writeU32LE(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void writeU32BE(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

uint32_t crc32(const uint8_t* data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

// Baseline TIFF 6.0 decoder (uncompressed or PackBits, 8-bit gray or 24-bit RGB)
ImageBuffer decodeBaselineTiff(const std::vector<uint8_t>& data, bool infoOnly, ImageInfo* outInfo) {
    if (data.size() < 8) return {};
    const bool le = (data[0] == 'I' && data[1] == 'I');
    const bool be = (data[0] == 'M' && data[1] == 'M');
    if (!le && !be) return {};
    if (readU16(data.data() + 2, le) != 42) return {};
    const uint32_t ifdOffset = readU32(data.data() + 4, le);
    if (ifdOffset + 2 > data.size()) return {};

    uint32_t w = 0, h = 0;
    uint16_t samples = 1, bits = 8, compression = 1, photo = 1;
    uint32_t rowsPerStrip = 0;
    std::vector<uint32_t> stripOffsets, stripCounts;
    double xRes = 300.0;

    auto readTagValuesU32 = [&](uint16_t type, uint32_t count, const uint8_t* valPtr) -> std::vector<uint32_t> {
        std::vector<uint32_t> vals;
        const size_t elemSz = (type == 3) ? 2 : 4;
        if (count * elemSz <= 4) {
            for (uint32_t i = 0; i < count; ++i) {
                vals.push_back(type == 3 ? readU16(valPtr + i * 2, le) : readU32(valPtr + i * 4, le));
            }
        } else {
            const uint32_t off = readU32(valPtr, le);
            if (static_cast<size_t>(off) + static_cast<size_t>(count) * elemSz <= data.size()) {
                for (uint32_t i = 0; i < count; ++i) {
                    const uint8_t* p = data.data() + off + i * elemSz;
                    vals.push_back(type == 3 ? readU16(p, le) : readU32(p, le));
                }
            }
        }
        return vals;
    };

    const uint16_t numEntries = readU16(data.data() + ifdOffset, le);
    for (uint16_t i = 0; i < numEntries; ++i) {
        const size_t eo = ifdOffset + 2u + static_cast<size_t>(i) * 12u;
        if (eo + 12u > data.size()) break;
        const uint16_t tag = readU16(data.data() + eo, le);
        const uint16_t type = readU16(data.data() + eo + 2, le);
        const uint32_t count = readU32(data.data() + eo + 4, le);
        const uint8_t* valPtr = data.data() + eo + 8;

        if (tag == 256) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) w = v[0]; }
        else if (tag == 257) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) h = v[0]; }
        else if (tag == 258) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) bits = static_cast<uint16_t>(v[0]); }
        else if (tag == 259) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) compression = static_cast<uint16_t>(v[0]); }
        else if (tag == 262) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) photo = static_cast<uint16_t>(v[0]); }
        else if (tag == 273) { stripOffsets = readTagValuesU32(type, count, valPtr); }
        else if (tag == 277) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) samples = static_cast<uint16_t>(v[0]); }
        else if (tag == 278) { auto v = readTagValuesU32(type, 1, valPtr); if (!v.empty()) rowsPerStrip = v[0]; }
        else if (tag == 279) { stripCounts = readTagValuesU32(type, count, valPtr); }
        else if (tag == 282 && type == 5 && count >= 1) {
            const uint32_t off = readU32(valPtr, le);
            if (static_cast<size_t>(off) + 8u <= data.size()) {
                const uint32_t num = readU32(data.data() + off, le);
                const uint32_t den = readU32(data.data() + off + 4, le);
                if (den > 0) xRes = static_cast<double>(num) / static_cast<double>(den);
            }
        }
    }

    if (w == 0 || h == 0) return {};
    if (outInfo) {
        outInfo->width = static_cast<int32_t>(w);
        outInfo->height = static_cast<int32_t>(h);
        outInfo->channels = static_cast<int32_t>(samples);
        outInfo->valid = true;
    }
    if (infoOnly) return {};

    if (bits != 8 || (samples != 1 && samples != 3 && samples != 4) ||
        (compression != 1 && compression != 32773) ||
        stripOffsets.empty() || stripOffsets.size() != stripCounts.size()) {
        return {};
    }
    if (rowsPerStrip == 0) rowsPerStrip = h;

    ImageBuffer out;
    out.width = static_cast<int32_t>(w);
    out.height = static_cast<int32_t>(h);
    out.channels = static_cast<int32_t>(samples);
    out.dpi = static_cast<int32_t>(std::clamp(std::lround(xRes), 72L, 1200L));
    out.pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * samples, 255);

    const size_t rowBytes = static_cast<size_t>(w) * samples;
    for (size_t s = 0; s < stripOffsets.size(); ++s) {
        const uint32_t off = stripOffsets[s];
        const uint32_t cnt = stripCounts[s];
        if (static_cast<size_t>(off) + cnt > data.size()) break;
        const uint32_t yStart = static_cast<uint32_t>(s) * rowsPerStrip;
        const uint32_t yEnd = std::min(h, yStart + rowsPerStrip);
        const size_t expectBytes = static_cast<size_t>(yEnd - yStart) * rowBytes;
        uint8_t* dst = out.pixels.data() + static_cast<size_t>(yStart) * rowBytes;

        if (compression == 1) {
            std::memcpy(dst, data.data() + off, std::min<size_t>(cnt, expectBytes));
        } else {
            // PackBits
            size_t inPos = off;
            const size_t inEnd = off + cnt;
            size_t outPos = 0;
            while (inPos < inEnd && outPos < expectBytes) {
                const int8_t n = static_cast<int8_t>(data[inPos++]);
                if (n >= 0) {
                    const size_t copyLen = static_cast<size_t>(n) + 1u;
                    const size_t take = std::min({copyLen, inEnd - inPos, expectBytes - outPos});
                    std::memcpy(dst + outPos, data.data() + inPos, take);
                    inPos += take;
                    outPos += take;
                } else if (n != -128 && inPos < inEnd) {
                    const size_t rep = static_cast<size_t>(1 - static_cast<int>(n));
                    const uint8_t val = data[inPos++];
                    const size_t take = std::min(rep, expectBytes - outPos);
                    std::memset(dst + outPos, val, take);
                    outPos += take;
                }
            }
        }
    }
    if (samples == 1 && photo == 0) {
        // WhiteIsZero -> convert to BlackIsZero
        for (uint8_t& px : out.pixels) px = static_cast<uint8_t>(255 - px);
    }
    return out;
}

void stbiWriteCallback(void* context, void* data, int size) {
    if (!context || !data || size <= 0) return;
    auto* vec = static_cast<std::vector<uint8_t>*>(context);
    const auto* bytes = static_cast<const uint8_t*>(data);
    vec->insert(vec->end(), bytes, bytes + size);
}

void patchJpegJfifDpi(std::vector<uint8_t>& jpg, int dpi) {
    if (jpg.size() < 20 || jpg[0] != 0xFF || jpg[1] != 0xD8) return;
    const uint16_t d = static_cast<uint16_t>(std::clamp(dpi, 72, 2400));
    // Look for existing JFIF APP0 marker
    if (jpg[2] == 0xFF && jpg[3] == 0xE0 && jpg.size() >= 20 &&
        std::memcmp(jpg.data() + 6, "JFIF\0", 5) == 0) {
        jpg[13] = 1; // units: dots per inch
        jpg[14] = static_cast<uint8_t>((d >> 8) & 0xFFu);
        jpg[15] = static_cast<uint8_t>(d & 0xFFu);
        jpg[16] = static_cast<uint8_t>((d >> 8) & 0xFFu);
        jpg[17] = static_cast<uint8_t>(d & 0xFFu);
        return;
    }
    // Insert a minimal 18-byte JFIF APP0 segment right after SOI
    const std::array<uint8_t, 18> jfif = {
        0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00,
        0x01, 0x01, 0x01,
        static_cast<uint8_t>((d >> 8) & 0xFFu), static_cast<uint8_t>(d & 0xFFu),
        static_cast<uint8_t>((d >> 8) & 0xFFu), static_cast<uint8_t>(d & 0xFFu),
        0x00, 0x00
    };
    jpg.insert(jpg.begin() + 2, jfif.begin(), jfif.end());
}

void injectPngPhysChunk(std::vector<uint8_t>& png, int dpi) {
    // PNG signature (8) + IHDR length (4) + "IHDR" (4) + IHDR data (13) + CRC (4) = 33 bytes
    if (png.size() < 33) return;
    const uint32_t ppu = static_cast<uint32_t>(std::lround(std::clamp(dpi, 72, 2400) * 39.37007874));
    std::vector<uint8_t> chunk;
    chunk.reserve(21);
    writeU32BE(chunk, 9u);
    chunk.push_back('p'); chunk.push_back('H'); chunk.push_back('Y'); chunk.push_back('s');
    writeU32BE(chunk, ppu);
    writeU32BE(chunk, ppu);
    chunk.push_back(1u); // meters
    const uint32_t c = crc32(chunk.data() + 4, 13);
    writeU32BE(chunk, c);
    png.insert(png.begin() + 33, chunk.begin(), chunk.end());
}

} // namespace

bool isSupportedImageExtension(std::string_view pathUtf8) {
    const std::string ext = toLowerAscii(pathToUtf8(u8path(pathUtf8).extension()));
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".bmp" ||
           ext == ".tif" || ext == ".tiff";
}

bool isPdfExtension(std::string_view pathUtf8) {
    return toLowerAscii(pathToUtf8(u8path(pathUtf8).extension())) == ".pdf";
}

ImageInfo probeImageHeader(std::string_view pathUtf8) {
    ImageInfo info{};
    const std::string ext = toLowerAscii(pathToUtf8(u8path(pathUtf8).extension()));
    if (ext == ".tif" || ext == ".tiff") {
        const auto bytes = readAllBytes(pathUtf8);
        decodeBaselineTiff(bytes, true, &info);
        return info;
    }
    FILE* f = openUtf8File(pathUtf8, "rb");
    if (!f) return info;
    int w = 0, h = 0, comp = 0;
    if (stbi_info_from_file(f, &w, &h, &comp) != 0 && w > 0 && h > 0) {
        info.width = w;
        info.height = h;
        info.channels = comp;
        info.valid = true;
    }
    std::fclose(f);
    return info;
}

ImageBuffer loadImageRaw(std::string_view pathUtf8) {
    const std::string ext = toLowerAscii(pathToUtf8(u8path(pathUtf8).extension()));
    if (ext == ".tif" || ext == ".tiff") {
        const auto bytes = readAllBytes(pathUtf8);
        return decodeBaselineTiff(bytes, false, nullptr);
    }
    FILE* f = openUtf8File(pathUtf8, "rb");
    if (!f) return {};
    int w = 0, h = 0, comp = 0;
    unsigned char* raw = stbi_load_from_file(f, &w, &h, &comp, 0);
    std::fclose(f);
    if (!raw || w <= 0 || h <= 0 || comp <= 0) {
        if (raw) stbi_image_free(raw);
        return {};
    }
    ImageBuffer out;
    out.width = w;
    out.height = h;
    out.channels = comp;
    out.dpi = 300;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(comp);
    out.pixels.assign(raw, raw + total);
    stbi_image_free(raw);
    return out;
}

std::vector<uint8_t> encodeJpegToMemory(const ImageBuffer& img, int quality, int dpi) {
    if (img.empty()) return {};
    const ImageBuffer* src = &img;
    ImageBuffer converted;
    if (img.channels == 2) {
        converted = img.toGray8();
        src = &converted;
    } else if (img.channels == 4) {
        converted.width = img.width;
        converted.height = img.height;
        converted.channels = 3;
        converted.dpi = img.dpi;
        const size_t n = static_cast<size_t>(img.width) * static_cast<size_t>(img.height);
        converted.pixels.resize(n * 3u);
        for (size_t i = 0; i < n; ++i) {
            converted.pixels[i * 3 + 0] = img.pixels[i * 4 + 0];
            converted.pixels[i * 3 + 1] = img.pixels[i * 4 + 1];
            converted.pixels[i * 3 + 2] = img.pixels[i * 4 + 2];
        }
        src = &converted;
    }
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(src->width) * src->height / 4u + 1024u);
    const int ok = stbi_write_jpg_to_func(
        stbiWriteCallback, &out, src->width, src->height, src->channels,
        src->pixels.data(), std::clamp(quality, 40, 100));
    if (ok == 0 || out.empty()) return {};
    patchJpegJfifDpi(out, dpi > 0 ? dpi : src->dpi);
    return out;
}

std::vector<uint8_t> encodePngToMemory(const ImageBuffer& img, int dpi) {
    if (img.empty()) return {};
    std::vector<uint8_t> out;
    const int ok = stbi_write_png_to_func(
        stbiWriteCallback, &out, img.width, img.height, img.channels,
        img.pixels.data(), img.width * img.channels);
    if (ok == 0 || out.empty()) return {};
    injectPngPhysChunk(out, dpi > 0 ? dpi : img.dpi);
    return out;
}

bool saveJpeg(std::string_view pathUtf8, const ImageBuffer& img, int dpi, int quality) {
    const auto bytes = encodeJpegToMemory(img, quality, dpi);
    if (bytes.empty()) return false;
    return writeAllBytes(pathUtf8, bytes);
}

bool savePng(std::string_view pathUtf8, const ImageBuffer& img, int dpi) {
    const auto bytes = encodePngToMemory(img, dpi);
    if (bytes.empty()) return false;
    return writeAllBytes(pathUtf8, bytes);
}

bool saveTiff(std::string_view pathUtf8, const ImageBuffer& img, int dpi) {
    if (img.empty()) return false;
    const uint16_t samples = static_cast<uint16_t>((img.channels == 1) ? 1 : 3);
    ImageBuffer tmp;
    const ImageBuffer* src = &img;
    if (img.channels != 1 && img.channels != 3) {
        if (img.channels == 2) { tmp = img.toGray8(); src = &tmp; }
        else {
            tmp.width = img.width; tmp.height = img.height; tmp.channels = 3;
            const size_t n = static_cast<size_t>(img.width) * img.height;
            tmp.pixels.resize(n * 3u);
            for (size_t i = 0; i < n; ++i) {
                tmp.pixels[i * 3 + 0] = img.pixels[i * 4 + 0];
                tmp.pixels[i * 3 + 1] = img.pixels[i * 4 + 1];
                tmp.pixels[i * 3 + 2] = img.pixels[i * 4 + 2];
            }
            src = &tmp;
        }
    }

    const uint32_t w = static_cast<uint32_t>(src->width);
    const uint32_t h = static_cast<uint32_t>(src->height);
    const uint32_t stripBytes = static_cast<uint32_t>(src->pixels.size());
    const uint32_t targetDpi = static_cast<uint32_t>(std::clamp(dpi > 0 ? dpi : src->dpi, 72, 2400));

    // Layout: Header(8) + IFD(2 + 12*12 + 4 = 150) + extra(BitsPerSample for RGB + XRes + YRes) + pixel strip
    const uint16_t numTags = 12;
    const uint32_t ifdOffset = 8;
    uint32_t extraOffset = ifdOffset + 2 + numTags * 12 + 4;
    const uint32_t bpsOffset = extraOffset;
    if (samples == 3) extraOffset += 6;
    const uint32_t xResOffset = extraOffset; extraOffset += 8;
    const uint32_t yResOffset = extraOffset; extraOffset += 8;
    const uint32_t pixelOffset = extraOffset;

    std::vector<uint8_t> out;
    out.reserve(pixelOffset + stripBytes);
    out.push_back('I'); out.push_back('I');
    writeU16LE(out, 42);
    writeU32LE(out, ifdOffset);

    writeU16LE(out, numTags);
    auto addTag = [&](uint16_t tag, uint16_t type, uint32_t count, uint32_t val) {
        writeU16LE(out, tag);
        writeU16LE(out, type);
        writeU32LE(out, count);
        writeU32LE(out, val);
    };
    addTag(254, 4, 1, 0);                                     // NewSubfileType
    addTag(256, 4, 1, w);                                     // ImageWidth
    addTag(257, 4, 1, h);                                     // ImageLength
    addTag(258, 3, samples, samples == 1 ? 8u : bpsOffset);   // BitsPerSample
    addTag(259, 3, 1, 1);                                     // Compression: None
    addTag(262, 3, 1, samples == 1 ? 1u : 2u);                // Photometric: BlackIsZero / RGB
    addTag(273, 4, 1, pixelOffset);                           // StripOffsets
    addTag(277, 3, 1, samples);                               // SamplesPerPixel
    addTag(278, 4, 1, h);                                     // RowsPerStrip
    addTag(279, 4, 1, stripBytes);                            // StripByteCounts
    addTag(282, 5, 1, xResOffset);                            // XResolution
    addTag(283, 5, 1, yResOffset);                            // YResolution
    writeU32LE(out, 0);                                       // next IFD = none

    if (samples == 3) {
        writeU16LE(out, 8); writeU16LE(out, 8); writeU16LE(out, 8);
    }
    writeU32LE(out, targetDpi); writeU32LE(out, 1);
    writeU32LE(out, targetDpi); writeU32LE(out, 1);
    out.insert(out.end(), src->pixels.begin(), src->pixels.end());
    return writeAllBytes(pathUtf8, out);
}

} // namespace sss
