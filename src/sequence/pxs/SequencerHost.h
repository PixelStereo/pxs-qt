#pragma once
// What the sequencer (Sequencer.h) asks of the application that holds the show: the snapshots and presets a step recalls, the timelines
// it drives, the musical clock, and how the application runs (threaded, fades moved by hand in tests). An application gives one object
// that answers (NyxMap's Engine does); the sequencer never reaches the rest of the application. One without snapshots or presets leaves
// those answers as they are: no index, no duration, nothing recalled.
#include "Anim.h"
#include <pxs/BeatClock.h>
#include <pxs/core/tree/preset.h>

#include <QJsonObject>
#include <QtGlobal>

// How a step times the snapshot or preset it recalls (Sequencer::Step::fade()). The content keeps its own times; the step says
// how long the recall takes and how those times follow:
//  - Follow: the values with a time of their own keep it, the others take `seconds` (a step's fade until now);
//  - Scale: every stored time and delay stretched together, so that the longest stored one ends at `seconds`;
//  - Uniform: every value over `seconds`, without delay.
// A cut (a time of 0) stays a cut. `seconds` < 0: the content's own fade (Scale and Uniform then change nothing).
// `curve`: an easing of the application for every value (-1: each value's own).
struct StepFade {
    enum class Mode { Follow = 0, Scale = 1, Uniform = 2 };
    double seconds = -1;
    Mode mode = Mode::Follow;
    int curve = -1;
    bool isDefault() const { return seconds < 0 && mode == Mode::Follow && curve < 0; }
    bool operator==(const StepFade &o) const { return seconds == o.seconds && mode == o.mode && curve == o.curve; }
    bool operator!=(const StepFade &o) const { return !(*this == o); }
};

class SequencerHost
{
public:
    virtual ~SequencerHost() = default;

    // A step's recall, timed by the step (StepFade). The sequencer calls only these; by default they are the recalls below with
    // the step's seconds, as an application that does not know the modes plays them (Follow)
    virtual void recallSnapshotTimed(int index, const StepFade &fade) { recallSnapshot(index, fade.seconds); }
    virtual bool recallSnapshotByIdTimed(quint64 id, const StepFade &fade) { return recallSnapshotById(id, fade.seconds); }
    virtual double snapshotDurationTimed(quint64 id, const StepFade &fade) const { return snapshotDuration(id, fade.seconds); }
    virtual void recallPresetTimed(int index, const StepFade &fade, const pxs::core::tree::Preset &overrides)
    {
        recallPreset(index, fade.seconds, overrides);
    }
    virtual double presetDurationTimed(quint64 id, const StepFade &fade, const pxs::core::tree::Preset &overrides) const
    {
        return presetDuration(id, fade.seconds, overrides);
    }

    // Snapshots: an index for an id (-1: none), its recall (with its fade, or `fadeOverride` seconds when >= 0), how long it takes
    virtual int indexOfSnapshot(quint64) const { return -1; }
    virtual void recallSnapshot(int, double) {}
    virtual bool recallSnapshotById(quint64, double) { return false; } // found and recalled under one lock
    virtual double snapshotDuration(quint64, double) const { return 0; }
    // What a recall of that snapshot replaces, for the interface's undo (opaque to the sequencer: given back to the recall recorder)
    virtual QJsonObject captureBeforeRecall(quint64) const { return {}; }
    // Presets, the same
    virtual int indexOfPreset(quint64) const { return -1; }
    virtual void recallPreset(int, double) {}
    virtual double presetDuration(quint64, double) const { return 0; }
    virtual void recallPreset(int index, double fade, const pxs::core::tree::Preset &) { recallPreset(index, fade); }
    virtual double presetDuration(quint64 id, double fade, const pxs::core::tree::Preset &) const { return presetDuration(id, fade); }
    // Every recall on its way at its end now (fades, delayed values), not the timelines
    virtual void finishRecalls() {}

    // Timelines: what a step does to one (`value`: the seek time, or the speed), and how long Play plays it (infinity: frozen)
    virtual void controlAnimation(quint64 id, AnimAction action, double value, AnimLoop loop, int repeat) = 0;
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
