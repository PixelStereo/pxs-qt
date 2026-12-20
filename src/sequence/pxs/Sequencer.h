#pragma once
// The sequencer (pxs-core's pxs::core::sequence::Sequencer: GO, waits, follows, groups, tracking, the document of sequences and profiles) as a Qt
// object: the signals of its changes, and the clock that moves its time.
//
// The sequencer lives on one thread, the one that built it, which owns what the host drives (a pxs::core::tree::Tree aborts when used from
// another). Its clock is a QTimer of that thread, running only while something is on its way: a wait ends within about 2 ms of its time when
// the thread's event loop is free, and a late tick catches up at once (the time that really went by is given to advance(), at the pace of
// setTimeScale()). A command from another thread (OSC) goes through post(): it runs on the sequencer's thread, in order.
//
// What it plays and recalls is the application's: a pxs::core::sequence::Host (snapshots, presets, timelines, the musical clock).
#include <pxs/BeatClock.h>
#include <pxs/core/sequence/sequencer.h>

#include <pxs/core/frame_clock.h>
#include <QObject>
#include <QTimer>
#include <QUuid>

#include <functional>

namespace pxs {

class Sequencer : public QObject, public core::sequence::Sequencer
{
    Q_OBJECT
public:
    using Host = core::sequence::Host;
    using Step = core::sequence::Step;
    using Sequence = core::sequence::Sequence;
    using StepFade = core::sequence::StepFade;
    using TimingProfile = core::sequence::TimingProfile;
    using Continue = core::sequence::Continue;
    using Run = core::sequence::Sequencer::Run;

    explicit Sequencer(Host &host, QObject *parent = nullptr);
    ~Sequencer() override;

    QString documentToken() const { return m_instance + QString::number(documentRevision()); }

    // Time scale for waits (1 is real time, 0 is paused).
    void setTimeScale(double scale);
    double timeScale() const { return m_scale; }
    bool clockRunning() const { return m_timer.isActive(); }

    // Runs `command` on the sequencer's thread, in the order posted (at once when called from it). The way to GO, STOP or edit from another
    // thread; a command that finds its sequence gone does nothing
    void post(std::function<void(core::sequence::Sequencer &)> command);

signals:
    void changed();         // the sequences, the profiles or the startup
    void positionChanged(); // the selection or a playhead

private:
    void tick();
    void schedule();

    const QString m_instance = QUuid::createUuid().toString();
    QTimer m_timer;
    pxs::core::FrameClock m_clock;
    double m_scale = 1;
};

} // namespace pxs
