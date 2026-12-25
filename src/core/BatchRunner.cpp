#include "core/BatchRunner.h"
#include "common/Sha256.h"
#include "common/Utf8.h"
#include "engine/OrientationSplit.h"
#include "engine/StaffCylindricalDewarp.h"
#include "io/ImageCodec.h"
#include "io/PdfReader.h"
#include "io/PdfWriter.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <list>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace sss {

namespace {

std::string padSeq(size_t n, int width = 3) {
    std::ostringstream oss;
    oss << std::setw(width) << std::setfill('0') << n;
    return oss.str();
}

std::string imageExt(ExportImageFormat fmt) {
    switch (fmt) {
        case ExportImageFormat::Jpeg: return ".jpg";
        case ExportImageFormat::Tiff: return ".tif";
        default: return ".png";
    }
}

std::string modeLabel(const RestorationParams& r) {
    std::string m = (r.color_mode == OutputColorMode::NormalizedGrayscale) ? "Gray"
                  : (r.color_mode == OutputColorMode::BlackAndWhite)       ? "B&W"
                                                                           : "Mixed";
    return m + " " + std::to_string(r.target_dpi) + " DPI";
}

bool saveImageByFormat(std::string_view path, const ImageBuffer& img,
                       ExportImageFormat fmt, int32_t dpi, int32_t jpegQuality) {
    switch (fmt) {
        case ExportImageFormat::Jpeg: return saveJpeg(path, img, dpi, jpegQuality);
        case ExportImageFormat::Tiff: return saveTiff(path, img, dpi);
        default: return savePng(path, img, dpi);
    }
}

std::vector<std::pair<float, float>> sliceRangesForPage(const LogicalPage& p) {
    std::vector<float> cuts;
    for (float y : p.vertical_splits_y) {
        if (y > 0.05f && y < 0.95f) cuts.push_back(y);
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<std::pair<float, float>> ranges;
    float prev = 0.0f;
    for (float c : cuts) {
        if (c - prev >= 0.04f) {
            ranges.emplace_back(prev, c);
            prev = c;
        }
    }
    if (1.0f - prev >= 0.04f) ranges.emplace_back(prev, 1.0f);
    if (ranges.empty()) ranges.emplace_back(0.0f, 1.0f);
    return ranges;
}

ImageBuffer cropVerticalRange(const ImageBuffer& img, float y0Norm, float y1Norm) {
    if (y0Norm <= 0.001f && y1Norm >= 0.999f) return img;
    const int32_t y0 = std::clamp(static_cast<int32_t>(std::lround(y0Norm * img.height)), 0, img.height - 1);
    const int32_t y1 = std::clamp(static_cast<int32_t>(std::lround(y1Norm * img.height)), y0 + 1, img.height);
    return img.crop({0, y0, img.width, y1 - y0});
}

} // namespace

std::vector<std::string> collectInputPaths(const std::vector<std::string>& rawInputs) {
    std::vector<std::string> files;
    std::unordered_set<std::string> seen;

    auto addFile = [&](const std::filesystem::path& p) {
        const std::string utf8 = pathToUtf8(p);
        if (!isSupportedImageExtension(utf8) && !isPdfExtension(utf8)) return;
        std::error_code ec;
        const std::string norm = pathToUtf8(std::filesystem::weakly_canonical(p, ec));
        const std::string key = ec ? toLowerAscii(utf8) : toLowerAscii(norm);
        if (seen.insert(key).second) files.push_back(utf8);
    };

    for (const auto& raw : rawInputs) {
        const auto p = u8path(raw);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) continue;
        if (std::filesystem::is_directory(p, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(p, ec)) {
                if (entry.is_regular_file(ec)) addFile(entry.path());
            }
        } else if (std::filesystem::is_regular_file(p, ec)) {
            addFile(p);
        }
    }
    std::sort(files.begin(), files.end(), [](const std::string& a, const std::string& b) {
        const std::string sa = pathToUtf8(u8path(a).stem());
        const std::string sb = pathToUtf8(u8path(b).stem());
        if (sa != sb) return naturalLess(sa, sb);
        return naturalLess(a, b);
    });
    return files;
}

