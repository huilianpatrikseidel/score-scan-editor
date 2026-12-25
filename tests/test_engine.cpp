#include <catch2/catch_all.hpp>

#include <cmath>

#include "engine/GpuComputeEngine.h"
#include "engine/OrientationSplit.h"
#include "engine/RestoreAutoMasks.h"
#include "engine/StaffCylindricalDewarp.h"
#include "test_helpers.h"

TEST_CASE("Orientation and 2-page spread zero-ink gutter split", "[engine][split]") {
    const auto upright = sss_test::makeSyntheticScorePage(600, 840);
    const auto sideways = upright.rotateCw(270); // needs 90 CW to become upright

    const auto rSide = sss::detectOrientationAndSplit(sideways, sss::DocumentProfile::MusicScore);
    CHECK((rSide.rotation_cw == 90 || rSide.rotation_cw == 270));
    CHECK_FALSE(rSide.is_spread);

    const auto spread = sss_test::makeSyntheticSpread(500, 700);
    const auto rSpread = sss::detectOrientationAndSplit(spread, sss::DocumentProfile::MusicScore);
    CHECK(rSpread.rotation_cw == 0);
    CHECK(rSpread.is_spread);
    CHECK(std::fabs(rSpread.spine_x_norm - 0.50f) < 0.025f);

    const auto [left, right] = sss::splitSpread(spread, rSpread.spine_x_norm);
    CHECK(left.width > 450);
    CHECK(right.width > 450);
}

TEST_CASE("4-corner staff + cylindrical spline dewarping flattens bow without italic shear and preserves header/footer", "[engine][dewarp]") {
    const auto bowed = sss_test::makeSyntheticScorePage(1000, 1400, /*bowPx=*/26.0f, /*tiltPx=*/10.0f);
    const auto geom = sss::detectPageGeometry(bowed, sss::DocumentProfile::MusicScore);

    // Ensure top spline captured real bow (center dips below endpoints chord)
    REQUIRE(geom.top_spline.size() >= 6);
    const float endAvgY = 0.5f * (geom.top_spline.front().y + geom.top_spline.back().y);
    const size_t midIdx = geom.top_spline.size() / 2;
    const float midY = 0.5f * (geom.top_spline[midIdx - 1].y + geom.top_spline[midIdx].y);
    CHECK(midY > endAvgY + 0.006f);

    const auto flat = sss::dewarpPage(bowed, geom, 300, 1000);
    REQUIRE_FALSE(flat.empty());

    // Measure residual bow across the first staff line in output image (should be flattened dramatically)
    const auto findTopLineY = [&](int col) -> int {
        for (int y = static_cast<int>(flat.height * 0.10f); y < static_cast<int>(flat.height * 0.30f); ++y) {
            if (flat.pixels[static_cast<size_t>(y) * flat.width + col] < 90) return y;
        }
        return -1;
    };
    const int yL = findTopLineY(static_cast<int>(flat.width * 0.20f));
    const int yM = findTopLineY(static_cast<int>(flat.width * 0.50f));
    const int yR = findTopLineY(static_cast<int>(flat.width * 0.80f));
    REQUIRE(yL > 0);
    REQUIRE(yM > 0);
    REQUIRE(yR > 0);
    const float residualBow = std::fabs(static_cast<float>(yM) - 0.5f * (yL + yR));
    CHECK(residualBow < 5.0f);

    // Verify header title/number above top staff AND curiosity box below bottom staff remain present!
    int headerInk = 0, boxInk = 0;
    for (int y = 0; y < static_cast<int>(flat.height * 0.11f); ++y) {
        for (int x = 0; x < flat.width; ++x) {
            if (flat.pixels[static_cast<size_t>(y) * flat.width + x] < 100) ++headerInk;
        }
    }
    for (int y = static_cast<int>(flat.height * 0.78f); y < flat.height; ++y) {
        for (int x = 0; x < flat.width; ++x) {
            if (flat.pixels[static_cast<size_t>(y) * flat.width + x] < 120) ++boxInk;
        }
    }
    CHECK(headerInk > 300);
    CHECK(boxInk > 500);
}

