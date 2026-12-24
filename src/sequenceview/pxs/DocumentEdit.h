#pragma once
// An edit of a show, to undo: what a part of it was and what it became. Once another show is loaded, or the sequencer is gone, its steps do
// nothing.
#include <pxs/Sequencer.h>

#include <QPointer>
#include <QUndoCommand>

#include <functional>
#include <utility>

namespace pxs::sequenceview {

template <class State>
class DocumentEdit : public QUndoCommand
{
public:
    using Put = std::function<void(const State &)>;
    // `applied`: pushed once it is done, the first redo does nothing
    DocumentEdit(Sequencer &sequencer, State before, State after, Put put, const QString &text, bool applied = false)
        : QUndoCommand(text), m_sequencer(&sequencer), m_revision(sequencer.documentRevision()), m_before(std::move(before)),
          m_after(std::move(after)), m_put(std::move(put)), m_applied(applied)
    {
    }
    void undo() override { put(m_before); }
    void redo() override
    {
        if (!std::exchange(m_applied, false)) put(m_after);
    }

protected:
    bool sameDocument(const DocumentEdit &other) const { return m_sequencer == other.m_sequencer && m_revision == other.m_revision; }
    const State &after() const { return m_after; }
    void setAfter(State state) { m_after = std::move(state); }

private:
    void put(const State &state)
    {
        if (m_sequencer && m_sequencer->documentRevision() == m_revision) m_put(state);
    }
    QPointer<Sequencer> m_sequencer;
    quint64 m_revision;
    State m_before, m_after;
    Put m_put;
    bool m_applied;
};

} // namespace pxs::sequenceview
