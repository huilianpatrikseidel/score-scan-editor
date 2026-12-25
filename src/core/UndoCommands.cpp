#include "core/UndoCommands.h"

#include <algorithm>

namespace sss {

SessionHistory::SessionHistory(size_t maxEntries)
    : m_maxEntries(std::max<size_t>(4, maxEntries)) {}

void SessionHistory::reset(const ProjectSession& initial) {
    m_entries.clear();
    m_entries.push_back({"Initial state", initial});
    m_cursor = 0;
}

void SessionHistory::push(std::string description, const ProjectSession& afterState) {
    if (m_entries.empty()) {
        reset(afterState);
        return;
    }
    if (m_cursor + 1 < m_entries.size()) {
        m_entries.erase(m_entries.begin() + static_cast<ptrdiff_t>(m_cursor + 1), m_entries.end());
    }
    m_entries.push_back({std::move(description), afterState});
    if (m_entries.size() > m_maxEntries + 1) {
        m_entries.erase(m_entries.begin() + 1); // Keep initial state at index 0
    }
    m_cursor = m_entries.size() - 1;
}

std::string SessionHistory::undoDescription() const {
    return canUndo() ? m_entries[m_cursor].description : std::string{};
}

std::string SessionHistory::redoDescription() const {
    return canRedo() ? m_entries[m_cursor + 1].description : std::string{};
}

std::vector<std::string> SessionHistory::descriptions() const {
    std::vector<std::string> out;
    if (m_entries.size() <= 1) return out;
    out.reserve(m_entries.size() - 1);
    for (size_t i = 1; i < m_entries.size(); ++i) out.push_back(m_entries[i].description);
    return out;
}

bool SessionHistory::undo(ProjectSession& target) {
    if (!canUndo()) return false;
    --m_cursor;
    target = m_entries[m_cursor].snapshot;
    return true;
}

bool SessionHistory::redo(ProjectSession& target) {
    if (!canRedo()) return false;
    ++m_cursor;
    target = m_entries[m_cursor].snapshot;
    return true;
}

bool SessionHistory::jumpTo(size_t targetCursor, ProjectSession& target) {
    if (m_entries.empty()) return false;
    const size_t clamped = std::min(targetCursor, m_entries.size() - 1);
    if (clamped == m_cursor) return false;
    m_cursor = clamped;
    target = m_entries[m_cursor].snapshot;
    return true;
}

} // namespace sss