ImageBuffer loadUprightPageSource(const SourceItem& src, int halfIndex) {
    struct CacheEntry {
        std::string key;
        ImageBuffer img;
    };
    static std::mutex s_cacheMutex;
    static std::list<CacheEntry> s_lru; // front = most recently used
    constexpr size_t kMaxCachedPages = 4;

    const std::string key = src.path + "|p:" + std::to_string(src.source_pdf_page) +
                            "|r:" + std::to_string(src.rotation_cw) +
                            "|m:" + std::to_string(static_cast<int>(src.split_mode)) +
                            "|d:" + std::to_string(src.is_spread_detected ? 1 : 0) +
                            "|s:" + std::to_string(static_cast<int>(std::lround(src.spine_x_norm * 1000.0f))) +
                            "|h:" + std::to_string(halfIndex);

    {
        std::lock_guard<std::mutex> lk(s_cacheMutex);
        for (auto it = s_lru.begin(); it != s_lru.end(); ++it) {
            if (it->key == key) {
                if (it != s_lru.begin()) s_lru.splice(s_lru.begin(), s_lru, it);
                return it->img;
            }
        }
    }

    ImageBuffer raw;
    if (src.source_pdf_page >= 0) {
        raw = PdfReader::instance().renderPage(src.path, src.source_pdf_page, 300);
    } else {
        raw = loadImageRaw(src.path);
    }
    if (raw.empty()) return {};

    const ImageBuffer upright = (src.rotation_cw != 0) ? raw.rotateCw(src.rotation_cw) : raw;
    const bool shouldSplit = (src.split_mode == PageSplitMode::TwoPageSpread) ||
                             (src.split_mode == PageSplitMode::Auto && src.is_spread_detected);
    ImageBuffer result;
    if (!shouldSplit) {
        result = trimAndCleanUprightPaper(upright, false);
    } else {
        auto [left, right] = splitSpread(upright, src.spine_x_norm);
        result = trimAndCleanUprightPaper((halfIndex == 1) ? right : left, true);
    }

    if (!result.empty()) {
        std::lock_guard<std::mutex> lk(s_cacheMutex);
        s_lru.push_front({key, result});
        while (s_lru.size() > kMaxCachedPages) s_lru.pop_back();
    }
    return result;
}

RenderedPageResult renderLogicalPage(const ProjectSession& session,
                                     const LogicalPage& page,
                                     int32_t previewMaxWidthPx) {
    const SourceItem* src = session.findSource(page.source_id);
    if (!src) return {};
    const ImageBuffer upright = loadUprightPageSource(*src, page.half_index);
    if (upright.empty()) return {};

    const ImageBuffer dewarped = dewarpPage(upright, page.geometry,
                                            page.restoration.target_dpi,
                                            previewMaxWidthPx);
    return restoreAndCleanPage(dewarped, page.restoration, page.retouch_strokes);
}

