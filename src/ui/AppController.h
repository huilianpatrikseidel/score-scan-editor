#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <guik/guik.hpp>

#include "core/BatchRunner.h"
#include "core/ProjectSession.h"
#include "core/UndoCommands.h"
#include "ui/AppExport.h"
#include "ui/UiDispatcher.h"

namespace sss {

enum class ImportFilterMode : uint8_t {
    All = 0,
    Spreads = 1,
    ReviewFlagged = 2,
    Duplicates = 3
};

class SSSAPP_EXPORT AppController {
public:
    explicit AppController(IUiDispatcher* dispatcher);
    ~AppController();

    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;

    // Session lifecycle
    void openPaths(const std::vector<std::string>& paths, bool append = false);
    bool openProjectFile(std::string_view pathUtf8);
    bool saveProjectFile(std::string_view pathUtf8);
    void clearSession();
    void cancelActiveJob();

    [[nodiscard]] bool hasPages() const noexcept { return !m_session.pages.empty() || !m_session.sources.empty(); }
    [[nodiscard]] bool busy() const noexcept { return m_loading.load() || m_exporting.load(); }
    [[nodiscard]] bool loading() const noexcept { return m_loading.load(); }
    [[nodiscard]] bool exporting() const noexcept { return m_exporting.load(); }
    [[nodiscard]] float jobProgress() const noexcept { return m_jobProgress.load(); }
    [[nodiscard]] std::string jobStatusText() const;

    [[nodiscard]] const ProjectSession& session() const noexcept { return m_session; }
    [[nodiscard]] const std::string& projectFilePath() const noexcept { return m_projectPath; }

    // Selection & filtering
    void setSelectedPageId(uint64_t id);
    void setSelectedPageIds(const std::vector<uint64_t>& ids, uint64_t primaryId);
    void selectAllVisiblePages();
    void clearSelection();
    void selectAdjacentPage(int delta);
    [[nodiscard]] uint64_t selectedPageId() const noexcept { return m_selectedPageId; }
    [[nodiscard]] const std::vector<uint64_t>& selectedPageIds() const noexcept { return m_selectedIds; }
    [[nodiscard]] const LogicalPage* selectedPage() const noexcept;
    [[nodiscard]] const SourceItem* selectedSource() const noexcept;

    void setFilterMode(ImportFilterMode mode);
    [[nodiscard]] ImportFilterMode filterMode() const noexcept { return m_filterMode; }
    void setSearchQuery(std::string_view query);
    [[nodiscard]] const std::string& searchQuery() const noexcept { return m_searchQuery; }
    [[nodiscard]] std::vector<const LogicalPage*> filteredPages() const;

    // Edits (all recorded in Undo history)
    void setDocumentProfile(DocumentProfile profile, bool applyPresetToAll = false);
    void setSelectedRotation(int degreesCw);
    void setSelectedSplitMode(PageSplitMode mode);
    void setSelectedSpineNorm(float spineXNorm);
    void setSelectedWorkGrouping(bool startsNewWork, std::string_view slugOrTitle);
    void setSelectedExcluded(bool excluded);
    void updateSelectedGeometry(const PageGeometry& geom, bool markOverridden = true, const char* desc = "Edit geometry");
    void redetectSelectedGeometry();
    void redetectAllPages();
    void applyMarginsToBatch(float topMm, float rightMm, float bottomMm, float leftMm);
    void addVerticalSplitToSelected(float yNorm = 0.50f);
    void moveVerticalSplitOnSelected(size_t index, float yNorm);
    void clearVerticalSplitsOnSelected();
    void updateSelectedRestoration(const RestorationParams& params, const char* desc = "Edit restoration");
    void applyRestorationToBatch(const RestorationParams& params);
    void addRetouchStrokeToSelected(const RetouchStroke& stroke);
    void clearRetouchStrokesOnSelected();
    void updateExportConfig(const ExportConfig& cfg);

    // Undo / Redo / History jump
    [[nodiscard]] bool canUndo() const noexcept { return m_history.canUndo(); }
    [[nodiscard]] bool canRedo() const noexcept { return m_history.canRedo(); }
    [[nodiscard]] std::string undoDescription() const { return m_history.undoDescription(); }
    [[nodiscard]] std::string redoDescription() const { return m_history.redoDescription(); }
    [[nodiscard]] std::vector<std::string> historyDescriptions() const { return m_history.descriptions(); }
    [[nodiscard]] size_t historyCursor() const noexcept { return m_history.cursor(); }
    bool undo();
    bool redo();
    bool jumpToHistory(size_t cursor);

    // Preferences
    void setTheme(std::string_view theme);
    [[nodiscard]] std::string theme() const;
    void setLanguage(std::string_view lang);
    [[nodiscard]] std::string language() const;
    void setDefaultDpi(int32_t dpi);
    void setProcessingGpu(std::string_view gpuId);
    [[nodiscard]] std::string processingGpu() const;

    // Revision counters so Geometry edits immediately invalidate Clean & Restore cache
    [[nodiscard]] uint64_t geometryRevision() const noexcept { return m_geometryRevision; }
    [[nodiscard]] uint64_t restorationRevision() const noexcept { return m_restorationRevision; }

    // Export
    [[nodiscard]] std::vector<PlannedExportItem> plannedExports() const;
    void startBatchExport();

    // Workspace signals
    guik::Signal<> onSessionChanged;
    guik::Signal<> onSelectionChanged;
    guik::Signal<> onStateChanged;
    guik::Signal<> onUndoChanged;
    guik::Signal<> onJobChanged;
    guik::Signal<std::string, bool> onExportFinished; // summary, hadFailures
    guik::Signal<std::string, std::string> onProblem;   // title, message
    guik::Signal<> onThemeChanged;
    guik::Signal<> onLanguageChanged;
    guik::Signal<uint64_t> onThumbnailInvalidated;

private:
    void commitHistory(const std::string& description);
    void joinWorkers();
    void setJobStatus(const std::string& text, float frac);

    IUiDispatcher* m_dispatcher{nullptr};
    ProjectSession m_session;
    SessionHistory m_history;
    std::string m_projectPath;

    uint64_t m_selectedPageId{0};
    uint64_t m_geometryRevision{1};
    uint64_t m_restorationRevision{1};
    std::vector<uint64_t> m_selectedIds;
    ImportFilterMode m_filterMode{ImportFilterMode::All};
    std::string m_searchQuery;

    std::atomic<bool> m_loading{false};
    std::atomic<bool> m_exporting{false};
    std::atomic<bool> m_cancelFlag{false};
    std::atomic<float> m_jobProgress{0.0f};
    mutable std::mutex m_statusMutex;
    std::string m_jobStatusText;
    std::thread m_worker;
};

} // namespace sss
