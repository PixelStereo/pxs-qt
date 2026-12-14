#pragma once
// Sequences: ordered steps, each recalling a snapshot or driving a timeline,
// played by GO / GO BACK — the cue list of a show. Several sequences may execute concurrently;
// the selected sequence determines which one GO / STOP edits, not which running cues survive.
// Sequence steps are saved with the project; runtime playhead positions are not. Owned by the application, it asks its SequencerHost (SequencerHost.h) only, and shares the
// application's lock. NyxMap's, where it was written first; OSCQlock's.
//
// A step waits its pre-wait after its GO, then recalls its snapshot, whose fade is the step's action (its duration:
// the snapshot's longest time) — or acts on its timeline (Play: the time it plays, when it ends, followed as it goes:
// a speed or a loop mode changed meanwhile, by a step or by OSC, is taken into account, and a frozen timeline
// (speed 0) is waited for until it moves on and ends; the other actions take no time). What comes next (as in QLab):
//  - Wait: nothing, the next step waits for GO (button, Space, OSC);
//  - AutoFollow: the next step gets its GO once the action is over, after the post-wait.
// A group holds steps that overlap: they share one GO and the group's own waits, and each has its pre-wait and post-wait
// within the group. The group's action is over with the last of them, post-wait included.
// A sequence can follow a clock: a value of the show in seconds (an audio or video layer's Playhead, a Timecode
// generator's Position: internal, LTC, MTC, ATC). A step with a timecode gets its GO when that clock gets there, as a
// tape plays the show (the application reads the clocks): each step passed on the way, in order; after a jump (a seek, a
// rewind, a loop), only the last step at or before where it landed (it chases). The other steps wait for GO, or follow.
// Tracking (a sequence's mode, on by default): a jump to a step that is not the next one (a step played from the list, OSC,
// GO BACK, the timecode chasing) first plays at once what the steps before it would have left — from the last snapshot
// before it, each preset at its end and each timeline told what to do, in order, as if each had had its GO one after the
// other — then plays the step as usual. A step that starts another sequence is not played again then.
// A snapshot recalled does not stop the ones still running: only the values it holds itself are taken over.
//
// The waits run on a clock thread of their own (the cue clock): a pre-wait or a follow ends on time even while the
// interface is busy (a drag, a project loading, a flood of log lines). A step the clock fires recalls its snapshot
// from there at once; the interface is told afterwards (setRecallRecorder: its undo stack), with the state before.
// A GO from the interface or OSC is played on the Sequencer's own thread, as before (setRecaller).

#include "Anim.h"

#include <pxs/AnnotatedMutex.h>
#include <pxs/SequencerHost.h>
#include <pxs/TimingHistogram.h>

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QRecursiveMutex>
#include <QString>
#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <map>
#include <utility>
#include <vector>

class QThread;
class QTimer;