TEST_CASE("4-edge Coons-patch variable-node splines straighten curved left/right vertical barlines", "[engine][coons]") {
    constexpr int w = 1000;
    constexpr int h = 1400;
    sss::ImageBuffer img = sss::ImageBuffer::makeGray8(w, h, 248, 300);

    const float sx0 = 0.14f;
    const float sx1 = 0.86f;
    const float sy0 = 0.15f;
    const float sy1 = 0.80f;
    const float bowLeftPx = -22.0f; // curves outward to the left at vertical midpoint

    auto leftXAt = [&](float yNorm) -> int {
        const float v = std::clamp((yNorm - sy0) / (sy1 - sy0), 0.0f, 1.0f);
        return static_cast<int>(std::lround(sx0 * w + bowLeftPx * 4.0f * v * (1.0f - v)));
    };
    const int rightX = static_cast<int>(std::lround(sx1 * w));

    // Draw 4 systems with curved left barlines and straight right barlines
    const int lineGap = 10;
    const int sysTops[4] = {210, 480, 750, 1020};
    for (int s = 0; s < 4; ++s) {
        const int yTop = sysTops[s];
        const int yBot = yTop + 4 * lineGap;
        const int lxTop = leftXAt(static_cast<float>(yTop) / h);
        for (int l = 0; l < 5; ++l) {
            const int yy = yTop + l * lineGap;
            sss_test::fillRectGray(img, lxTop, yy, rightX + 1, yy + 2, 20);
        }
        // Left vertical barline (3px thick) following curved left edge
        for (int y = yTop; y <= yBot; ++y) {
            const int lx = leftXAt(static_cast<float>(y) / h);
            sss_test::fillRectGray(img, lx, y, lx + 3, y + 1, 12);
        }
        // Right vertical barline (3px thick)
        sss_test::fillRectGray(img, rightX - 2, yTop, rightX + 1, yBot + 1, 12);
    }

    // Build PageGeometry with 8 non-uniform nodes along curved left_spline
    sss::PageGeometry geom;
    geom.staff_corners = {{
        {sx0, static_cast<float>(sysTops[0]) / h},
        {sx1, static_cast<float>(sysTops[0]) / h},
        {sx1, static_cast<float>(sysTops[3] + 4 * lineGap) / h},
        {sx0, static_cast<float>(sysTops[3] + 4 * lineGap) / h}
    }};
    geom.content_bounds = {0.06f, 0.08f, 0.88f, 0.84f};
    geom.margin_top_mm = geom.margin_bottom_mm = geom.margin_left_mm = geom.margin_right_mm = 4.0f;
    sss::resetSplinesLinearFromCorners(geom, 6);

    // 8 custom nodes on left_spline (tests N > 6 variable-node cubic spline)
    geom.left_spline.clear();
    const float vKnots[8] = {0.0f, 0.12f, 0.28f, 0.45f, 0.58f, 0.74f, 0.88f, 1.0f};
    for (float v : vKnots) {
        const float yN = geom.staff_corners[0].y + (geom.staff_corners[3].y - geom.staff_corners[0].y) * v;
        const float xN = (sx0 * w + bowLeftPx * 4.0f * v * (1.0f - v)) / w;
        geom.left_spline.push_back({xN, yN});
    }
    REQUIRE(geom.left_spline.size() == 8);

    const auto flat = sss::dewarpPage(img, geom, 300, 1000);
    REQUIRE_FALSE(flat.empty());

    // Sample leftmost dark pixel inside each of the 4 systems' actual vertical spans in the dewarped output
    const float cbY0 = geom.content_bounds.y;
    const float cbY1 = geom.content_bounds.y + geom.content_bounds.h;
    const int padPx = static_cast<int>(std::lround(4.0 * 300.0 / 25.4));
    const int contentH = flat.height - 2 * padPx;

    auto findFirstBarXForSys = [&](int s) -> int {
        const float yMidNorm = (static_cast<float>(sysTops[s]) + 2.0f * lineGap) / h;
        const int yCenter = padPx + static_cast<int>(std::lround((yMidNorm - cbY0) / (cbY1 - cbY0) * contentH));
        for (int dy = -12; dy <= 12; ++dy) {
            const int y = std::clamp(yCenter + dy, 0, flat.height - 1);
            for (int x = 0; x < flat.width / 2; ++x) {
                if (flat.pixels[static_cast<size_t>(y) * flat.width + x] < 90) return x;
            }
        }
        return -1;
    };
    const int xs[4] = {
        findFirstBarXForSys(0),
        findFirstBarXForSys(1),
        findFirstBarXForSys(2),
        findFirstBarXForSys(3)
    };
    int minX = flat.width, maxX = 0;
    for (int x : xs) {
        REQUIRE(x > 0);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
    }
    CHECK((maxX - minX) <= 5);

    // Verify subdividePageSplines expands node counts cleanly (6 -> 11, 8 -> 15)
    sss::subdividePageSplines(geom, sss::kMaxEdgeSplineNodes);
    CHECK(geom.top_spline.size() == 11);
    CHECK(geom.left_spline.size() == 15);
    CHECK(geom.right_spline.size() == 11);
}

