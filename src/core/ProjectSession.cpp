#include "core/ProjectSession.h"
#include "common/Utf8.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace sss {

namespace {

nlohmann::json vecToJson(const Vec2f& v) {
    return nlohmann::json::array({v.x, v.y});
}

Vec2f vecFromJson(const nlohmann::json& j, Vec2f fallback) {
    if (j.is_array() && j.size() >= 2 && j[0].is_number() && j[1].is_number()) {
        return {j[0].get<float>(), j[1].get<float>()};
    }
    return fallback;
}

nlohmann::json geomToJson(const PageGeometry& g) {
    nlohmann::json j;
    auto corners = nlohmann::json::array();
    for (const auto& c : g.staff_corners) corners.push_back(vecToJson(c));
    auto vecToArr = [](const std::vector<Vec2f>& sp) {
        auto arr = nlohmann::json::array();
        for (const auto& p : sp) arr.push_back(vecToJson(p));
        return arr;
    };
    j["staff_corners"] = std::move(corners);
    j["top_spline"] = vecToArr(g.top_spline);
    j["bottom_spline"] = vecToArr(g.bottom_spline);
    j["left_spline"] = vecToArr(g.left_spline);
    j["right_spline"] = vecToArr(g.right_spline);
    j["content_bounds"] = {g.content_bounds.x, g.content_bounds.y, g.content_bounds.w, g.content_bounds.h};
    j["margin_mm"] = {g.margin_top_mm, g.margin_right_mm, g.margin_bottom_mm, g.margin_left_mm};
    j["confidence"] = g.confidence;
    j["flagged_for_review"] = g.flagged_for_review;
    return j;
}

PageGeometry geomFromJson(const nlohmann::json& j) {
    PageGeometry g{};
    if (!j.is_object()) return g;
    if (j.contains("staff_corners") && j["staff_corners"].is_array() && j["staff_corners"].size() == 4) {
        for (size_t i = 0; i < 4; ++i) g.staff_corners[i] = vecFromJson(j["staff_corners"][i], g.staff_corners[i]);
    }
    auto loadSplineVec = [&](const char* key, std::vector<Vec2f>& dst, Vec2f fallbackA, Vec2f fallbackB) {
        if (j.contains(key) && j[key].is_array() && j[key].size() >= kMinEdgeSplineNodes) {
            dst.clear();
            const size_t lim = std::min<size_t>(j[key].size(), kMaxEdgeSplineNodes);
            dst.reserve(lim);
            for (size_t i = 0; i < lim; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, lim - 1));
                const Vec2f def{fallbackA.x + (fallbackB.x - fallbackA.x) * t,
                                fallbackA.y + (fallbackB.y - fallbackA.y) * t};
                dst.push_back(vecFromJson(j[key][i], def));
            }
        } else {
            dst = makeLinearEdgeSpline(fallbackA, fallbackB, kDefaultEdgeSplineNodes);
        }
    };
    loadSplineVec("top_spline", g.top_spline, g.staff_corners[0], g.staff_corners[1]);
    loadSplineVec("bottom_spline", g.bottom_spline, g.staff_corners[3], g.staff_corners[2]);
    loadSplineVec("left_spline", g.left_spline, g.staff_corners[0], g.staff_corners[3]);
    loadSplineVec("right_spline", g.right_spline, g.staff_corners[1], g.staff_corners[2]);
    ensureValidSplines(g);
    syncSplineEndpointsFromCorners(g);
    if (j.contains("content_bounds") && j["content_bounds"].is_array() && j["content_bounds"].size() == 4) {
        g.content_bounds.x = j["content_bounds"][0].get<float>();
        g.content_bounds.y = j["content_bounds"][1].get<float>();
        g.content_bounds.w = j["content_bounds"][2].get<float>();
        g.content_bounds.h = j["content_bounds"][3].get<float>();
    }
    if (j.contains("margin_mm") && j["margin_mm"].is_array() && j["margin_mm"].size() == 4) {
        g.margin_top_mm = j["margin_mm"][0].get<float>();
        g.margin_right_mm = j["margin_mm"][1].get<float>();
        g.margin_bottom_mm = j["margin_mm"][2].get<float>();
        g.margin_left_mm = j["margin_mm"][3].get<float>();
    }
    g.confidence = j.value("confidence", 1.0f);
    g.flagged_for_review = j.value("flagged_for_review", false);
    return g;
}

} // namespace

void ProjectSession::clear() {
    version = 1;
    next_source_id = 1;
    next_page_id = 1;
    sources.clear();
    pages.clear();
}

SourceItem* ProjectSession::findSource(uint64_t id) noexcept {
    for (auto& s : sources) if (s.id == id) return &s;
    return nullptr;
}

