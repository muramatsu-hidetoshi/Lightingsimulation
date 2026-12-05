#pragma once

#include <nlohmann/json.hpp>
#include <vector>

/// シーン・設定の JSON スナップショットによる Undo / Redo 履歴管理。
class UndoHistory {
public:
    static constexpr size_t kMaxHistory = 50;

    void Reset(const nlohmann::json& initialSnapshot) {
        m_snapshots.clear();
        m_snapshots.push_back(initialSnapshot);
        m_savedSnapshot = initialSnapshot;
        m_cursor = 0;
    }

    void MarkSaved(const nlohmann::json& snapshot) {
        m_savedSnapshot = snapshot;
    }

    bool IsDirty() const {
        if (m_snapshots.empty() || m_cursor >= m_snapshots.size()) {
            return false;
        }
        return m_snapshots[m_cursor] != m_savedSnapshot;
    }

    bool RecordIfChanged(const nlohmann::json& currentSnapshot) {
        if (m_snapshots.empty()) {
            Reset(currentSnapshot);
            return false;
        }
        if (m_snapshots[m_cursor] == currentSnapshot) {
            return false;
        }

        // 現在位置より先の Redo 履歴を切り捨て
        if (m_cursor + 1 < m_snapshots.size()) {
            m_snapshots.erase(m_snapshots.begin() + static_cast<ptrdiff_t>(m_cursor + 1), m_snapshots.end());
        }

        m_snapshots.push_back(currentSnapshot);
        if (m_snapshots.size() > kMaxHistory) {
            m_snapshots.erase(m_snapshots.begin());
        }
        m_cursor = m_snapshots.size() - 1;
        return true;
    }

    bool CanUndo() const { return !m_snapshots.empty() && m_cursor > 0; }
    bool CanRedo() const { return !m_snapshots.empty() && (m_cursor + 1) < m_snapshots.size(); }

    const nlohmann::json* StepUndo() {
        if (!CanUndo()) {
            return nullptr;
        }
        --m_cursor;
        return &m_snapshots[m_cursor];
    }

    const nlohmann::json* StepRedo() {
        if (!CanRedo()) {
            return nullptr;
        }
        ++m_cursor;
        return &m_snapshots[m_cursor];
    }

    /// Undo/Redo で EntityId が再採番された後に現在スロットを再同期する。
    void SyncCurrent(const nlohmann::json& snapshot) {
        if (!m_snapshots.empty() && m_cursor < m_snapshots.size()) {
            m_snapshots[m_cursor] = snapshot;
        }
    }

    size_t GetUndoCount() const { return m_cursor; }
    size_t GetRedoCount() const { return m_snapshots.empty() ? 0 : (m_snapshots.size() - 1 - m_cursor); }

private:
    std::vector<nlohmann::json> m_snapshots;
    nlohmann::json              m_savedSnapshot;
    size_t                      m_cursor = 0;
};
