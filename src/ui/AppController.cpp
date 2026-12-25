#include "ui/AppController.h"
#include "common/I18n.h"
#include "common/Utf8.h"
#include "core/AppSettings.h"
#include "engine/GpuComputeEngine.h"
#include "core/Presets.h"
#include "io/ImageCodec.h"

#include <algorithm>
#include <filesystem>

namespace sss {

AppController::AppController(IUiDispatcher* dispatcher)
    : m_dispatcher(dispatcher) {
    m_session.profile = AppSettings::instance().defaultProfile();
    m_session.export_config.output_dir = AppSettings::instance().lastExportFolder();
    m_history.reset(m_session);
}

AppController::~AppController() {
    cancelActiveJob();
    joinWorkers();
}

void AppController::joinWorkers() {
    if (m_worker.joinable()) m_worker.join();
}

void AppController::cancelActiveJob() {
    m_cancelFlag.store(true);
}

std::string AppController::jobStatusText() const {
    std::lock_guard lock(m_statusMutex);
    return m_jobStatusText;
}

void AppController::setJobStatus(const std::string& text, float frac) {
    {
        std::lock_guard lock(m_statusMutex);
        m_jobStatusText = text;
    }
    m_jobProgress.store(std::clamp(frac, 0.0f, 1.0f));
}

void AppController::openPaths(const std::vector<std::string>& paths, bool append) {
    if (paths.empty() || busy()) return;
    // Direct .sse / legacy .sss project open shortcut
    if (!append && paths.size() == 1) {
        const std::string ext = toLowerAscii(pathToUtf8(u8path(paths[0]).extension()));
        if (ext == ".sse" || ext == ".sss") {
            openProjectFile(paths[0]);
            return;
        }
    }
    joinWorkers();
    m_cancelFlag.store(false);
    m_loading.store(true);
    setJobStatus(tr("App", "Loading files…"), 0.0f);
    onJobChanged.emit();

    const DocumentProfile prof = m_session.profile;
    const auto defaultPreset = presetForProfile(prof, AppSettings::instance().defaultDpi());
    ProjectSession baseSession = append ? m_session : ProjectSession{};
    if (!append) {
        baseSession.profile = prof;
        baseSession.export_config.output_dir = AppSettings::instance().lastExportFolder();
    }

    m_worker = std::thread([this, paths, baseSession = std::move(baseSession),
                            prof, params = defaultPreset.restoration, append]() mutable {
        std::vector<std::string> warnings;
        const bool ok = analyzeInputsIntoSession(
            baseSession, paths, prof, params, &m_cancelFlag,
            [this](const AnalysisProgress& pr) {
                const float frac = pr.total > 0 ? static_cast<float>(pr.current) / static_cast<float>(pr.total) : 0.0f;
                setJobStatus(arg2(tr("App", "Analyzing page %1 of %2…"),
                                  std::to_string(pr.current), std::to_string(pr.total)) + "  " + pr.label,
                             frac);
                if (m_dispatcher) m_dispatcher->post([this]() { onJobChanged.emit(); });
            },
            &warnings);

        if (m_dispatcher) {
            m_dispatcher->post([this, ok, append, session = std::move(baseSession),
                                warnings = std::move(warnings)]() mutable {
                m_loading.store(false);
                if (ok) {
                    m_session = std::move(session);
                    if (!append) {
                        m_projectPath.clear();
                        m_history.reset(m_session);
                    } else {
                        commitHistory("Add pages");
                    }
                    if (!m_session.pages.empty()) {
                        m_selectedPageId = m_session.pages.front().id;
                        m_selectedIds = {m_selectedPageId};
                    } else {
                        m_selectedPageId = 0;
                        m_selectedIds.clear();
                    }
                    if (m_session.export_config.output_dir.empty() && !m_session.sources.empty()) {
                        m_session.export_config.output_dir = pathToUtf8(
                            u8path(m_session.sources.front().path).parent_path() / "output_scans");
                    }
                    setJobStatus(tr("App", "Ready"), 1.0f);
                    onSessionChanged.emit();
                    onUndoChanged.emit();
                    if (!warnings.empty()) {
                        std::string msg;
                        for (const auto& w : warnings) msg += w + "\n";
                        onProblem.emit(tr("App", "Error"), msg);
                    }
                } else {
                    setJobStatus(tr("App", "Ready"), 0.0f);
                    if (!warnings.empty()) {
                        std::string msg;
                        for (const auto& w : warnings) msg += w + "\n";
                        onProblem.emit(tr("App", "Error"), msg);
                    }
                }
                onJobChanged.emit();
            });
        } else {
            m_loading.store(false);
        }
    });
}

bool AppController::openProjectFile(std::string_view pathUtf8) {
    if (busy()) return false;
    ProjectSession loaded;
    if (!loaded.loadFromFile(pathUtf8)) {
        onProblem.emit(tr("App", "Error"), arg1(tr("App", "Failed to open project: %1"), pathUtf8));
        return false;
    }
    m_session = std::move(loaded);
    m_projectPath = std::string(pathUtf8);
    m_history.reset(m_session);
    if (!m_session.pages.empty()) {
        m_selectedPageId = m_session.pages.front().id;
        m_selectedIds = {m_selectedPageId};
    } else {
        m_selectedPageId = 0;
        m_selectedIds.clear();
    }
    onSessionChanged.emit();
    onUndoChanged.emit();
    return true;
}

bool AppController::saveProjectFile(std::string_view pathUtf8) {
    if (!m_session.saveToFile(pathUtf8)) {
        onProblem.emit(tr("App", "Error"), arg1(tr("App", "Failed to save project: %1"), pathUtf8));
        return false;
    }
    m_projectPath = std::string(pathUtf8);
    setJobStatus(arg1(tr("App", "Project saved to %1"), pathUtf8), 1.0f);
    onJobChanged.emit();
    return true;
}

void AppController::clearSession() {
    cancelActiveJob();
    joinWorkers();
    m_session.clear();
    m_projectPath.clear();
    m_selectedPageId = 0;
    m_selectedIds.clear();
    m_history.reset(m_session);
    onSessionChanged.emit();
    onUndoChanged.emit();
}

void AppController::setSelectedPageId(uint64_t id) {
    m_selectedPageId = id;
    m_selectedIds = (id != 0) ? std::vector<uint64_t>{id} : std::vector<uint64_t>{};
    onSelectionChanged.emit();
}

void AppController::setSelectedPageIds(const std::vector<uint64_t>& ids, uint64_t primaryId) {
    m_selectedIds = ids;
    m_selectedPageId = (primaryId != 0) ? primaryId : (ids.empty() ? 0 : ids.front());
    onSelectionChanged.emit();
}

void AppController::selectAllVisiblePages() {
    const auto vis = filteredPages();
    m_selectedIds.clear();
    for (const auto* p : vis) m_selectedIds.push_back(p->id);
    if (m_selectedPageId == 0 && !m_selectedIds.empty()) m_selectedPageId = m_selectedIds.front();
    onSelectionChanged.emit();
}

void AppController::clearSelection() {
    m_selectedPageId = 0;
    m_selectedIds.clear();
    onSelectionChanged.emit();
}

void AppController::selectAdjacentPage(int delta) {
    const auto vis = filteredPages();
    if (vis.empty()) return;
    int idx = 0;
    for (size_t i = 0; i < vis.size(); ++i) {
        if (vis[i]->id == m_selectedPageId) { idx = static_cast<int>(i); break; }
    }
    const int next = std::clamp(idx + delta, 0, static_cast<int>(vis.size()) - 1);
    setSelectedPageId(vis[static_cast<size_t>(next)]->id);
}

const LogicalPage* AppController::selectedPage() const noexcept {
    if (m_selectedPageId == 0) return nullptr;
    return m_session.findPage(m_selectedPageId);
}

const SourceItem* AppController::selectedSource() const noexcept {
    const auto* p = selectedPage();
    return p ? m_session.findSource(p->source_id) : nullptr;
}

void AppController::setFilterMode(ImportFilterMode mode) {
    m_filterMode = mode;
    onStateChanged.emit();
}

void AppController::setSearchQuery(std::string_view query) {
    m_searchQuery = std::string(query);
    onStateChanged.emit();
}

std::vector<const LogicalPage*> AppController::filteredPages() const {
    const std::string needle = toLowerAscii(m_searchQuery);
    std::vector<const LogicalPage*> out;
    out.reserve(m_session.pages.size());
    for (const auto& p : m_session.pages) {
        const auto* src = m_session.findSource(p.source_id);
        if (m_filterMode == ImportFilterMode::Spreads && (!src || !src->is_spread_detected)) continue;
        if (m_filterMode == ImportFilterMode::ReviewFlagged && !p.geometry.flagged_for_review) continue;
        if (m_filterMode == ImportFilterMode::Duplicates && (!src || !src->is_duplicate_skipped)) continue;
        if (!needle.empty()) {
            const std::string hay = toLowerAscii(p.display_name + " " + p.work_slug_or_title);
            if (hay.find(needle) == std::string::npos) continue;
        }
        out.push_back(&p);
    }
    return out;
}

void AppController::commitHistory(const std::string& description) {
    m_history.push(description, m_session);
    onUndoChanged.emit();
}

void AppController::setDocumentProfile(DocumentProfile profile, bool applyPresetToAll) {
    m_session.profile = profile;
    if (applyPresetToAll) {
        const auto preset = presetForProfile(profile, AppSettings::instance().defaultDpi());
        for (auto& p : m_session.pages) {
            p.restoration = preset.restoration;
            p.geometry.margin_top_mm = preset.margin_mm;
            p.geometry.margin_right_mm = preset.margin_mm;
            p.geometry.margin_bottom_mm = preset.margin_mm;
            p.geometry.margin_left_mm = preset.margin_mm;
        }
    }
    commitHistory("Change document profile");
    onStateChanged.emit();
}

void AppController::setSelectedRotation(int degreesCw) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    auto* src = m_session.findSource(p->source_id);
    if (!src) return;
    const int rot = ((degreesCw % 360) + 360) % 360;
    if (src->rotation_cw == rot) return;
    src->rotation_cw = rot;
    src->rotation_overridden = true;
    rebuildPagesForSource(m_session, src->id);
    onThumbnailInvalidated.emit(p->id);
    for (const auto& pg : m_session.pages) {
        if (pg.source_id == src->id) {
            m_selectedPageId = pg.id;
            m_selectedIds = {pg.id};
            break;
        }
    }
    commitHistory("Rotate source");
    onSessionChanged.emit();
}