TEST_CASE("Restoration modes, automatic masks, Alt+Restore brush and Check Layer X-Ray", "[engine][restore]") {
    const auto src = sss_test::makeSyntheticScorePage(900, 1260, 0.0f, 0.0f, /*addDirtAndStains=*/true);

    sss::RestorationParams params;
    params.color_mode = sss::OutputColorMode::NormalizedGrayscale;
    params.auto_margin_clean = true;
    params.auto_intersystem_clean = true;
    params.auto_despeckle = true;

    const auto resGray = sss::restoreAndCleanPage(src, params);
    REQUIRE_FALSE(resGray.clean_gray_or_bw.empty());
    CHECK_FALSE(resGray.is_binary_1bit);

    // Outer corner dirt blob should be removed to pure white 255
    CHECK(resGray.clean_gray_or_bw.pixels[2 * resGray.clean_gray_or_bw.width + 2] == 255);
    // Faint inter-system smudge should be cleaned to pure white 255
    const size_t smudgeIdx = static_cast<size_t>(src.height * 0.27f) * src.width + static_cast<size_t>(src.width * 0.45f);
    CHECK(resGray.clean_gray_or_bw.pixels[smudgeIdx] == 255);
    // Isolated 2x2 dust speck removed
    const size_t speckIdx = static_cast<size_t>(src.height * 0.50f) * src.width + static_cast<size_t>(src.width * 0.06f);
    CHECK(resGray.clean_gray_or_bw.pixels[speckIdx] == 255);
    // Header hymn number preserved!
    const size_t hdrNumIdx = static_cast<size_t>(src.height * 0.062f) * src.width + static_cast<size_t>(src.width * 0.85f);
    CHECK(resGray.clean_gray_or_bw.pixels[hdrNumIdx] < 100);

    // Sauvola & Wolf-Jolion B&W
    params.color_mode = sss::OutputColorMode::BlackAndWhite;
    params.bw_algo = sss::BwAlgorithm::Sauvola;
    const auto resSauv = sss::restoreAndCleanPage(src, params);
    CHECK(resSauv.is_binary_1bit);
    params.bw_algo = sss::BwAlgorithm::WolfJolion;
    const auto resWolf = sss::restoreAndCleanPage(src, params);
    CHECK(resWolf.is_binary_1bit);

    // Mixed mode preserves grayscale inside framed box
    params.color_mode = sss::OutputColorMode::Mixed;
    const auto resMixed = sss::restoreAndCleanPage(src, params);
    CHECK_FALSE(resMixed.is_binary_1bit);

    // Check Layer X-Ray amplifies near-white stain (230) into high-contrast amber/magenta
    sss::ImageBuffer dirty = sss::ImageBuffer::makeGray8(100, 100, 255);
    dirty.pixels[50 * 100 + 50] = 230;
    const auto xray = sss::renderCheckLayerXRay(dirty);
    CHECK(xray.channels == 4);
    CHECK(xray.pixels[(50 * 100 + 50) * 4 + 0] > 200); // Bright amber/red R channel
    CHECK(xray.pixels[0] < 40);                        // Calm dark charcoal pure white background

    // Retouch Clean + Alt+Restore roundtrip
    sss::RetouchStroke erase;
    erase.restore_original = false;
    erase.radius_norm = 0.03f;
    erase.points = {{0.85f, 0.062f}};
    sss::RetouchStroke restore;
    restore.restore_original = true;
    restore.radius_norm = 0.03f;
    restore.points = {{0.85f, 0.062f}};
    const auto erasedOnly = sss::restoreAndCleanPage(src, {sss::OutputColorMode::NormalizedGrayscale}, {&erase, 1});
    CHECK(erasedOnly.clean_gray_or_bw.pixels[hdrNumIdx] == 255);
    const sss::RetouchStroke pair[2] = {erase, restore};
    const auto restored = sss::restoreAndCleanPage(src, {sss::OutputColorMode::NormalizedGrayscale}, pair);
    CHECK(restored.clean_gray_or_bw.pixels[hdrNumIdx] < 100);
}