namespace pxs {

class Sequencer : public QObject
{
    Q_OBJECT
public:
    enum class StepContinue { Wait = 0, AutoFollow = 1 };
    struct Step {
        quint64 snapshot = 0; // its id (0: none yet)
        QString description; // advance notice for the operator
        quint64 timeline = 0; // or a timeline's (an animation's) id, driven by `action`
        pxs::core::timeline::Action action = pxs::core::timeline::Action::Play;
        double seekTime = 0;            // Seek
        pxs::core::timeline::Loop loop = pxs::core::timeline::Loop::Loop; // LoopMode
        int repeat = 0;                 // LoopMode
        double speed = 1;               // Speed
        double fadeOverride = -1; // seconds; negative uses the preset or snapshot default
        StepFade::Mode fadeMode = StepFade::Mode::Follow; // how the content's own times take fadeOverride (StepFade)
        int fadeCurve = -1;       // an easing of the application for every value (-1: each value's own)
        std::map<QString, StepFade::Rule> fadeRules; // what this step says of some values and categories (StepFade::rules)
        quint64 fadeProfile = 0;  // the timing profile it uses: the fade, mode, curve and rules it does not set itself
        bool fadeModeSet = false; // its mode is its own, even Follow
        StepFade fade() const { return {fadeOverride, fadeMode, fadeCurve, fadeRules, fadeProfile, fadeModeSet}; }
        void setFade(const StepFade &f)
        {
            fadeOverride = f.seconds;
            fadeMode = f.mode;
            fadeCurve = f.curve;
            fadeRules = f.rules;
            fadeProfile = f.profile;
            fadeModeSet = f.modeSet;
        }
        double preWait = 0, postWait = 0; // seconds (beats when its sequence counts in beats: Sequence::beats)
        // A step started by a GO waits for the next multiple of this many beats of the show's clock (SequencerHost::beatClock;
        // 1: the beat, 4: the bar), then its pre-wait. 0: no grid. A stopped clock never gets there: no grid then
        double quantize = 0;
        StepContinue next = StepContinue::Wait;
        quint64 runtimeId = 0; // stable across edits; assigned by Sequencer, not serialized
        quint64 preset = 0;
        pxs::core::tree::Preset presetOverrides;
        quint64 sequence = 0; // starts this sequence from its first step; stable identity across edits/save/load
        std::vector<Step> actions; // optional flat group of steps, on this one's GO, each with its own waits inside it
        bool open = true;     // a group: its steps shown in the list (nothing else depends on it)
        // Consecutive steps with the same id are shown as a group played one GO at a time (QLab's Start First And Enter):
        // steps like any other for all that plays them
        quint64 folder = 0;
        double at = -1;       // its timecode on the sequence's clock, in seconds (< 0: none)
    };
    // A step on its way: since its GO, through its pre-wait, its action, and until the next step's GO
    struct Run {
        std::shared_ptr<std::atomic<bool>> valid;
        int step = -1;
        quint64 sequenceId = 0; // stable runtime owner even when sequences are inserted or reordered
        Step target; // what it does (its snapshot, or its timeline and action)
        quint64 snapshot = 0;
        double elapsed = 0; // since its GO
        double preWait = 0, duration = 0, postWait = 0;
        StepContinue next = StepContinue::Wait;
        double fixedDuration = 0; // non-timeline actions in a group, measured from its actual dispatch
        double trackedPost = 0;   // the post-wait of a group's timeline played, after the timeline ends
        std::vector<std::pair<double, Step>> pending; // a group's actions still in their pre-wait, and when (its elapsed) they go
        bool fired = false, continued = false;
        bool trackPending = false, tracking = false; // a Play: its action lasts as long as the timeline does
        std::vector<quint64> callers; // reference ancestry, carried through follows to reject cyclic calls
        // When the next step gets its GO, counted from this one's GO (< 0: never — Wait)
        double continueAt() const
        {
            switch (next) {
            case StepContinue::AutoFollow: return preWait + duration + postWait;
            default: return -1;
            }
        }
        double end() const { return std::max(preWait + duration, continueAt()); }
    };
    // A way to time a recall, kept under a name and shared by the steps that use it: a mode, a time, a curve and rules. A step that
    // uses one says only what it changes
    struct TimingProfile {
        quint64 id = 0;
        QString name;
        StepFade fade;
    };
    struct Sequence {
        QString name;
        bool loop = false; // GO on the last step goes to the first
        // Its steps' pre- and post-waits are in beats, at the tempo of the clock when the step is started (a tempo changed
        // during a wait is taken at the next step)
        bool beats = false;
        bool editMode = false; // suspend external timecode and automatic chaining while editing
        bool tracking = true; // a jump plays first what the steps before it leave
        std::vector<quint64> closedFolders; // those groups of steps folded in the list
        std::vector<Step> steps;
        quint64 clockLayer = 0; // the clock its steps' timecodes are on: a value of the show (a layer's id, 0: the
        QString clockParam;     // composition) in seconds, as "playhead" or "tc/position" (empty: none)
    };

    // What a recall replaced: given with a recall the cue clock made, for the interface's undo (SequencerHost::captureBeforeRecall's)
    using RecallBefore = QJsonObject;
    // How late the steps fired, after their pre-wait or their GO from the step before (seconds): the cue clock's
    // precision, measured. p99 and max over every step fired since the last reset.
    struct CueTiming {
        quint64 fired = 0;
        double last = 0, max = 0, total = 0;
        std::array<quint64, 12> buckets{}; // ≤ 0.5, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512 ms, beyond
        double percentile(double p) const; // upper edge of the bucket (seconds); 0: none yet
    };
    // Clock-thread snapshot work; these separate preparation/undo cost
    // from actual scene application. All durations are milliseconds.
    // A manual GO through the UI recaller is not included.
    struct CueWorkTiming {
        pxs::TimingHistogram capture; // serialize affected layers, composition, interactions for Undo
        pxs::TimingHistogram recall;  // apply the snapshot (source changes, fades, interactions)
        pxs::TimingHistogram total;   // capture + recall, including clock path overhead
    };

    Sequencer(SequencerHost &host, pxs::Annotated<QRecursiveMutex> &mutex, QObject *parent = nullptr);
    ~Sequencer() override;
    bool requestSnapshot(quint64 id, double fadeOverride = -1); // serialized on the cue clock; GUI stays available during source loading
    bool requestSnapshot(quint64 id, const StepFade &fade);
    void shutdownClock(); // the clock thread stopped (the engine, before it goes)