void AppController::setSelectedSplitMode(PageSplitMode mode) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    auto* src = m_session.findSource(p->source_id);
    if (!src || src->split_mode == mode) return;
    src->split_mode = mode;
    rebuildPagesForSource(m_session, src->id);
    for (const auto& pg : m_session.pages) {
        if (pg.source_id == src->id) {
            m_selectedPageId = pg.id;
            m_selectedIds = {pg.id};
            break;
        }
    }
    commitHistory("Change page split");
    onSessionChanged.emit();
}

void AppController::setSelectedSpineNorm(float spineXNorm) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    auto* src = m_session.findSource(p->source_id);
    if (!src) return;
    src->spine_x_norm = std::clamp(spineXNorm, 0.30f, 0.70f);
    src->spine_overridden = true;
    rebuildPagesForSource(m_session, src->id);
    for (const auto& pg : m_session.pages) {
        if (pg.source_id == src->id) {
            m_selectedPageId = pg.id;
            m_selectedIds = {pg.id};
            break;
        }
    }
    commitHistory("Adjust spine split");
    onSessionChanged.emit();
}

void AppController::setSelectedWorkGrouping(bool startsNewWork, std::string_view slugOrTitle) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    p->starts_new_work = startsNewWork;
    p->work_slug_or_title = std::string(slugOrTitle);
    commitHistory("Edit work grouping");
    onStateChanged.emit();
}