const SourceItem* ProjectSession::findSource(uint64_t id) const noexcept {
    for (const auto& s : sources) if (s.id == id) return &s;
    return nullptr;
}

LogicalPage* ProjectSession::findPage(uint64_t id) noexcept {
    for (auto& p : pages) if (p.id == id) return &p;
    return nullptr;
}

const LogicalPage* ProjectSession::findPage(uint64_t id) const noexcept {
    for (const auto& p : pages) if (p.id == id) return &p;
    return nullptr;
}

std::string ProjectSession::toJsonString() const {
    nlohmann::json root;
    root["version"] = version;
    root["profile"] = static_cast<int>(profile);
    root["next_source_id"] = next_source_id;
    root["next_page_id"] = next_page_id;

    auto jSources = nlohmann::json::array();
    for (const auto& s : sources) {
        jSources.push_back({
            {"id", s.id},
            {"path", s.path},
            {"sha256", s.sha256},
            {"is_duplicate_skipped", s.is_duplicate_skipped},
            {"source_pdf_page", s.source_pdf_page},
            {"width_px", s.width_px},
            {"height_px", s.height_px},
            {"rotation_cw", s.rotation_cw},
            {"rotation_overridden", s.rotation_overridden},
            {"split_mode", static_cast<int>(s.split_mode)},
            {"is_spread_detected", s.is_spread_detected},
            {"spine_x_norm", s.spine_x_norm},
            {"spine_overridden", s.spine_overridden}
        });
    }
    root["sources"] = std::move(jSources);

    auto jPages = nlohmann::json::array();
    for (const auto& p : pages) {
        auto jStrokes = nlohmann::json::array();
        for (const auto& st : p.retouch_strokes) {
            auto pts = nlohmann::json::array();
            for (const auto& pt : st.points) pts.push_back(vecToJson(pt));
            jStrokes.push_back({
                {"restore", st.restore_original},
                {"radius", st.radius_norm},
                {"points", std::move(pts)}
            });
        }
        jPages.push_back({
            {"id", p.id},
            {"source_id", p.source_id},
            {"half_index", p.half_index},
            {"display_name", p.display_name},
            {"excluded", p.excluded},
            {"starts_new_work", p.starts_new_work},
            {"work_slug_or_title", p.work_slug_or_title},
            {"geometry", geomToJson(p.geometry)},
            {"geometry_overridden", p.geometry_overridden},
            {"vertical_splits_y", p.vertical_splits_y},
            {"restoration", {
                {"color_mode", static_cast<int>(p.restoration.color_mode)},
                {"bw_algo", static_cast<int>(p.restoration.bw_algo)},
                {"target_dpi", p.restoration.target_dpi},
                {"intensity", p.restoration.intensity},
                {"auto_margin_clean", p.restoration.auto_margin_clean},
                {"auto_intersystem_clean", p.restoration.auto_intersystem_clean},
                {"auto_despeckle", p.restoration.auto_despeckle}
            }},
            {"restoration_overridden", p.restoration_overridden},
            {"retouch_strokes", std::move(jStrokes)}
        });
    }
    root["pages"] = std::move(jPages);

    root["export_config"] = {
        {"output_dir", export_config.output_dir},
        {"grouping", static_cast<int>(export_config.grouping)},
        {"subfolder_per_work", export_config.subfolder_per_work},
        {"image_format", static_cast<int>(export_config.image_format)},
        {"pdf_title", export_config.pdf_title},
        {"pdf_author", export_config.pdf_author},
        {"jpeg_quality", export_config.jpeg_quality}
    };
    return root.dump(2);
}

