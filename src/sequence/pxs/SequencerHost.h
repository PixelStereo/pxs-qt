#pragma once
// What the sequencer (Sequencer.h) asks of the application that holds the show: the snapshots and presets a step recalls, the timelines
// it drives, the musical clock, and how the application runs (threaded, fades moved by hand in tests). An application gives one object
// that answers (NyxMap's Engine does); the sequencer never reaches the rest of the application. One without snapshots or presets leaves
// those answers as they are: no index, no duration, nothing recalled.
#include "Anim.h"
#include <pxs/BeatClock.h>
#include <pxs/core/tree/preset.h>

#include <QJsonObject>
#include <QString>
#include <QtGlobal>
#include <map>

namespace pxs {

// How a step times the snapshot or preset it recalls (Sequencer::Step::fade()). The content keeps its own times; the step says
// how long the recall takes and how those times follow:
//  - Follow: the values with a time of their own keep it, the others take `seconds` (a step's fade until now);
//  - Scale: every stored time and delay stretched together, so that the longest stored one ends at `seconds`;
//  - Uniform: every value over `seconds`, without delay.
// A cut (a time of 0) stays a cut. `seconds` < 0: the content's own fade (Scale and Uniform then change nothing).
// `curve`: an easing of the application for every value (-1: each value's own).
// `rules`: what the step says of some values, over the mode. A rule is kept by a key the sequencer does not read: the
// application gives it one and resolves it. The grammar NyxMap uses:
//   layer:<id>/<path>        one value of a layer      composition/<path>     one value of the composition
//   interaction:<id>/<path>  of an interaction         fixture:<id>/<path>    of a fixture
//   layer:<id>/cat:<key>     a category of one layer   */cat:<key>            a category of every layer
// A value's own rule wins over its layer's category, which wins over the category of every layer, which wins over the
// mode. Fields left at their default say nothing: a rule only changes what it sets.
struct StepFade {
    enum class Mode { Follow = 0, Scale = 1, Uniform = 2 };
    // time and delay in seconds (< 0: as the step says), curve an easing of the application (-1: as the step says), anchor
    // for a value that does not fade, its moment: 0 start, 1 middle, 2 end of the step's fade (-1: none), plus `offset`
    struct Rule {
        double time = -1, delay = -1;
        int curve = -1;
        int anchor = -1;
        double offset = 0;
        bool isEmpty() const { return time < 0 && delay < 0 && curve < 0 && anchor < 0 && offset == 0; }
        bool operator==(const Rule &o) const
        {
            return time == o.time && delay == o.delay && curve == o.curve && anchor == o.anchor && offset == o.offset;
        }
    };
    double seconds = -1;
    Mode mode = Mode::Follow;
    int curve = -1;
    std::map<QString, Rule> rules;
    // Of the step, not of what the host plays: the timing profile it uses (0: none), and whether its mode is its own even when it
    // is Follow (a profile's Scale left for Follow). The sequencer resolves them (Sequencer::resolvedFade): a host is given neither
    quint64 profile = 0;
    bool modeSet = false;
    bool isDefault() const { return seconds < 0 && mode == Mode::Follow && curve < 0 && rules.empty() && !profile && !modeSet; }
    bool operator==(const StepFade &o) const
    {
        return seconds == o.seconds && mode == o.mode && curve == o.curve && rules == o.rules && profile == o.profile && modeSet == o.modeSet;
    }
    bool operator!=(const StepFade &o) const { return !(*this == o); }
};

// Threads (sequence_threads_test checks them). The sequencer lives on one thread: the one that built it, which owns what the host drives
// (a pxs::core::tree::Tree aborts when used from another). Unless `fadesManual()` it has a clock thread of its own that decides WHEN
// and never touches the host's tree:
//  - COMMANDS: `recallSnapshot`, `recallSnapshotById`, `recallPreset`, `controlAnimation`, `finishRecalls`, `noteCueInput`,
//    `resumeAfterStop`, the recall set with Sequencer::setRecaller. They are always called on the sequencer's thread: at once for a GO
//    (go(), goTo()) made from it, else queued in order by the sequencer from the clock. A host never moves a command to a thread of its
//    own. The cost is one event of the owner's loop between the cue and the recall; the sequencer's thread must run its event loop;
//  - QUESTIONS: `timeScale` (about every 2 ms), `animationPlayTime`, `animationRemaining`, `beatClock`, `indexOf…`, the durations. They
//    may come from the clock thread, under the shared lock the sequencer was built with, so they read no tree: only what is safe
//    to read from another thread.
// With `fadesManual()` there is no clock thread: every call comes from the thread that calls advance().
class SequencerHost
{
public:
    virtual ~SequencerHost() = default;

    // What a step recalls. A step times its recall (StepFade): how a host without the modes plays them is its own business (`fade.seconds`
    // is the step's fade, Follow). These are what the sequencer calls. A host without snapshots or presets leaves them as they are: no
    // index, no duration, nothing recalled.
    //
    // Snapshots: an index for an id (-1: none), the recall of one (by index, or by id when it is found and recalled under one lock: false:
    // not found), and how long the recall takes
    virtual int indexOfSnapshot(quint64) const { return -1; }
    virtual void recallSnapshot(int, const StepFade &) {}
    virtual bool recallSnapshotById(quint64, const StepFade &) { return false; }
    virtual double snapshotDuration(quint64, const StepFade &) const { return 0; }
    // What a recall of that snapshot replaces, for the interface's undo (opaque to the sequencer: given back to the recall recorder).
    // A host without undo leaves it empty
    virtual QJsonObject captureBeforeRecall(quint64) const { return {}; }
    // Presets, the same, with the values the step overrides
    virtual int indexOfPreset(quint64) const { return -1; }
    virtual void recallPreset(int, const StepFade &, const pxs::core::tree::Preset &) {}
    virtual double presetDuration(quint64, const StepFade &, const pxs::core::tree::Preset &) const { return 0; }
    // Every recall on its way at its end now (fades, delayed values), not the timelines
    virtual void finishRecalls() {}

    // Timelines: what a step does to one (`value`: the seek time, or the speed), and how long Play plays it (infinity: frozen)
    virtual void controlAnimation(quint64 id, pxs::core::timeline::Action action, double value, pxs::core::timeline::Loop loop, int repeat) = 0;
    virtual double animationPlayTime(quint64 id) const = 0;
    virtual double animationRemaining(quint64 id) const = 0; // seconds left of what it plays now (0: it is not playing)

    // The show's musical clock: steps counted in beats and quantized
    virtual const BeatClock &beatClock() const = 0;

    // How the application runs: the frames on a thread of their own (else the waits move with advance()); `fadesManual`: the waits
    // move only when the application calls advance(), on its own thread, so that every call to the host comes from there (tests; an
    // application with a clock of its own and nothing thread-safe, as OSCQlock). Else a cue clock of its own calls the host from its
    // thread, under the shared lock
    virtual bool isThreaded() const { return false; }
    virtual bool fadesManual() const { return false; }
    // The pace of the show's time (1: real time; 0: paused): the waits move at it. Read from the cue clock's thread
    virtual double timeScale() const { return 1.0; }
    // A GO releases an emergency stop (Escape); a cue fired is an input that changes what is shown (the application's timings)
    virtual void resumeAfterStop() {}
    virtual void noteCueInput() {}
};

} // namespace pxs