void AppController::setSelectedExcluded(bool excluded) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    p->excluded = excluded;
    commitHistory(excluded ? "Exclude page" : "Include page");
    onStateChanged.emit();
}

void AppController::updateSelectedGeometry(const PageGeometry& geom, bool markOverridden, const char* desc) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    p->geometry = geom;
    syncSplineEndpointsFromCorners(p->geometry);
    if (markOverridden) p->geometry_overridden = true;
    ++m_geometryRevision;
    commitHistory(desc ? desc : "Edit geometry");
    onStateChanged.emit();
}

void AppController::redetectSelectedGeometry() {
    if (m_selectedPageId == 0) return;
    if (redetectPageGeometry(m_session, m_selectedPageId)) {
        ++m_geometryRevision;
        commitHistory("Auto-detect geometry");
        onStateChanged.emit();
    }
}

void AppController::redetectAllPages() {
    for (const auto& p : m_session.pages) redetectPageGeometry(m_session, p.id);
    ++m_geometryRevision;
    commitHistory("Re-detect all pages");
    onStateChanged.emit();
}

void AppController::applyMarginsToBatch(float topMm, float rightMm, float bottomMm, float leftMm) {
    for (auto& p : m_session.pages) {
        p.geometry.margin_top_mm = std::clamp(topMm, 0.0f, 40.0f);
        p.geometry.margin_right_mm = std::clamp(rightMm, 0.0f, 40.0f);
        p.geometry.margin_bottom_mm = std::clamp(bottomMm, 0.0f, 40.0f);
        p.geometry.margin_left_mm = std::clamp(leftMm, 0.0f, 40.0f);
    }
    ++m_geometryRevision;
    commitHistory("Apply margins to batch");
    onStateChanged.emit();
}