bool analyzeInputsIntoSession(ProjectSession& session,
                              const std::vector<std::string>& inputPaths,
                              DocumentProfile profile,
                              const RestorationParams& defaultParams,
                              const std::atomic<bool>* cancelFlag,
                              const std::function<void(const AnalysisProgress&)>& onProgress,
                              std::vector<std::string>* outWarnings) {
    session.profile = profile;
    const auto paths = collectInputPaths(inputPaths);
    if (paths.empty()) return false;

    // Seed duplicate SHA-256 table from any already-loaded sources
    std::unordered_map<std::string, uint64_t> seenHashes;
    for (const auto& s : session.sources) {
        if (!s.sha256.empty() && !s.is_duplicate_skipped) seenHashes.emplace(s.sha256, s.id);
    }

    // Expand PDFs into per-page SourceItems
    struct Job {
        std::string path;
        int pdfPage{-1};
        std::string sha256;
        bool isDup{false};
    };
    std::vector<Job> jobs;
    for (const auto& p : paths) {
        if (cancelFlag && cancelFlag->load()) return false;
        if (isPdfExtension(p)) {
            if (!PdfReader::instance().isAvailable()) {
                if (outWarnings) {
                    outWarnings->push_back("PDFium unavailable; skipped PDF: " + p);
                }
                continue;
            }
            const std::string hash = sha256File(p);
            const int n = PdfReader::instance().pageCount(p);
            for (int pg = 0; pg < n; ++pg) {
                jobs.push_back({p, pg, hash + ":p" + std::to_string(pg), false});
            }
        } else {
            const std::string hash = sha256File(p);
            const bool isDup = (!hash.empty() && seenHashes.contains(hash));
            const uint64_t placeholder = 1;
            if (!hash.empty() && !isDup) seenHashes.emplace(hash, placeholder);
            jobs.push_back({p, -1, hash, isDup});
        }
    }

    const size_t total = jobs.size();
    struct JobResult {
        bool ok{false};
        bool failedDecode{false};
        std::string warning;
        SourceItem src;
        std::vector<LogicalPage> pages;
    };
    std::vector<JobResult> results(total);
    std::atomic<size_t> nextIdx{0};
    std::atomic<size_t> doneCount{0};
    std::mutex cbMutex;

    auto processJob = [&](size_t i) {
        if (cancelFlag && cancelFlag->load()) return;
        const auto& job = jobs[i];
        const std::string baseName = pathToUtf8(u8path(job.path).stem());
        auto& res = results[i];

        res.src.path = job.path;
        res.src.sha256 = job.sha256;
        res.src.is_duplicate_skipped = job.isDup;
        res.src.source_pdf_page = job.pdfPage;

        if (job.isDup) {
            const auto info = probeImageHeader(job.path);
            res.src.width_px = info.width;
            res.src.height_px = info.height;
            res.ok = true;
        } else {
            ImageBuffer raw;
            if (job.pdfPage >= 0) {
                raw = PdfReader::instance().renderPage(job.path, job.pdfPage, 250);
            } else {
                raw = loadImageRaw(job.path);
            }
            if (raw.empty()) {
                res.failedDecode = true;
                res.warning = "Failed to decode: " + job.path;
            } else {
                res.src.width_px = raw.width;
                res.src.height_px = raw.height;

                const OrientationSplitResult orient = detectOrientationAndSplit(raw, profile);
                res.src.rotation_cw = orient.rotation_cw;
                res.src.is_spread_detected = orient.is_spread;
                res.src.spine_x_norm = orient.spine_x_norm;
                res.src.split_mode = PageSplitMode::Auto;

                const ImageBuffer upright = (res.src.rotation_cw != 0) ? raw.rotateCw(res.src.rotation_cw) : raw;
                if (res.src.is_spread_detected) {
                    auto [rawLeft, rawRight] = splitSpread(upright, res.src.spine_x_norm);
                    const ImageBuffer left = trimAndCleanUprightPaper(rawLeft, true);
                    const ImageBuffer right = trimAndCleanUprightPaper(rawRight, true);

                    LogicalPage pl;
                    pl.half_index = 0;
                    pl.display_name = (job.pdfPage >= 0
                        ? baseName + "_p" + padSeq(static_cast<size_t>(job.pdfPage + 1))
                        : baseName) + "__L";
                    pl.geometry = detectPageGeometry(left, profile);
                    pl.restoration = defaultParams;

                    LogicalPage pr;
                    pr.half_index = 1;
                    pr.display_name = (job.pdfPage >= 0
                        ? baseName + "_p" + padSeq(static_cast<size_t>(job.pdfPage + 1))
                        : baseName) + "__R";
                    pr.geometry = detectPageGeometry(right, profile);
                    pr.restoration = defaultParams;

                    res.pages.push_back(std::move(pl));
                    res.pages.push_back(std::move(pr));
                } else {
                    const ImageBuffer cleanSingle = trimAndCleanUprightPaper(upright, false);
                    LogicalPage p;
                    p.half_index = 0;
                    p.display_name = (job.pdfPage >= 0
                        ? baseName + "_p" + padSeq(static_cast<size_t>(job.pdfPage + 1))
                        : baseName) + "__F";
                    p.geometry = detectPageGeometry(cleanSingle, profile);
                    p.restoration = defaultParams;
                    res.pages.push_back(std::move(p));
                }
                res.ok = true;
            }
        }

        const size_t done = doneCount.fetch_add(1) + 1;
        if (onProgress) {
            std::lock_guard<std::mutex> lk(cbMutex);
            onProgress({done, total, job.pdfPage >= 0
                ? baseName + " p." + std::to_string(job.pdfPage + 1)
                : baseName});
        }
    };

    const unsigned hw = std::max(1u, std::min(6u, std::thread::hardware_concurrency()));
    if (hw > 1 && total > 1) {
        std::vector<std::thread> workers;
        workers.reserve(hw);
        for (unsigned t = 0; t < hw; ++t) {
            workers.emplace_back([&]() {
                while (true) {
                    if (cancelFlag && cancelFlag->load()) break;
                    const size_t i = nextIdx.fetch_add(1);
                    if (i >= total) break;
                    processJob(i);
                }
            });
        }
        for (auto& th : workers) th.join();
    } else {
        for (size_t i = 0; i < total; ++i) {
            if (cancelFlag && cancelFlag->load()) return false;
            processJob(i);
        }
    }

    if (cancelFlag && cancelFlag->load()) return false;

    for (auto& res : results) {
        if (res.failedDecode) {
            if (outWarnings && !res.warning.empty()) outWarnings->push_back(std::move(res.warning));
            continue;
        }
        if (!res.ok) continue;
        res.src.id = session.next_source_id++;
        const uint64_t srcId = res.src.id;
        session.sources.push_back(std::move(res.src));
        for (auto& pg : res.pages) {
            pg.id = session.next_page_id++;
            pg.source_id = srcId;
            session.pages.push_back(std::move(pg));
        }
    }
    return true;
}

