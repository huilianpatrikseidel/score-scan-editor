#include "common/Utf8.h"

#include <algorithm>
#include <cctype>
#include <cstdint>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace sss {

std::wstring toWide(std::string_view utf8) {
    if (utf8.empty()) return {};
#if defined(_WIN32)
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        out.data(), needed);
    return out;
#else
    return std::wstring(utf8.begin(), utf8.end());
#endif
}

std::string fromWide(std::wstring_view wide) {
    if (wide.empty()) return {};
#if defined(_WIN32)
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        out.data(), needed, nullptr, nullptr);
    return out;
#else
    std::string out;
    out.reserve(wide.size());
    for (wchar_t ch : wide) out.push_back(static_cast<char>(ch));
    return out;
#endif
}

std::filesystem::path u8path(std::string_view utf8) {
#if defined(_WIN32)
    return std::filesystem::path(toWide(utf8));
#else
    return std::filesystem::path(utf8);
#endif
}

std::string pathToUtf8(const std::filesystem::path& p) {
#if defined(_WIN32)
    return fromWide(p.wstring());
#else
    return p.string();
#endif
}

std::string toLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

namespace {

uint32_t decodeUtf8(std::string_view s, size_t& i) noexcept {
    const auto b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80) { ++i; return b0; }
    if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
        const uint32_t cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
        i += 2;
        return cp;
    }
    if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
        const uint32_t cp = ((b0 & 0x0F) << 12) |
                            ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
                            (static_cast<unsigned char>(s[i + 2]) & 0x3F);
        i += 3;
        return cp;
    }
    if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
        const uint32_t cp = ((b0 & 0x07) << 18) |
                            ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
                            ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) |
                            (static_cast<unsigned char>(s[i + 3]) & 0x3F);
        i += 4;
        return cp;
    }
    ++i;
    return '?';
}

char foldLatinToAscii(uint32_t cp) noexcept {
    if (cp >= 'A' && cp <= 'Z') return static_cast<char>(cp - 'A' + 'a');
    if (cp < 128) return static_cast<char>(cp);
    // Common Portuguese/Latin-1 diacritics
    switch (cp) {
        case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4:
        case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: return 'a';
        case 0x00C7: case 0x00E7: return 'c';
        case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB:
        case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB: return 'e';
        case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF:
        case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF: return 'i';
        case 0x00D1: case 0x00F1: return 'n';
        case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6:
        case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: return 'o';
        case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC:
        case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC: return 'u';
        default: return '-';
    }
}

} // namespace

std::string slugifyAscii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool lastDash = true;
    size_t i = 0;
    while (i < text.size()) {
        const uint32_t cp = decodeUtf8(text, i);
        const char ch = foldLatinToAscii(cp);
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            out.push_back(ch);
            lastDash = false;
        } else if (ch == '_' || ch == '-' || ch == ' ' || ch == '.' || ch == '/' || ch == '\\') {
            if (ch == '_' && !out.empty() && out.back() != '_') {
                out.push_back('_');
                lastDash = true;
            } else if (!lastDash) {
                out.push_back('-');
                lastDash = true;
            }
        }
    }
    while (!out.empty() && (out.back() == '-' || out.back() == '_')) out.pop_back();
    if (out.empty()) out = "documento";
    return out;
}

bool naturalLess(std::string_view a, std::string_view b) noexcept {
    size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size()) {
        const auto ca = static_cast<unsigned char>(a[ia]);
        const auto cb = static_cast<unsigned char>(b[ib]);
        const bool da = std::isdigit(ca) != 0;
        const bool db = std::isdigit(cb) != 0;
        if (da && db) {
            size_t za = ia, zb = ib;
            while (za < a.size() && a[za] == '0') ++za;
            while (zb < b.size() && b[zb] == '0') ++zb;
            size_t ea = za, eb = zb;
            while (ea < a.size() && std::isdigit(static_cast<unsigned char>(a[ea]))) ++ea;
            while (eb < b.size() && std::isdigit(static_cast<unsigned char>(b[eb]))) ++eb;
            const size_t la = ea - za;
            const size_t lb = eb - zb;
            if (la != lb) return la < lb;
            for (size_t k = 0; k < la; ++k) {
                if (a[za + k] != b[zb + k]) return a[za + k] < b[zb + k];
            }
            const size_t rawLa = ea - ia;
            const size_t rawLb = eb - ib;
            if (rawLa != rawLb) return rawLa < rawLb;
            ia = ea;
            ib = eb;
        } else {
            const int la = std::tolower(ca);
            const int lb = std::tolower(cb);
            if (la != lb) return la < lb;
            ++ia;
            ++ib;
        }
    }
    return a.size() < b.size();
}

} // namespace sss