    // The timing profiles, saved with the project. A step's fade as the host is given it: its profile's, then what the step sets
    std::vector<TimingProfile> profiles() const;
    void setProfiles(const std::vector<TimingProfile> &profiles); // as they are: an edit, an undo
    quint64 addProfile(const QString &name, const StepFade &fade); // its id
    StepFade resolvedFade(const Step &step) const;
    StepFade resolvedFade(const StepFade &own) const; // the same for a step's fade (its profile, then what it sets)
    QJsonArray profilesToJson() const;
    void profilesFromJson(const QJsonArray &a);

    int count() const;
    quint64 revision() const { return m_revision.load(); } // definition edits, not clock ticks
    Sequence sequence(int i) const;
    quint64 sequenceId(int index) const;
    int indexOfSequence(quint64 id) const;
    void setSequence(int i, const Sequence &s);
    int add(const Sequence &s, int at = -1);
    void remove(int i);
    int current() const;           // -1: none
    void setCurrent(int i);        // select only; other sequences' pre-waits / follows keep running
    // Project-specific automatic GO when the project opens; -1 disables it.
    // Index tracks sequence insertions/deletions and survives renaming.
    int startupSequence() const;
    void setStartupSequence(int i);
    // Its step (0 = first) and whether it is played (GO) or only made the one GO plays next (standing by)
    int startupStep() const;
    void setStartupStep(int step);
    bool startupGo() const;
    void setStartupGo(bool go);
    void playStartup(); // the project just opened: its startup sequence selected, its step played or standing by
    int position() const;          // step last played in the current sequence (-1: none yet)
    void setPosition(int step);    // without recalling (the interface recalls, undoable)
    int next() const;              // the step GO plays (-1: none — the end, without loop)
    int previous() const;          // the step GO BACK plays (-1: none)
    // GO / a given step: its pre-wait, then its snapshot, then what follows (chain = false: at once, and nothing
    // follows). GO BACK: the previous step at once, the waits still running are stopped.
    bool go();
    bool back();
    // The next / the previous step at once, straight to its state: no pre-wait, nothing following it, and the fade of its
    // snapshot or preset (with its values' own times and delays) over as it is recalled
    bool goWithoutTiming();
    bool backWithoutTiming();
    bool goTo(int step, bool chain = true);
    void stop();                   // cancel pending waits in the selected sequence only
    void stopAll();                // cancel every sequence's pending waits and follows (background ones too)
    bool anyActive() const;        // a sequence, selected or not, has a step on its way (Stop all is enabled)
    // A given sequence (0 = first), whatever is selected: OSC /sequence/<n>/go, back, step, stop
    bool goSequence(int index);
    bool backSequence(int index);
    bool goToStepOf(int index, int step);
    // A step of a sequence made the one GO plays next: the step played and the show are left as they are. Its GO is then
    // a jump (with tracking, the steps before it are played at once first); any GO or jump drops it
    bool loadAsNext(int index, int step);
    void stopSequence(int index);
    bool goById(quint64 id);
    bool backById(quint64 id);
    bool selectById(quint64 id);
    bool stopById(quint64 id);
    bool cueById(quint64 sequence, quint64 cue);
    double stepElapsed(int index) const; // wall seconds since the selected step received GO
    int positionOf(int index) const; // its playhead (-1: before the first step)
    std::vector<Run> runs() const; // the steps of the selected sequence on their way
    bool running() const; // waits/follows pending in the selected sequence (Stop is enabled)
    bool active(int sequenceIndex) const; // any active pre-wait, cue action or follow (UI activity indicator)
    void advance(double dt);       // moves the waits on (a timer does, except when SequencerHost::fadesManual)
    // The snapshot (or preset) a step recalls goes through this (the interface: its undo stack), with the whole of the step's timing;
    // SequencerHost's recall by default
    void setRecaller(std::function<void(int snapshotIndex, const StepFade &fade)> f);
    void setPresetRecaller(std::function<void(int presetIndex, const StepFade &fade)> f);
    // A recall the cue clock made (its thread, on time): told afterwards on the Sequencer's thread, with the state it
    // replaced. None: the recall is made all the same, without undo
    void setRecallRecorder(std::function<void(int snapshotIndex, const RecallBefore &before)> f);
    CueTiming cueTiming() const;
    CueWorkTiming cueWorkTiming() const;
    void resetCueTiming(); // resets lateness and execution histograms together
    bool clockRunning() const; // the cue clock is ticking (waits on their way)
    // A step's action: its snapshot's, or the time its timeline will play (Play on a timeline that ends; else 0;
    // infinity: its timeline is frozen, speed 0, and plays on when its speed is raised)
    double stepDuration(const Step &st, double unit = 1) const; // unit: the seconds of a group's waits (of a beat, in beats)