TEST_CASE("GpuComputeEngine enumerates auto/cpu backends and matches CPU dewarpPage within tolerance", "[engine][gpu]") {
    const auto adapters = sss::enumerateProcessingAdapters();
    REQUIRE(adapters.size() >= 2);
    CHECK(adapters.front().id == "auto");
    CHECK(adapters.back().id == "cpu");
    CHECK(adapters.back().is_cpu_fallback);

    const sss::ImageBuffer src = sss_test::makeSyntheticScorePage(480, 640);
    sss::PageGeometry geom;
    geom.staff_corners = {{{0.10f, 0.14f}, {0.90f, 0.14f}, {0.90f, 0.86f}, {0.10f, 0.86f}}};
    geom.top_spline = sss::makeLinearEdgeSpline(geom.staff_corners[0], geom.staff_corners[1], 6);
    geom.bottom_spline = sss::makeLinearEdgeSpline(geom.staff_corners[3], geom.staff_corners[2], 6);
    geom.top_spline[2].y -= 0.02f;
    geom.top_spline[3].y -= 0.02f;
    geom.left_spline = sss::makeLinearEdgeSpline(geom.staff_corners[0], geom.staff_corners[3], 6);
    geom.right_spline = sss::makeLinearEdgeSpline(geom.staff_corners[1], geom.staff_corners[2], 6);

    const std::string savedPref = sss::preferredProcessingGpu();
    sss::setPreferredProcessingGpu("cpu");
    const sss::ImageBuffer cpuOut = sss::dewarpPage(src, geom, 300, 480);

    sss::setPreferredProcessingGpu("auto");
    const sss::ImageBuffer gpuOut = sss::dewarpPage(src, geom, 300, 480);
    sss::setPreferredProcessingGpu(savedPref);

    REQUIRE(cpuOut.width == gpuOut.width);
    REQUIRE(cpuOut.height == gpuOut.height);
    int maxDiff = 0;
    for (size_t i = 0; i < cpuOut.pixels.size(); ++i) {
        const int d = std::abs(static_cast<int>(cpuOut.pixels[i]) - static_cast<int>(gpuOut.pixels[i]));
        if (d > maxDiff) maxDiff = d;
    }
    CHECK(maxDiff <= 3);
}
