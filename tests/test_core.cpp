#include <catch2/catch_all.hpp>

#include "common/PlatformPaths.h"
#include "common/Utf8.h"
#include "core/AppSettings.h"
#include "core/BatchRunner.h"
#include "core/Presets.h"
#include "core/ProjectSession.h"
#include "core/UndoCommands.h"
#include "io/ImageCodec.h"
#include "io/PdfReader.h"
#include "test_helpers.h"

TEST_CASE("ProjectSession .sss JSON roundtrip preserves corners, splines, vertical splits and strokes", "[core][session]") {
    sss_test::TempDir dir;
    sss::ProjectSession s;
    s.profile = sss::DocumentProfile::Manuscript;
    s.sources.push_back({1, "scan_01.jpg", "abc123", false, -1, 1000, 1400, 90, true,
                         sss::PageSplitMode::TwoPageSpread, true, 0.515f, true});
    sss::LogicalPage p;
    p.id = 10;
    p.source_id = 1;
    p.display_name = "400A__F";
    p.starts_new_work = true;
    p.work_slug_or_title = "400A-A_ofertorio";
    p.geometry.staff_corners[0] = {0.11f, 0.16f};
    p.geometry.top_spline = sss::makeLinearEdgeSpline(p.geometry.staff_corners[0], p.geometry.staff_corners[1], 7);
    p.geometry.top_spline[2] = {0.36f, 0.18f};
    p.geometry.left_spline = sss::makeLinearEdgeSpline(p.geometry.staff_corners[0], p.geometry.staff_corners[3], 8);
    p.geometry.left_spline[3] = {0.09f, 0.46f};
    p.geometry.right_spline = sss::makeLinearEdgeSpline(p.geometry.staff_corners[1], p.geometry.staff_corners[2], 4);
    p.geometry_overridden = true;
    p.vertical_splits_y = {0.33f, 0.66f};
    p.retouch_strokes.push_back({true, 0.015f, {{0.2f, 0.3f}, {0.4f, 0.3f}}});
    s.pages.push_back(p);

    const std::string path = dir.filePath("session.sse");
    REQUIRE(s.saveToFile(path));

    sss::ProjectSession loaded;
    REQUIRE(loaded.loadFromFile(path));
    CHECK(loaded.profile == sss::DocumentProfile::Manuscript);
    REQUIRE(loaded.sources.size() == 1);
    CHECK(loaded.sources[0].spine_x_norm == Catch::Approx(0.515f));
    REQUIRE(loaded.pages.size() == 1);
    CHECK(loaded.pages[0].geometry.staff_corners[0].x == Catch::Approx(0.11f));
    REQUIRE(loaded.pages[0].geometry.top_spline.size() == 7);
    CHECK(loaded.pages[0].geometry.top_spline[2].y == Catch::Approx(0.18f));
    REQUIRE(loaded.pages[0].geometry.left_spline.size() == 8);
    CHECK(loaded.pages[0].geometry.left_spline[3].x == Catch::Approx(0.09f));
    REQUIRE(loaded.pages[0].geometry.right_spline.size() == 4);
    REQUIRE(loaded.pages[0].vertical_splits_y.size() == 2);
    REQUIRE(loaded.pages[0].retouch_strokes.size() == 1);
    CHECK(loaded.pages[0].retouch_strokes[0].restore_original);

    // Legacy .sss JSON without left_spline/right_spline auto-populates 6-node vertical edges
    const std::string legacyJson = R"({
        "version": 1,
        "pages": [{
            "id": 1,
            "source_id": 1,
            "display_name": "legacy",
            "geometry": {
                "staff_corners": [[0.1, 0.15], [0.9, 0.15], [0.9, 0.85], [0.1, 0.85]],
                "top_spline": [[0.1,0.15],[0.26,0.16],[0.42,0.17],[0.58,0.17],[0.74,0.16],[0.9,0.15]],
                "bottom_spline": [[0.1,0.85],[0.26,0.85],[0.42,0.85],[0.58,0.85],[0.74,0.85],[0.9,0.85]]
            }
        }]
    })";
    sss::ProjectSession legacy;
    REQUIRE(legacy.fromJsonString(legacyJson));
    REQUIRE(legacy.pages.size() == 1);
    CHECK(legacy.pages[0].geometry.left_spline.size() == 6);
    CHECK(legacy.pages[0].geometry.right_spline.size() == 6);
    CHECK(legacy.pages[0].geometry.left_spline.front().x == Catch::Approx(0.1f));
    CHECK(legacy.pages[0].geometry.right_spline.back().x == Catch::Approx(0.9f));
}

TEST_CASE("SessionHistory undo, redo and jumpTo work cleanly", "[core][undo]") {
    sss::ProjectSession s;
    sss::SessionHistory hist;
    hist.reset(s);

    s.export_config.pdf_title = "Step 1";
    hist.push("Rename 1", s);
    s.export_config.pdf_title = "Step 2";
    hist.push("Rename 2", s);

    CHECK(hist.canUndo());
    CHECK(hist.undo(s));
    CHECK(s.export_config.pdf_title == "Step 1");
    CHECK(hist.redo(s));
    CHECK(s.export_config.pdf_title == "Step 2");
    CHECK(hist.jumpTo(0, s));
    CHECK(s.export_config.pdf_title == "Score Scan Editor Output");
}

TEST_CASE("BatchRunner handles duplicate skip, vertical multi-work slicing and PdfPerWork export", "[core][batch]") {
    sss_test::TempDir inDir;
    sss_test::TempDir outDir;
    const auto p1 = inDir.filePath("01_score.png");
    const auto p2 = inDir.filePath("02_dup.png");
    REQUIRE(sss::savePng(p1, sss_test::makeSyntheticScorePage(600, 840), 300));
    std::filesystem::copy_file(sss::u8path(p1), sss::u8path(p2));

    sss::ProjectSession session;
    const auto preset = sss::presetForProfile(sss::DocumentProfile::MusicScore, 300);
    REQUIRE(sss::analyzeInputsIntoSession(session, {inDir.path}, sss::DocumentProfile::MusicScore, preset.restoration));
    CHECK(session.sources.size() == 2);
    CHECK(session.sources[1].is_duplicate_skipped);
    REQUIRE(session.pages.size() == 1);

    // Slice page into 2 separate works vertically (like 400A)
    session.pages[0].starts_new_work = true;
    session.pages[0].work_slug_or_title = "400A";
    session.pages[0].vertical_splits_y = {0.50f};
    session.export_config.output_dir = outDir.path;
    session.export_config.grouping = sss::ExportGroupingMode::PdfPerWork;
    session.export_config.subfolder_per_work = true;

    const auto res = sss::executeBatchExport(session);
    CHECK(res.exported_files == 2);
    CHECK(res.failed_files == 0);
    for (const auto& wp : res.written_paths) {
        CHECK(std::filesystem::exists(sss::u8path(wp)));
    }
}

TEST_CASE("AppSettings defaults use system theme, 600 DPI and auto GPU", "[core][settings]") {
    sss_test::TempDir cfgDir;
    sss::setAppLocalDataDirOverride(cfgDir.path);
    sss::AppSettings::instance().reload();
    CHECK(sss::AppSettings::instance().theme() == "system");
    CHECK(sss::AppSettings::instance().defaultDpi() == 600);
    CHECK(sss::AppSettings::instance().processingGpu() == "auto");
}