void AppController::addVerticalSplitToSelected(float yNorm) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    p->vertical_splits_y.push_back(std::clamp(yNorm, 0.06f, 0.94f));
    std::sort(p->vertical_splits_y.begin(), p->vertical_splits_y.end());
    commitHistory("Add vertical split");
    onStateChanged.emit();
}

void AppController::moveVerticalSplitOnSelected(size_t index, float yNorm) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p || index >= p->vertical_splits_y.size()) return;
    p->vertical_splits_y[index] = std::clamp(yNorm, 0.06f, 0.94f);
    std::sort(p->vertical_splits_y.begin(), p->vertical_splits_y.end());
    commitHistory("Move vertical split");
    onStateChanged.emit();
}

void AppController::clearVerticalSplitsOnSelected() {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p || p->vertical_splits_y.empty()) return;
    p->vertical_splits_y.clear();
    commitHistory("Clear vertical splits");
    onStateChanged.emit();
}

void AppController::updateSelectedRestoration(const RestorationParams& params, const char* desc) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p) return;
    p->restoration = params;
    p->restoration_overridden = true;
    ++m_restorationRevision;
    commitHistory(desc ? desc : "Edit restoration");
    onStateChanged.emit();
}

void AppController::applyRestorationToBatch(const RestorationParams& params) {
    for (auto& p : m_session.pages) {
        p.restoration = params;
    }
    ++m_restorationRevision;
    commitHistory("Apply restoration to batch");
    onStateChanged.emit();
}

void AppController::addRetouchStrokeToSelected(const RetouchStroke& stroke) {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p || stroke.points.empty()) return;
    p->retouch_strokes.push_back(stroke);
    ++m_restorationRevision;
    commitHistory(stroke.restore_original ? "Restore brush stroke" : "Clean brush stroke");
    onStateChanged.emit();
}

void AppController::clearRetouchStrokesOnSelected() {
    auto* p = m_session.findPage(m_selectedPageId);
    if (!p || p->retouch_strokes.empty()) return;
    p->retouch_strokes.clear();
    ++m_restorationRevision;
    commitHistory("Clear retouch strokes");
    onStateChanged.emit();
}

void AppController::updateExportConfig(const ExportConfig& cfg) {
    m_session.export_config = cfg;
    if (!cfg.output_dir.empty()) AppSettings::instance().setLastExportFolder(cfg.output_dir);
    onStateChanged.emit();
}