bool redetectPageGeometry(ProjectSession& session, uint64_t pageId) {
    LogicalPage* p = session.findPage(pageId);
    if (!p) return false;
    const SourceItem* src = session.findSource(p->source_id);
    if (!src) return false;
    const ImageBuffer upright = loadUprightPageSource(*src, p->half_index);
    if (upright.empty()) return false;
    const float mT = p->geometry.margin_top_mm;
    const float mR = p->geometry.margin_right_mm;
    const float mB = p->geometry.margin_bottom_mm;
    const float mL = p->geometry.margin_left_mm;
    p->geometry = detectPageGeometry(upright, session.profile);
    p->geometry.margin_top_mm = mT;
    p->geometry.margin_right_mm = mR;
    p->geometry.margin_bottom_mm = mB;
    p->geometry.margin_left_mm = mL;
    p->geometry_overridden = false;
    return true;
}

void rebuildPagesForSource(ProjectSession& session, uint64_t sourceId) {
    SourceItem* src = session.findSource(sourceId);
    if (!src || src->is_duplicate_skipped) return;

    const bool wantSpread = (src->split_mode == PageSplitMode::TwoPageSpread) ||
                            (src->split_mode == PageSplitMode::Auto && src->is_spread_detected);

    // Find insertion index and preserve restoration params from existing first page
    size_t insertIdx = session.pages.size();
    RestorationParams keepParams{};
    bool hadPage = false;
    std::string baseName = pathToUtf8(u8path(src->path).stem());
    if (src->source_pdf_page >= 0) baseName += "_p" + padSeq(static_cast<size_t>(src->source_pdf_page + 1));

    for (size_t i = 0; i < session.pages.size();) {
        if (session.pages[i].source_id == sourceId) {
            if (!hadPage) {
                insertIdx = i;
                keepParams = session.pages[i].restoration;
                hadPage = true;
            }
            session.pages.erase(session.pages.begin() + static_cast<ptrdiff_t>(i));
        } else {
            ++i;
        }
    }

    ImageBuffer raw = (src->source_pdf_page >= 0)
                          ? PdfReader::instance().renderPage(src->path, src->source_pdf_page, 250)
                          : loadImageRaw(src->path);
    if (raw.empty()) return;
    const ImageBuffer upright = (src->rotation_cw != 0) ? raw.rotateCw(src->rotation_cw) : raw;

    std::vector<LogicalPage> newPages;
    if (wantSpread) {
        auto [rawLeft, rawRight] = splitSpread(upright, src->spine_x_norm);
        const ImageBuffer left = trimAndCleanUprightPaper(rawLeft, true);
        const ImageBuffer right = trimAndCleanUprightPaper(rawRight, true);
        LogicalPage pl;
        pl.id = session.next_page_id++;
        pl.source_id = src->id;
        pl.half_index = 0;
        pl.display_name = baseName + "__L";
        pl.geometry = detectPageGeometry(left, session.profile);
        pl.restoration = keepParams;

        LogicalPage pr;
        pr.id = session.next_page_id++;
        pr.source_id = src->id;
        pr.half_index = 1;
        pr.display_name = baseName + "__R";
        pr.geometry = detectPageGeometry(right, session.profile);
        pr.restoration = keepParams;
        newPages.push_back(std::move(pl));
        newPages.push_back(std::move(pr));
    } else {
        const ImageBuffer cleanSingle = trimAndCleanUprightPaper(upright, false);
        LogicalPage p;
        p.id = session.next_page_id++;
        p.source_id = src->id;
        p.half_index = 0;
        p.display_name = baseName + "__F";
        p.geometry = detectPageGeometry(cleanSingle, session.profile);
        p.restoration = keepParams;
        newPages.push_back(std::move(p));
    }
    session.pages.insert(session.pages.begin() + static_cast<ptrdiff_t>(insertIdx),
                         newPages.begin(), newPages.end());
}