    // The project's: saved, loaded, cleared (the caller emits changed / positionChanged once it is all in)
    static QJsonObject stepToJson(const Step &step);
    static Step stepFromJson(const QJsonObject &json);
    QJsonArray toJson() const;
    // Replaces the sequences. Like clear(), it drops the timing profiles too: read them (profilesFromJson) after the sequences, not before
    void fromJson(const QJsonArray &a, int current);
    void clear();

signals:
    void changed();         // their contents
    void positionChanged(); // current sequence or step

private slots:
    void deliverRecalls();

private:
    std::shared_ptr<std::atomic<bool>> commandTokenLocked(quint64 owner);
    bool relativeGo(quint64 owner, bool back, std::shared_ptr<std::atomic<bool>> valid = {});
    int sequenceIndexLocked(quint64 id) const; // under m_mutex; stable identity for queued GO
    bool goCut(int step); // a step at once, with its fade and every delay over (goWithoutTiming, backWithoutTiming)
    bool goToSequence(quint64 id, int step, bool chain, std::shared_ptr<std::atomic<bool>> valid = {}, quint64 cue = 0);
    int nextOfLocked(int index) const;     // under m_mutex
    int previousOfLocked(int index) const; // under m_mutex
    void stopSequenceLocked(int index);    // under m_mutex
    void startTimer();
    void runClock(); // clock thread
    void tick();     // clock thread
    void fireSnapshot(quint64 snapshotId, const StepFade &fade, bool viaInterface); // by its id: on the cue clock, an index may change meanwhile
    void applyStep(const Step &st, bool viaInterface);
    void onOwner(std::function<void()> effect);
    void playAtOnce(const std::vector<Step> &steps); // tracking: steps played to their end now, in order
    void noteFired(double late); // lock held

    SequencerHost &m_engine;
    pxs::Annotated<QRecursiveMutex> &m_mutex;
    // Dispatch -> engine lock, never the reverse. STOP invalidates queued work
    // then drains an already executing recall without holding the engine lock. Recursive for
    // a synchronous recaller that invokes STOP on its own thread.
    pxs::Annotated<QRecursiveMutex> m_dispatchMutex;
    std::vector<Sequence> m_sequences;
    std::vector<TimingProfile> m_profiles;
    quint64 m_nextProfileId = 1;
    int m_current = -1; // UI selection only, never the owner of all active runs
    std::vector<int> m_positions; // playhead per sequence (not persisted)
    std::map<quint64, quint64> m_loadedNext; // sequence id → the step GO plays next (Load as Next), by its runtime id
    int loadedNextLocked(int index) const;   // under m_mutex; -1: none
    std::vector<quint64> m_sequenceIds; // runtime identity, aligned with m_sequences
    quint64 m_nextSequenceId = 1;
    quint64 m_nextStepId = 1;
    std::atomic<quint64> m_revision{0};
    std::map<quint64, std::shared_ptr<std::atomic<bool>>> m_commandTokens;
    int m_startupSequence = -1; // none by default; adjusted on insert/remove
    int m_startupStep = 0;      // clamped to the sequence's steps when it is played
    bool m_startupGo = true;
    std::map<quint64, qint64> m_stepStartedNs;
    struct RecordedRecall { quint64 snapshot = 0, generation = 0; RecallBefore before; };
    struct PendingSnapshot { quint64 id; StepFade fade; std::shared_ptr<std::atomic<bool>> valid; };
    std::vector<PendingSnapshot> m_pendingSnapshots;
    std::vector<RecordedRecall> m_recordedRecalls;
    quint64 m_generation = 0;
    std::vector<Run> m_runs; // all active sequences; each run owns a stable sequenceId
    std::function<void(int, const StepFade &)> m_recaller;               // under m_mutex
    std::function<void(int, const StepFade &)> m_presetRecaller;
    std::function<void(int, const RecallBefore &)> m_recorder;   // under m_mutex
    std::unique_ptr<QThread> m_clockThread;
    QObject *m_clockContext = nullptr; // lives in m_clockThread
    QTimer *m_timer = nullptr;         // clock thread
    QElapsedTimer m_clock;             // clock thread
    std::atomic<bool> m_ticking{false};
    CueTiming m_timing;                // under m_mutex
    CueWorkTiming m_workTiming;         // under m_mutex
};

} // namespace pxs
