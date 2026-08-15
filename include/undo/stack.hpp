#pragma once

// undo::stack - a bounded, coalescing, transactional undo/redo history.
//
// Why this exists rather than a dependency: there is no widely adopted standalone C++ undo library.
// Qt ships QUndoStack, but it drags QtGui in and cannot be shared with a non-Qt front-end - which is
// exactly the case here, where an ImGui panel and a Qt panel must show ONE history. So this header
// depends on nothing but the C++17 standard library.
//
// MODEL
//
// The history is a vector of *entries*. An entry holds one or more commands and is the unit of
// undo: a plain push creates an entry of one, a transaction creates an entry of many. m_index is
// how many entries are currently applied, so entries[0, index) are done and [index, size) are the
// redo tail.
//
//      applied ---------------->|<---------- redo tail
//      [ e0 ][ e1 ][ e2 ][ e3 ] | [ e4 ][ e5 ]
//                            index = 4
//
// Pushing while a redo tail exists discards that tail, which is the conventional behaviour.

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "command.hpp"

namespace giraphics::undo {

template <class Cmd>
class stack
{
public:
    using command_type = Cmd;

    /// One unit of undo. Holds several commands only when produced by a transaction.
    struct entry
    {
        std::vector<Cmd> commands;
        std::string      label;
    };

    /// capacity 0 means unbounded.
    explicit stack(std::size_t capacity = 0) : m_capacity(capacity) {}

    //----------------------------------------------------------------------------------------
    // Recording
    //----------------------------------------------------------------------------------------

    /// Applies the command, then records it.
    void push(Cmd cmd)
    {
        cmd.apply();
        record(std::move(cmd));
    }

    /// Records a command whose effect the caller has ALREADY performed.
    ///
    /// Immediate-mode UIs need this: by the time ImGui::DragFloat returns true it has already
    /// written the new value into the variable, so re-applying would be a redundant second write.
    void push_applied(Cmd cmd)
    {
        record(std::move(cmd));
    }

    //----------------------------------------------------------------------------------------
    // Navigation
    //----------------------------------------------------------------------------------------

    bool undo()
    {
        if (!can_undo()) return false;

        // Reverse order within the entry: a transaction's commands were applied front to back, so
        // undoing them back to front is what restores the original state when they overlap.
        entry& e = m_entries[m_index - 1];
        for (std::size_t i = e.commands.size(); i-- > 0;)
            e.commands[i].revert();

        --m_index;
        return true;
    }

    bool redo()
    {
        if (!can_redo()) return false;

        entry& e = m_entries[m_index];
        for (Cmd& c : e.commands)
            c.apply();

        ++m_index;
        return true;
    }

    bool can_undo() const { return m_index > 0; }
    bool can_redo() const { return m_index < m_entries.size(); }

    /// Moves the document to an arbitrary point in history - the one call a history-scrubbing UI
    /// needs. Returns false if the target is out of range, in which case nothing moves.
    bool jump_to(std::size_t target_index)
    {
        if (target_index > m_entries.size()) return false;

        while (m_index > target_index) undo();
        while (m_index < target_index) redo();
        return true;
    }

    //----------------------------------------------------------------------------------------
    // Coalescing
    //----------------------------------------------------------------------------------------
    //
    // A slider drag must be ONE history entry, not one per frame. The stack owns the merge policy;
    // the front-end supplies only the "the user is still holding this widget" signal, since that is
    // the one fact a library cannot know (ImGui::IsItemActive(), or a Qt editor still having focus).

    void begin_interaction() { m_interaction = true;  }
    void end_interaction  () { m_interaction = false; }
    bool in_interaction   () const { return m_interaction; }

    //----------------------------------------------------------------------------------------
    // Transactions
    //----------------------------------------------------------------------------------------

    /// RAII scope: every push during its lifetime collapses into a single undo entry.
    class transaction
    {
    public:
        transaction(stack& owner, std::string label) : m_owner(&owner)
        {
            m_owner->begin_transaction(std::move(label));
        }

        ~transaction()
        {
            if (m_owner) m_owner->end_transaction();
        }

        transaction(transaction&& other) noexcept : m_owner(other.m_owner) { other.m_owner = nullptr; }
        transaction& operator=(transaction&&) = delete;
        transaction(const transaction&)       = delete;
        transaction& operator=(const transaction&) = delete;

    private:
        stack* m_owner;
    };

    /// `auto tx = stack.scoped_transaction("Reset transform");`
    transaction scoped_transaction(std::string label = std::string{})
    {
        return transaction(*this, std::move(label));
    }

    void begin_transaction(std::string label = std::string{})
    {
        if (m_tx_depth == 0)
        {
            m_tx.commands.clear();
            m_tx.label = std::move(label);
        }
        ++m_tx_depth;
    }

