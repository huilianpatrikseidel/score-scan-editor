#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "core/CoreExport.h"
#include "core/ProjectSession.h"

namespace sss {

/// Snapshot-based Undo/Redo history matching ExifGuiEditor's EditHistoryController contract.
class SSSCORE_EXPORT SessionHistory {
public:
    explicit SessionHistory(size_t maxEntries = 64);

    void reset(const ProjectSession& initial);
    void push(std::string description, const ProjectSession& afterState);

    [[nodiscard]] bool canUndo() const noexcept { return m_cursor > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return m_cursor + 1 < m_entries.size(); }
    [[nodiscard]] size_t cursor() const noexcept { return m_cursor; }
    [[nodiscard]] std::string undoDescription() const;
    [[nodiscard]] std::string redoDescription() const;
    [[nodiscard]] std::vector<std::string> descriptions() const;

    bool undo(ProjectSession& target);
    bool redo(ProjectSession& target);
    bool jumpTo(size_t targetCursor, ProjectSession& target);

private:
    struct Entry {
        std::string description;
        ProjectSession snapshot;
    };
    size_t m_maxEntries{64};
    size_t m_cursor{0};
    std::vector<Entry> m_entries;
};

} // namespace sss