bool ProjectSession::fromJsonString(std::string_view json) {
    auto root = nlohmann::json::parse(json.begin(), json.end(), nullptr, /*allow_exceptions=*/false);
    if (!root.is_object()) return false;

    clear();
    version = root.value("version", 1);
    profile = static_cast<DocumentProfile>(std::clamp(root.value("profile", 0), 0, 2));
    next_source_id = root.value("next_source_id", uint64_t{1});
    next_page_id = root.value("next_page_id", uint64_t{1});

    if (root.contains("sources") && root["sources"].is_array()) {
        for (const auto& js : root["sources"]) {
            if (!js.is_object()) continue;
            SourceItem s;
            s.id = js.value("id", uint64_t{0});
            s.path = js.value("path", std::string{});
            s.sha256 = js.value("sha256", std::string{});
            s.is_duplicate_skipped = js.value("is_duplicate_skipped", false);
            s.source_pdf_page = js.value("source_pdf_page", -1);
            s.width_px = js.value("width_px", 0);
            s.height_px = js.value("height_px", 0);
            s.rotation_cw = js.value("rotation_cw", 0);
            s.rotation_overridden = js.value("rotation_overridden", false);
            s.split_mode = static_cast<PageSplitMode>(std::clamp(js.value("split_mode", 0), 0, 2));
            s.is_spread_detected = js.value("is_spread_detected", false);
            s.spine_x_norm = js.value("spine_x_norm", 0.50f);
            s.spine_overridden = js.value("spine_overridden", false);
            sources.push_back(std::move(s));
            next_source_id = std::max(next_source_id, sources.back().id + 1);
        }
    }

    if (root.contains("pages") && root["pages"].is_array()) {
        for (const auto& jp : root["pages"]) {
            if (!jp.is_object()) continue;
            LogicalPage p;
            p.id = jp.value("id", uint64_t{0});
            p.source_id = jp.value("source_id", uint64_t{0});
            p.half_index = jp.value("half_index", 0);
            p.display_name = jp.value("display_name", std::string{});
            p.excluded = jp.value("excluded", false);
            p.starts_new_work = jp.value("starts_new_work", false);
            p.work_slug_or_title = jp.value("work_slug_or_title", std::string{});
            if (jp.contains("geometry")) p.geometry = geomFromJson(jp["geometry"]);
            p.geometry_overridden = jp.value("geometry_overridden", false);
            if (jp.contains("vertical_splits_y") && jp["vertical_splits_y"].is_array()) {
                for (const auto& y : jp["vertical_splits_y"]) {
                    if (y.is_number()) p.vertical_splits_y.push_back(std::clamp(y.get<float>(), 0.05f, 0.95f));
                }
                std::sort(p.vertical_splits_y.begin(), p.vertical_splits_y.end());
            }
            if (jp.contains("restoration") && jp["restoration"].is_object()) {
                const auto& r = jp["restoration"];
                p.restoration.color_mode = static_cast<OutputColorMode>(std::clamp(r.value("color_mode", 0), 0, 2));
                p.restoration.bw_algo = static_cast<BwAlgorithm>(std::clamp(r.value("bw_algo", 0), 0, 1));
                p.restoration.target_dpi = r.value("target_dpi", 300);
                p.restoration.intensity = std::clamp(r.value("intensity", 0.50f), 0.0f, 1.0f);
                p.restoration.auto_margin_clean = r.value("auto_margin_clean", true);
                p.restoration.auto_intersystem_clean = r.value("auto_intersystem_clean", true);
                p.restoration.auto_despeckle = r.value("auto_despeckle", true);
            }
            p.restoration_overridden = jp.value("restoration_overridden", false);
            if (jp.contains("retouch_strokes") && jp["retouch_strokes"].is_array()) {
                for (const auto& jst : jp["retouch_strokes"]) {
                    if (!jst.is_object()) continue;
                    RetouchStroke st;
                    st.restore_original = jst.value("restore", false);
                    st.radius_norm = std::clamp(jst.value("radius", 0.010f), 0.001f, 0.10f);
                    if (jst.contains("points") && jst["points"].is_array()) {
                        for (const auto& pt : jst["points"]) st.points.push_back(vecFromJson(pt, {0.5f, 0.5f}));
                    }
                    if (!st.points.empty()) p.retouch_strokes.push_back(std::move(st));
                }
            }
            pages.push_back(std::move(p));
            next_page_id = std::max(next_page_id, pages.back().id + 1);
        }
    }

    if (root.contains("export_config") && root["export_config"].is_object()) {
        const auto& ec = root["export_config"];
        export_config.output_dir = ec.value("output_dir", std::string{});
        export_config.grouping = static_cast<ExportGroupingMode>(std::clamp(ec.value("grouping", 0), 0, 3));
        export_config.subfolder_per_work = ec.value("subfolder_per_work", false);
        export_config.image_format = static_cast<ExportImageFormat>(std::clamp(ec.value("image_format", 0), 0, 2));
        export_config.pdf_title = ec.value("pdf_title", std::string{"Score Scan Editor Output"});
        export_config.pdf_author = ec.value("pdf_author", std::string{});
        export_config.jpeg_quality = std::clamp(ec.value("jpeg_quality", 92), 60, 100);
    }
    return true;
}

bool ProjectSession::saveToFile(std::string_view pathUtf8) const {
    const auto p = u8path(pathUtf8);
    if (p.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    const std::string data = toJsonString();
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return out.good();
}

bool ProjectSession::loadFromFile(std::string_view pathUtf8) {
    std::ifstream in(u8path(pathUtf8), std::ios::binary);
    if (!in.is_open()) return false;
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return fromJsonString(data);
}

} // namespace sss