    void end_transaction()
    {
        if (m_tx_depth == 0) return;
        if (--m_tx_depth != 0) return;   // only the outermost scope commits

        if (m_tx.commands.empty()) return;   // an empty transaction leaves no trace

        if (m_tx.label.empty() && !m_tx.commands.empty())
            m_tx.label = label_of(m_tx.commands.front());

        m_entries.push_back(std::move(m_tx));
        m_tx = entry{};
        m_index = m_entries.size();
        trim();
    }

    bool in_transaction() const { return m_tx_depth > 0; }

    //----------------------------------------------------------------------------------------
    // Inspection - enough to render a history list
    //----------------------------------------------------------------------------------------

    std::size_t  size () const { return m_entries.size(); }
    bool         empty() const { return m_entries.empty(); }
    std::size_t  index() const { return m_index; }

    const entry& at(std::size_t i) const { return m_entries[i]; }

    /// Label of entry i, falling back to the first command's label.
    const std::string& label_at(std::size_t i) const { return m_entries[i].label; }

    //----------------------------------------------------------------------------------------
    // Capacity
    //----------------------------------------------------------------------------------------

    void set_capacity(std::size_t capacity)
    {
        m_capacity = capacity;
        trim();
    }

    std::size_t capacity() const { return m_capacity; }

    //----------------------------------------------------------------------------------------
    // Dirty tracking
    //----------------------------------------------------------------------------------------

    /// Call after saving. The document is then clean until the history moves away from this point.
    void mark_saved()
    {
        m_saved_index = m_index;
        m_saved_valid = true;
    }

    /// True when the current position differs from the last mark_saved(). Undoing back to the saved
    /// point correctly reports clean again.
    bool is_dirty() const
    {
        return !m_saved_valid || m_index != m_saved_index;
    }

    void clear()
    {
        m_entries.clear();
        m_tx = entry{};
        m_tx_depth    = 0;
        m_index       = 0;
        m_saved_index = 0;
        m_saved_valid = true;
        m_interaction = false;
    }

private:
    void record(Cmd cmd)
    {
        if (m_tx_depth > 0)
        {
            // Inside a transaction the commands accumulate; merging still applies so a drag inside
            // a transaction does not bloat it.
            if (!try_merge(m_tx.commands, cmd))
                m_tx.commands.push_back(std::move(cmd));
            return;
        }

        // Any new edit invalidates the redo tail. Do this BEFORE attempting a merge, so we never
        // merge into an entry that is about to be discarded.
        if (m_index < m_entries.size())
        {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_index), m_entries.end());
            if (m_saved_index > m_index)
                m_saved_valid = false;   // the saved point lived in the discarded tail
        }

        if (m_interaction && !m_entries.empty() && m_entries.back().commands.size() == 1)
        {
            if (try_merge(m_entries.back().commands, cmd))
                return;   // absorbed; index and history length are unchanged
        }

        entry e;
        e.label = label_of(cmd);
        e.commands.push_back(std::move(cmd));
        m_entries.push_back(std::move(e));
        m_index = m_entries.size();
        trim();
    }

    // Tries to absorb `cmd` into the last command of `into`. Compiles to `return false` when Cmd
    // has no merge(), so a non-mergeable command type costs nothing.
    static bool try_merge(std::vector<Cmd>& into, const Cmd& cmd)
    {
        if constexpr (has_merge_v<Cmd>)
        {
            if (into.empty()) return false;
            return into.back().merge(cmd);
        }
        else
        {
            (void)into;
            (void)cmd;
            return false;
        }
    }

    // Drops the oldest entries once the history exceeds capacity. Only ever called when the redo
    // tail is empty, so the dropped entries are always applied ones and m_index simply shifts down.
    void trim()
    {
        if (m_capacity == 0 || m_entries.size() <= m_capacity) return;

        const std::size_t excess = m_entries.size() - m_capacity;
        m_entries.erase(m_entries.begin(), m_entries.begin() + static_cast<std::ptrdiff_t>(excess));

        m_index = (m_index > excess) ? (m_index - excess) : 0;

        // If the saved point scrolled off the end it can never be returned to, so the document must
        // report dirty from here on rather than falsely claiming clean at some unrelated position.
        if (m_saved_index >= excess) m_saved_index -= excess;
        else                         m_saved_valid = false;
    }

    std::vector<entry> m_entries;
    entry              m_tx;
    std::size_t        m_index       = 0;
    std::size_t        m_capacity    = 0;
    std::size_t        m_saved_index = 0;
    int                m_tx_depth    = 0;
    bool               m_saved_valid = true;
    bool               m_interaction = false;
};

}  // namespace giraphics::undo