std::vector<PlannedExportItem> buildExportPlan(const ProjectSession& session) {
    std::vector<PlannedExportItem> plan;
    const auto& cfg = session.export_config;
    const std::filesystem::path outRoot = u8path(cfg.output_dir.empty() ? "." : cfg.output_dir);

    std::vector<const LogicalPage*> active;
    for (const auto& p : session.pages) {
        if (!p.excluded) active.push_back(&p);
    }
    if (active.empty()) return plan;

    if (cfg.grouping == ExportGroupingMode::SinglePdf) {
        PlannedExportItem item;
        item.slug_or_name = slugifyAscii(cfg.pdf_title.empty() ? "score_scan_output" : cfg.pdf_title);
        item.pages_summary = std::to_string(active.size());
        item.mode_dpi_summary = modeLabel(active.front()->restoration);
        item.destination_path = pathToUtf8(outRoot / (item.slug_or_name + ".pdf"));
        for (const auto* p : active) {
            const auto ranges = sliceRangesForPage(*p);
            for (size_t s = 0; s < ranges.size(); ++s) {
                item.slices.push_back({p->id, static_cast<int>(s), static_cast<int>(ranges.size()),
                                       ranges[s].first, ranges[s].second});
            }
        }
        plan.push_back(std::move(item));
        return plan;
    }

    if (cfg.grouping == ExportGroupingMode::ImagesOnly) {
        const std::string ext = imageExt(cfg.image_format);
        for (const auto* p : active) {
            const auto ranges = sliceRangesForPage(*p);
            for (size_t s = 0; s < ranges.size(); ++s) {
                PlannedExportItem item;
                item.slug_or_name = (ranges.size() > 1)
                    ? (p->display_name + "_S" + std::to_string(s + 1))
                    : p->display_name;
                item.pages_summary = "1";
                item.mode_dpi_summary = modeLabel(p->restoration);
                item.destination_path = pathToUtf8(outRoot / (item.slug_or_name + ext));
                item.slices.push_back({p->id, static_cast<int>(s), static_cast<int>(ranges.size()),
                                       ranges[s].first, ranges[s].second});
                plan.push_back(std::move(item));
            }
        }
        return plan;
    }

    // PdfPerWork or PdfAndImages: group at every starts_new_work marker AND across vertical slices
    size_t workIdx = 0;
    PlannedExportItem cur{};
    auto flushCur = [&]() {
        if (cur.slices.empty()) return;
        ++workIdx;
        if (cur.slug_or_name.empty()) cur.slug_or_name = "obra_" + padSeq(workIdx);
        else cur.slug_or_name = slugifyAscii(cur.slug_or_name);
        const std::filesystem::path dir = cfg.subfolder_per_work ? (outRoot / cur.slug_or_name) : outRoot;
        cur.destination_path = pathToUtf8(dir / (cur.slug_or_name + ".pdf"));
        cur.pages_summary = std::to_string(cur.slices.size());
        plan.push_back(std::move(cur));
        cur = PlannedExportItem{};
    };

    for (const auto* p : active) {
        const auto ranges = sliceRangesForPage(*p);
        for (size_t s = 0; s < ranges.size(); ++s) {
            if ((p->starts_new_work && s == 0) || (s > 0)) {
                flushCur();
            }
            if (cur.slices.empty()) {
                cur.slug_or_name = !p->work_slug_or_title.empty()
                    ? (ranges.size() > 1 ? p->work_slug_or_title + "-" + std::to_string(s + 1) : p->work_slug_or_title)
                    : (ranges.size() > 1 ? p->display_name + "_S" + std::to_string(s + 1) : p->display_name);
                cur.mode_dpi_summary = modeLabel(p->restoration);
            }
            cur.slices.push_back({p->id, static_cast<int>(s), static_cast<int>(ranges.size()),
                                  ranges[s].first, ranges[s].second});
        }
    }
    flushCur();
    return plan;
}