bool AppController::undo() {
    if (!m_history.undo(m_session)) return false;
    ++m_geometryRevision;
    ++m_restorationRevision;
    onSessionChanged.emit();
    onUndoChanged.emit();
    return true;
}

bool AppController::redo() {
    if (!m_history.redo(m_session)) return false;
    ++m_geometryRevision;
    ++m_restorationRevision;
    onSessionChanged.emit();
    onUndoChanged.emit();
    return true;
}

bool AppController::jumpToHistory(size_t cursor) {
    if (!m_history.jumpTo(cursor, m_session)) return false;
    ++m_geometryRevision;
    ++m_restorationRevision;
    onSessionChanged.emit();
    onUndoChanged.emit();
    return true;
}

void AppController::setTheme(std::string_view theme) {
    AppSettings::instance().setTheme(theme);
    onThemeChanged.emit();
}

std::string AppController::theme() const {
    return AppSettings::instance().theme();
}

void AppController::setLanguage(std::string_view lang) {
    AppSettings::instance().setLanguage(lang);
    I18n::instance().setLanguage(lang);
    onLanguageChanged.emit();
}

std::string AppController::language() const {
    return AppSettings::instance().language();
}

void AppController::setDefaultDpi(int32_t dpi) {
    AppSettings::instance().setDefaultDpi(dpi);
}

void AppController::setProcessingGpu(std::string_view gpuId) {
    AppSettings::instance().setProcessingGpu(gpuId);
    setPreferredProcessingGpu(gpuId);
    ++m_geometryRevision;
    onStateChanged.emit();
}

std::string AppController::processingGpu() const {
    return AppSettings::instance().processingGpu();
}

std::vector<PlannedExportItem> AppController::plannedExports() const {
    return buildExportPlan(m_session);
}

void AppController::startBatchExport() {
    if (busy()) return;
    const auto plan = buildExportPlan(m_session);
    if (plan.empty()) {
        onProblem.emit(tr("App", "Error"), tr("Dialogs", "No pages to export."));
        return;
    }
    if (m_session.export_config.output_dir.empty()) {
        onProblem.emit(tr("App", "Error"), tr("Dialogs", "Please choose an output folder first."));
        return;
    }

    joinWorkers();
    m_cancelFlag.store(false);
    m_exporting.store(true);
    setJobStatus(tr("Dialogs", "Exporting…"), 0.0f);
    onJobChanged.emit();

    ProjectSession snap = m_session;
    m_worker = std::thread([this, snap = std::move(snap)]() {
        const auto res = executeBatchExport(
            snap, &m_cancelFlag,
            [this](const AnalysisProgress& pr) {
                const float frac = pr.total > 0 ? static_cast<float>(pr.current) / static_cast<float>(pr.total) : 0.0f;
                setJobStatus(arg2(tr("App", "Exporting %1 of %2…"),
                                  std::to_string(pr.current), std::to_string(pr.total)) + "  " + pr.label,
                             frac);
                if (m_dispatcher) m_dispatcher->post([this]() { onJobChanged.emit(); });
            });

        std::string summary;
        if (res.cancelled) {
            summary = arg1(tr("App", "Cancelled after %1 item(s)."), std::to_string(res.exported_files));
        } else {
            summary = arg2(tr("App", "Exported %1 output file(s) to %2."),
                           std::to_string(res.exported_files), snap.export_config.output_dir);
            if (!res.errors.empty()) {
                summary += "\n";
                for (const auto& e : res.errors) summary += "\n" + e;
            }
        }
        const bool hadErr = res.failed_files > 0;
        if (m_dispatcher) {
            m_dispatcher->post([this, summary = std::move(summary), hadErr]() {
                m_exporting.store(false);
                setJobStatus(tr("App", "Ready"), 1.0f);
                onJobChanged.emit();
                onExportFinished.emit(summary, hadErr);
            });
        } else {
            m_exporting.store(false);
        }
    });
}

} // namespace sss
