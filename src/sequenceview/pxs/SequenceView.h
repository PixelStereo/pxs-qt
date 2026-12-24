#pragma once
// A sequence (pxs/Sequencer.h) as a cue list on screen, for an application whose steps drive timelines: GO (big, with the step on
// standby and where the steps on their way are), GO BACK, Stop, Stop all; and one row per step: its text, its pre-wait, what it does to
// a timeline and the value it takes (a seek's time, a speed), its post-wait, and then: GO (the next step waits for GO) or AUTO (it
// follows), a double-click flips it. While a step is on its way, its times fill in their colours: the pre-wait yellow, the
// action green, the post-wait blue. The step GO plays is framed in red, the one played is green. Edits are undo steps of the
// application's stack. A step made of several actions (a group) is shown, not edited here.
#include <pxs/Sequencer.h>

#include <QUndoCommand>
#include <QPointer>
#include <QWidget>

#include <set>
#include <utility>
#include <vector>

class QFrame;
class QMenu;
class QLabel;
class QPushButton;
class QTableWidget;
class QUndoStack;
class QListWidget;

namespace pxs::sequenceview {

// What the view asks of the application
class SequenceViewHost
{
public:
    virtual ~SequenceViewHost() = default;
    // The timelines a step can drive (id, name), in order
    virtual std::vector<std::pair<quint64, QString>> timelines() const = 0;
    // The timeline a new step drives (the one the application shows)
    virtual quint64 currentTimeline() const { return 0; }
    virtual QString presetTargetName(const std::string &path) const { return QString::fromStdString(path); }
    virtual QString snapshotName(quint64) const { return {}; }
    virtual const pxs::core::tree::Preset *preset(quint64) const { return nullptr; }
    // Stop all: every wait and follow, and what the application stops with them (its timelines)
    virtual void stopAll(Sequencer &sequencer) { sequencer.stopAll(); }
};

// A sequence as it was edited: an undo step (the view pushes them; an application may too)
class SetSequence : public QUndoCommand
{
public:
    SetSequence(Sequencer &seq, int index, const Sequencer::Sequence &before, const Sequencer::Sequence &after, const QString &text, bool applied = false);
    void redo() override;
    void undo() override;

private:
    QPointer<Sequencer> m_seq;
    quint64 m_revision;
    quint64 m_id;
    bool m_applied;
    Sequencer::Sequence m_before, m_after;
};

class SetProfiles : public QUndoCommand
{
public:
    SetProfiles(Sequencer &seq, std::vector<Sequencer::TimingProfile> before,
                std::vector<Sequencer::TimingProfile> after, const QString &text, bool applied = false);
    void redo() override;
    void undo() override;

private:
    QPointer<Sequencer> m_seq;
    quint64 m_revision;
    std::vector<Sequencer::TimingProfile> m_before, m_after;
    bool m_applied;
};

void addSimplifyCueAction(QMenu &menu, const Sequencer::Sequence &sequence, int step, QObject *context,
                          std::function<void()> simplify);
QString timecodeText(double seconds);
double parseTimecode(const QString &text);

class SequenceView : public QWidget
{
public:
    SequenceView(Sequencer &sequencer, SequenceViewHost *host, QUndoStack *undo, QWidget *parent = nullptr);

    void fillStepColumn(bool fill);
    void rebuild(); // Refresh the steps and their available targets.
    void inspectStep(int row);
    // The selected cues, together and in their order, before the row `target` (what a drop does)
    void moveSelection(int target);
    QWidget *stepInspector(int row, QWidget *parent);
    void setInspectorSink(std::function<void(QWidget *)> sink) { m_inspectorSink = std::move(sink); }

    // The time of a step as the list shows it: 2.5 under a minute, 1:05.0 beyond, ∞ endless
    static QString seconds(double t);

private:
    Sequencer::Sequence sequence() const;
    void refresh();      // the step played, the one on standby, the times of the steps on their way
    void scheduleInspectorUpdate();
    void store();        // the rows, as edited, to the sequence (an undo step)
    void apply(Sequencer::Sequence after, const QString &text);
    bool editingCell() const; // a cell's editor has the keyboard: the rows are not made again under it
    bool typing() const; // a step being edited: Space and Escape are not GO and Stop all

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    QTimer *m_poll;
    std::set<int> m_previousRows;
    bool m_refreshAll = true;
    Sequencer &m_seq;
    SequenceViewHost *m_host;
    QUndoStack *m_undo;
    QTableWidget *m_table;
    QFrame *m_dropLine = nullptr;
    QPushButton *m_go;
    QLabel *m_next, *m_state;
    std::function<void(QWidget *)> m_inspectorSink;
    quint64 m_renderedSequence = 0;
    Sequencer::Sequence m_shown; // what the rows show: only what differs from it was edited in them
    bool m_stale = false;        // the sequence changed while a cell was being edited
    bool m_filling = false;
    bool m_inspectorUpdatePending = false;
};

} // namespace pxs::sequenceview
