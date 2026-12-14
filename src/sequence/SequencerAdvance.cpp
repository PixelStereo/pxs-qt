// Sequences: how the steps move on with time (advance), what a step lasts, and the recalls a sequence asked for.
#include "pxs/Sequencer.h"
#include "SequencerInternal.h"

#include <iterator>
#include <limits>

#include <QJsonArray>
#include <QThread>
#include <cmath>
#include <QTimer>

namespace pxs {

// Each step on its way moves on by dt: its snapshot once its pre-wait is over, the next step's GO when its
// continuation says so (the time beyond it carried over, so that chained waits do not drift). A step is
// forgotten once its action is over and nothing more comes from it.
static bool tracksTimeline(const Sequencer::Step &step)
{
    if (step.actions.empty())
        return step.timeline && step.action == pxs::core::timeline::Action::Play;
    return std::any_of(step.actions.begin(), step.actions.end(), tracksTimeline);
}
static double timelineRemaining(SequencerHost &engine, const Sequencer::Step &step)
{
    if (step.actions.empty())
        return tracksTimeline(step) ? engine.animationRemaining(step.timeline) : 0;
    double remaining = 0;
    for (const auto &action : step.actions)
        remaining = std::max(remaining, timelineRemaining(engine, action));
    return remaining;
}
// What a group's timelines played wait after they end: their post-wait
static double trackedPostWait(const Sequencer::Step &step)
{
    double post = 0;
    for (const auto &action : step.actions)
        if (tracksTimeline(action)) post = std::max(post, action.postWait);
    return post;
}
static double fixedDuration(Sequencer &seq, const Sequencer::Step &step)
{
    if (step.actions.empty())
        return tracksTimeline(step) ? 0 : seq.stepDuration(step);
    double duration = 0;
    for (const auto &action : step.actions)
        duration = std::max(duration, action.preWait + fixedDuration(seq, action) + action.postWait);
    return duration;
}
void Sequencer::advance(double dt)
{
    dt = std::max(0.0, dt);
    bool moved = false;
    for (int round = 0; round < 256; ++round) { // steps without any wait follow each other in the same call
        std::vector<Run> fire;
        std::vector<Run> started;
        {
            QMutexLocker lk(&m_mutex);
            for (Run &r : m_runs) {
                // Active runs refer to stable identities rather than the UI selection.
                const int index = sequenceIndexLocked(r.sequenceId);
                if (index < 0) continue; // deleted during an earlier recall
                const Sequence &s = m_sequences[size_t(index)];
                const int n = int(s.steps.size());
                r.elapsed += dt;
                if (!r.fired && r.elapsed >= r.preWait) {
                    r.fired = true;
                    noteFired(r.elapsed - r.preWait); // how late the clock let it fire
                    if (r.target.preset) r.duration = stepDuration(r.target) + r.elapsed - r.preWait;
                    if (r.target.timeline) {
                        r.duration = stepDuration(r.target); // where the timeline is now
                        // A late Play starts now, not at the missed pre-wait deadline.
                        // Keep its full remaining duration before AutoFollow can run.
                        if (r.target.action == pxs::core::timeline::Action::Play) r.duration += r.elapsed - r.preWait;
                    }
                    if (!r.target.actions.empty()) {
                        const double late = r.elapsed - r.preWait;
                        r.duration = stepDuration(r.target) + late;
                        r.fixedDuration = fixedDuration(*this, r.target) + late;
                        r.trackedPost = trackedPostWait(r.target);
                    }
                    r.trackPending = tracksTimeline(r.target);
                    // A group: its actions without a pre-wait now, the others when theirs is over
                    Run now = r;
                    now.target.actions.clear();
                    for (const Step &action : r.target.actions) {
                        if (action.preWait > 0) r.pending.emplace_back(r.preWait + action.preWait, action);
                        else now.target.actions.push_back(action);
                    }
                    if (r.target.actions.empty() || !now.target.actions.empty()) fire.push_back(now);
                } else if (r.tracking && r.pending.empty()) {
                    // Track the animation's real remaining time while it runs, including speed and loop edits.
                    // Freeze the action's duration when playback ends. Otherwise elapsed + 0 is recomputed
                    // on every tick, so AutoFollow's post-wait deadline moves forever.
                    const double remaining = timelineRemaining(m_engine, r.target);
                    if (remaining <= 0.0) {
                        r.duration = std::max(r.fixedDuration, r.elapsed - r.preWait + r.trackedPost);
                        r.tracking = false;
                    } else {
                        r.duration = std::max(r.fixedDuration, std::max(0.0, r.elapsed - r.preWait) + remaining + r.trackedPost);
                    }
                }
                if (!r.pending.empty()) { // a group's actions whose pre-wait is over
                    Run due = r;
                    due.target.actions.clear();
                    for (auto it = r.pending.begin(); it != r.pending.end();) {
                        if (r.elapsed >= it->first) {
                            due.target.actions.push_back(it->second);
                            it = r.pending.erase(it);
                        } else {
                            ++it;
                        }
                    }
                    if (!due.target.actions.empty()) fire.push_back(due);
                }
                const double at = r.continueAt();
                if (!r.fired || !r.pending.empty() || r.continued || at < 0 || r.elapsed < at) continue;
                r.continued = true;
                const int k = r.step + 1 < n ? r.step + 1 : s.loop ? 0 : -1;
                if (k < 0) continue;
                const Step &st = s.steps[size_t(k)];
                Run x = runOf(st, k, true, r.sequenceId, m_engine.beatClock(), s);
                x.valid = r.valid;
                x.callers = r.callers;
                x.elapsed = r.elapsed - at;
                x.duration = stepDuration(st);
                started.push_back(x);
            }
            m_runs.erase(std::remove_if(m_runs.begin(), m_runs.end(),
                                        [](const Run &r) {
                                            return r.fired && r.pending.empty() && (r.next == StepContinue::Wait || r.continued) &&
                                                   r.elapsed >= r.preWait + r.duration;
                                        }),
                         m_runs.end());
        }
        // The snapshots and timelines, in the order of their GO (outside the lock: a recall loads, and may go
        // through the interface's undo stack)
        if (!fire.empty()) onOwner([this] { m_engine.noteCueInput(); });
        bool called = false;
        std::vector<Run> dispatches;
        for (const auto &run : fire) {
            if (run.target.actions.empty())
                dispatches.push_back(run);
            else
                for (const auto &target : run.target.actions) {
                    auto action = run;
                    action.target = target;
                    action.target.runtimeId = run.target.runtimeId;
                    dispatches.push_back(std::move(action));
                }
        }
        for (const Run &action : dispatches) {
            QMutexLocker dispatch(&m_dispatchMutex);
            if (!action.valid->load()) continue;
            {
                QMutexLocker lk(&m_mutex);
                const int index = sequenceIndexLocked(action.sequenceId);
                if (index < 0) continue;
                const auto &steps = m_sequences[size_t(index)].steps;
                if (std::none_of(steps.begin(), steps.end(), [&](const Step &s) {
                    return s.runtimeId == action.target.runtimeId;
                })) continue;
            }
            const Step &st = action.target;
            if (st.sequence) {
                QMutexLocker lk(&m_mutex);
                const int sequence = sequenceIndexLocked(st.sequence);
                if (st.sequence == action.sequenceId || action.callers.size() >= 256 ||
                    std::find(action.callers.begin(), action.callers.end(), st.sequence) != action.callers.end() ||
                    sequence < 0 || m_sequences[size_t(sequence)].steps.empty()) continue;
                const auto target = m_sequences[size_t(sequence)].steps.front();
                const quint64 owner = st.sequence;
                stopSequenceLocked(sequence); // Play sequence starts fresh, without an earlier pending follow
                auto editing = [&](quint64 id) {
                    const int i = sequenceIndexLocked(id);
                    return i >= 0 && m_sequences[size_t(i)].editMode;
                };
                const bool audition = editing(action.sequenceId) || editing(owner) ||
                                      std::any_of(action.callers.begin(), action.callers.end(), editing);
                Run child = runOf(target, 0, !audition, owner, m_engine.beatClock(), m_sequences[size_t(sequence)]);
                child.valid = commandTokenLocked(owner);
                child.duration = stepDuration(target);
                child.callers = action.callers;
                child.callers.push_back(action.sequenceId);
                m_runs.push_back(child);
                m_positions[size_t(sequence)] = 0;
                m_stepStartedNs[owner] = pxs::TimingHistogram::nowNs();
                called = moved = true;
                continue;
            }
            // What the step does to the show reaches the host on the thread that owns it: this one when the dispatch is there (a GO, a
            // test), else the sequencer's own, in order (a pxs::core::tree::Tree aborts when used from another thread). The step may be
            // stopped meanwhile: it is checked again where it runs
            const bool viaInterface = QThread::currentThread() == thread();
            onOwner([this, action, viaInterface] {
                QMutexLocker owned(&m_dispatchMutex);
                if (action.valid->load()) applyStep(action.target, viaInterface);
            });
        }
        {
            QMutexLocker lk(&m_mutex); // the Plays are issued: their steps follow the timelines from now on
            for (Run &r : m_runs)
                if (r.trackPending) r.trackPending = false, r.tracking = true;
        }
        if (started.empty() && !called) break;
        {
            QMutexLocker lk(&m_mutex);
            for (Run &x : started) {
                if (!x.valid->load()) continue;
                const int index = sequenceIndexLocked(x.sequenceId);
                if (index < 0) continue; // sequence removed while an action fired
                const auto &steps = m_sequences[size_t(index)].steps;
                const auto found = std::find_if(steps.begin(), steps.end(), [&](const Step &s) {
                    return s.runtimeId == x.target.runtimeId;
                });
                if (found == steps.end()) continue;
                x.step = int(found - steps.begin());
                m_runs.push_back(x);
                m_positions[size_t(index)] = x.step;
                m_stepStartedNs[x.sequenceId] = pxs::TimingHistogram::nowNs() - qint64(x.elapsed / std::max(1e-9, m_engine.timeScale()) * 1e9);
                moved = true;
            }
        }
        dt = 0; // the next round: only what the new steps carry over
    }
    if (moved) emit positionChanged();
}

double Sequencer::stepDuration(const Step &st, double unit) const
{
    if (!st.actions.empty()) {
        double duration = 0;
        for (const auto &action : st.actions)
            duration = std::max(duration, (action.preWait + action.postWait) * unit + stepDuration(action));
        return duration;
    }
    if (st.sequence) return 0; // starts an independent sequence, which owns its waits and follows
    if (st.preset) return m_engine.presetDuration(st.preset, resolvedFade(st), st.presetOverrides);
    if (!st.timeline) return m_engine.snapshotDuration(st.snapshot, resolvedFade(st));
    return st.action == pxs::core::timeline::Action::Play ? m_engine.animationPlayTime(st.timeline) : 0;
}

bool Sequencer::requestSnapshot(quint64 id, double fadeOverride)
{
    StepFade fade;
    fade.seconds = fadeOverride;
    return requestSnapshot(id, fade);
}

bool Sequencer::requestSnapshot(quint64 id, const StepFade &fade)
{
    if (m_engine.indexOfSnapshot(id) < 0 || !m_engine.isThreaded() || m_engine.fadesManual()) return false;
    { QMutexLocker lock(&m_mutex); m_pendingSnapshots.push_back({id, fade, commandTokenLocked(0)}); }
    startTimer();
    return true;
}

void Sequencer::deliverRecalls()
{
    std::vector<RecordedRecall> completed;
    std::function<void(int, const RecallBefore &)> recorder;
    quint64 generation;
    { QMutexLocker lock(&m_mutex); completed.swap(m_recordedRecalls); recorder = m_recorder; generation = m_generation; }
    if (!recorder) return;
    for (const auto &record : completed) {
        if (record.generation != generation) continue;
        const int index = m_engine.indexOfSnapshot(record.snapshot);
        if (index >= 0) recorder(index, record.before);
    }
}

} // namespace pxs