ExportResult executeBatchExport(const ProjectSession& session,
                                const std::atomic<bool>* cancelFlag,
                                const std::function<void(const AnalysisProgress&)>& onProgress,
                                std::string_view manifestOutPathUtf8) {
    ExportResult result{};
    const auto plan = buildExportPlan(session);
    if (plan.empty()) return result;

    const auto& cfg = session.export_config;
    const std::filesystem::path outRoot = u8path(cfg.output_dir.empty() ? "." : cfg.output_dir);
    std::error_code ec;
    std::filesystem::create_directories(outRoot, ec);

    // Cache rendered pages by LogicalPage id so multi-work slices only dewarp/clean once!
    std::unordered_map<uint64_t, RenderedPageResult> renderedCache;
    auto getRendered = [&](uint64_t pageId) -> const RenderedPageResult* {
        if (auto it = renderedCache.find(pageId); it != renderedCache.end()) return &it->second;
        const LogicalPage* p = session.findPage(pageId);
        if (!p) return nullptr;
        auto res = renderLogicalPage(session, *p, 0);
        if (res.clean_gray_or_bw.empty()) return nullptr;
        auto [it, _] = renderedCache.emplace(pageId, std::move(res));
        return &it->second;
    };

    nlohmann::json manifestPages = nlohmann::json::array();
    const size_t totalItems = plan.size();
    for (size_t i = 0; i < totalItems; ++i) {
        if (cancelFlag && cancelFlag->load()) {
            result.cancelled = true;
            break;
        }
        const auto& item = plan[i];
        if (onProgress) onProgress({i + 1, totalItems, item.slug_or_name});

        if (cfg.grouping == ExportGroupingMode::ImagesOnly) {
            const auto& sl = item.slices.front();
            const LogicalPage* p = session.findPage(sl.page_id);
            const auto* rend = getRendered(sl.page_id);
            if (!p || !rend) {
                ++result.failed_files;
                result.errors.push_back("Failed to render: " + item.slug_or_name);
                continue;
            }
            const ImageBuffer sliced = cropVerticalRange(rend->clean_gray_or_bw, sl.y0_norm, sl.y1_norm);
            if (saveImageByFormat(item.destination_path, sliced, cfg.image_format,
                                  p->restoration.target_dpi, cfg.jpeg_quality)) {
                ++result.exported_files;
                result.written_paths.push_back(item.destination_path);
                manifestPages.push_back({
                    {"page_id", p->id},
                    {"display_name", item.slug_or_name},
                    {"source_path", session.findSource(p->source_id) ? session.findSource(p->source_id)->path : ""},
                    {"half_index", p->half_index},
                    {"slice_index", sl.slice_index},
                    {"slice_count", sl.slice_count},
                    {"output_path", item.destination_path},
                    {"width_px", sliced.width},
                    {"height_px", sliced.height},
                    {"dpi", p->restoration.target_dpi},
                    {"flagged_for_review", p->geometry.flagged_for_review}
                });
            } else {
                ++result.failed_files;
                result.errors.push_back("Failed to write: " + item.destination_path);
            }
            continue;
        }

        // SinglePdf, PdfPerWork, or PdfAndImages
        std::vector<ImageBuffer> ownedImgs;
        ownedImgs.reserve(item.slices.size());
        std::vector<PdfPageInput> pdfInputs;
        pdfInputs.reserve(item.slices.size());
        bool ok = true;

        for (const auto& sl : item.slices) {
            const LogicalPage* p = session.findPage(sl.page_id);
            const auto* rend = getRendered(sl.page_id);
            if (!p || !rend) { ok = false; break; }
            ownedImgs.push_back(cropVerticalRange(rend->clean_gray_or_bw, sl.y0_norm, sl.y1_norm));
            pdfInputs.push_back({
                &ownedImgs.back(),
                p->restoration.target_dpi,
                rend->is_binary_1bit,
                cfg.jpeg_quality
            });
            if (cfg.grouping == ExportGroupingMode::PdfAndImages) {
                const std::string ext = imageExt(cfg.image_format);
                const std::string imgName = (sl.slice_count > 1)
                    ? (p->display_name + "_S" + std::to_string(sl.slice_index + 1))
                    : p->display_name;
                const std::string imgPath = pathToUtf8(outRoot / "pages" / (imgName + ext));
                if (saveImageByFormat(imgPath, ownedImgs.back(), cfg.image_format,
                                      p->restoration.target_dpi, cfg.jpeg_quality)) {
                    manifestPages.push_back({
                        {"page_id", p->id},
                        {"display_name", imgName},
                        {"source_path", session.findSource(p->source_id) ? session.findSource(p->source_id)->path : ""},
                        {"half_index", p->half_index},
                        {"slice_index", sl.slice_index},
                        {"slice_count", sl.slice_count},
                        {"output_path", imgPath},
                        {"width_px", ownedImgs.back().width},
                        {"height_px", ownedImgs.back().height},
                        {"dpi", p->restoration.target_dpi},
                        {"flagged_for_review", p->geometry.flagged_for_review}
                    });
                }
            }
        }

        if (!ok || pdfInputs.empty()) {
            ++result.failed_files;
            result.errors.push_back("Failed to render pages for: " + item.slug_or_name);
            continue;
        }

        PdfMetadata meta;
        meta.title = (cfg.grouping == ExportGroupingMode::SinglePdf) ? cfg.pdf_title : item.slug_or_name;
        meta.author = cfg.pdf_author;
        if (writePdf(item.destination_path, pdfInputs, meta)) {
            ++result.exported_files;
            result.written_paths.push_back(item.destination_path);
        } else {
            ++result.failed_files;
            result.errors.push_back("Failed to write PDF: " + item.destination_path);
        }
    }

    if (!manifestOutPathUtf8.empty()) {
        nlohmann::json manifest;
        manifest["generator"] = "ScoreScanEditorCli";
        manifest["duplicates_skipped"] = [&]() {
            size_t cnt = 0;
            for (const auto& s : session.sources) if (s.is_duplicate_skipped) ++cnt;
            return cnt;
        }();
        manifest["sources"] = nlohmann::json::array();
        for (const auto& s : session.sources) {
            manifest["sources"].push_back({
                {"id", s.id},
                {"path", s.path},
                {"sha256", s.sha256},
                {"is_duplicate_skipped", s.is_duplicate_skipped},
                {"rotation_cw", s.rotation_cw},
                {"is_spread_detected", s.is_spread_detected},
                {"spine_x_norm", s.spine_x_norm}
            });
        }
        manifest["exported_pdfs"] = result.written_paths;
        manifest["pages"] = std::move(manifestPages);

        const auto mp = u8path(manifestOutPathUtf8);
        if (mp.has_parent_path()) std::filesystem::create_directories(mp.parent_path(), ec);
        std::ofstream mf(mp, std::ios::binary | std::ios::trunc);
        if (mf.is_open()) mf << manifest.dump(2);
    }

    return result;
}

} // namespace sss
