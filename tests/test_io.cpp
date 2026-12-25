#include <catch2/catch_all.hpp>

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "common/Sha256.h"
#include "common/Utf8.h"
#include "io/ImageCodec.h"
#include "io/PdfReader.h"
#include "io/PdfWriter.h"
#include "test_helpers.h"

TEST_CASE("SHA-256 detects exact duplicates accurately", "[io][sha256]") {
    const std::string emptyHash = sss::sha256Bytes({});
    CHECK(emptyHash == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    sss_test::TempDir dir;
    const auto a = dir.filePath("orig.png");
    const auto b = dir.filePath("copy.png");
    const auto img = sss_test::makeSyntheticScorePage(200, 280);
    REQUIRE(sss::savePng(a, img, 300));
    std::filesystem::copy_file(sss::u8path(a), sss::u8path(b));
    CHECK(sss::sha256File(a) == sss::sha256File(b));
}

TEST_CASE("ImageCodec roundtrips JPEG, PNG and TIFF with accurate DPI headers", "[io][codec]") {
    sss_test::TempDir dir;
    const auto img = sss_test::makeSyntheticScorePage(320, 440);

    const std::string jpgPath = dir.filePath("test_300.jpg");
    const std::string pngPath = dir.filePath("test_600.png");
    const std::string tifPath = dir.filePath("test_300.tif");

    REQUIRE(sss::saveJpeg(jpgPath, img, 300, 92));
    REQUIRE(sss::savePng(pngPath, img, 600));
    REQUIRE(sss::saveTiff(tifPath, img, 300));

    // Verify JFIF APP0 DPI = 300
    {
        std::ifstream f(sss::u8path(jpgPath), std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        REQUIRE(bytes.size() > 20);
        CHECK(bytes[13] == 1);
        const uint16_t xd = static_cast<uint16_t>((bytes[14] << 8) | bytes[15]);
        CHECK(xd == 300);
    }

    // Verify PNG pHYs chunk present
    {
        std::ifstream f(sss::u8path(pngPath), std::ios::binary);
        std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        CHECK(raw.find("pHYs") != std::string::npos);
    }

    const auto decJpg = sss::loadImageRaw(jpgPath);
    const auto decPng = sss::loadImageRaw(pngPath);
    const auto decTif = sss::loadImageRaw(tifPath);
    CHECK(decJpg.width == 320);
    CHECK(decJpg.height == 440);
    CHECK(decPng.width == 320);
    CHECK(decPng.height == 440);
    CHECK(decTif.width == 320);
    CHECK(decTif.height == 440);
    CHECK(decTif.dpi == 300);
}

TEST_CASE("Native PDF 1.7 writer emits valid multi-page Grayscale + 1-bit B&W PDFs", "[io][pdf]") {
    sss_test::TempDir dir;
    const auto grayPage = sss_test::makeSyntheticScorePage(400, 560);
    sss::ImageBuffer bwPage = grayPage;
    for (auto& px : bwPage.pixels) px = (px < 128) ? 0 : 255;

    const std::string pdfPath = dir.filePath("output.pdf");
    const std::vector<sss::PdfPageInput> inputs = {
        {&grayPage, 300, false, 90},
        {&bwPage, 300, true, 90}
    };
    sss::PdfMetadata meta;
    meta.title = "Test Hymnal";
    meta.author = "Gauderio Tools";
    REQUIRE(sss::writePdf(pdfPath, inputs, meta));

    std::ifstream f(sss::u8path(pdfPath), std::ios::binary);
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(raw.starts_with("%PDF-1.7"));
    CHECK(raw.find("/DCTDecode") != std::string::npos);
    CHECK(raw.find("/RunLengthDecode") != std::string::npos);
    CHECK(raw.find("/Count 2") != std::string::npos);
    CHECK(raw.find("%%EOF") != std::string::npos);

    if (sss::PdfReader::instance().isAvailable()) {
        CHECK(sss::PdfReader::instance().pageCount(pdfPath) == 2);
        const auto rendered = sss::PdfReader::instance().renderPage(pdfPath, 0, 150);
        CHECK(rendered.width == 200);
        CHECK(rendered.height == 280);
        CHECK(rendered.channels == 3);
    }
}
