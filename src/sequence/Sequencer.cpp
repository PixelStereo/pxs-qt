// Sequences: ordered steps recalling snapshots, played with GO / GO BACK (the cue list of a show).
#include "pxs/Sequencer.h"
#include "SequencerInternal.h"

#include <iterator>
#include <limits>

#include <QJsonArray>
#include <QThread>
#include <cmath>
#include <QTimer>

namespace pxs {

// A named slot avoids publishing a newly allocated functor through an
// uninstrumented Qt event queue on every GO. The callback is constructed before
// QThread::start, whose thread creation establishes its publication ordering.
class CueClockContext : public QObject
{
    Q_OBJECT
public:
    explicit CueClockContext(std::function<void()> wake) : m_wake(std::move(wake)) {}
public slots:
    void wake() { m_wake(); }
private:
    std::function<void()> m_wake;
};

Sequencer::Sequencer(SequencerHost &host, pxs::Annotated<QRecursiveMutex> &mutex, QObject *parent) : QObject(parent), m_engine(host), m_mutex(mutex)
{
    connect(this, &Sequencer::changed, this, [this] { ++m_revision; }, Qt::DirectConnection);
}

Sequencer::~Sequencer() { shutdownClock(); }

void Sequencer::shutdownClock()
{
    if (!m_clockThread) return;
    m_clockThread->quit();
    m_clockThread->wait();
    pxs::tsanAcquire(this); // QThread::wait uses Qt futexes, invisible to TSan.
    m_clockContext = nullptr;
    m_timer = nullptr;
    m_clockThread.reset();
    m_ticking = false;
}

void Sequencer::setRecaller(std::function<void(int, const StepFade &)> f)
{
    QMutexLocker lk(&m_mutex);
    m_recaller = std::move(f);
}

void Sequencer::setPresetRecaller(std::function<void(int, const StepFade &)> f)
{
    QMutexLocker lk(&m_mutex);
    m_presetRecaller = std::move(f);
}

void Sequencer::setRecallRecorder(std::function<void(int, const RecallBefore &)> f)
{
    QMutexLocker lk(&m_mutex);
    m_recorder = std::move(f);
}

double Sequencer::CueTiming::percentile(double p) const
{
    if (!fired) return 0;
    static constexpr double edges[] = {0.0005, 0.001, 0.002, 0.004, 0.008, 0.016, 0.032, 0.064, 0.128, 0.256, 0.512};
    const double want = std::ceil(p * double(fired));
    quint64 seen = 0;
    for (size_t k = 0; k < buckets.size(); ++k) {
        seen += buckets[k];
        if (double(seen) >= want) return k < std::size(edges) ? std::min(edges[k], max) : max;
    }
    return max;
}

void Sequencer::noteFired(double late)
{
    late = std::max(0.0, late);
    static constexpr double edges[] = {0.0005, 0.001, 0.002, 0.004, 0.008, 0.016, 0.032, 0.064, 0.128, 0.256, 0.512};
    size_t k = 0;
    while (k < std::size(edges) && late > edges[k]) ++k;
    ++m_timing.buckets[k];
    ++m_timing.fired;
    m_timing.last = late;
    m_timing.total += late;
    m_timing.max = std::max(m_timing.max, late);
}

Sequencer::CueTiming Sequencer::cueTiming() const
{
    QMutexLocker lk(&m_mutex);
    return m_timing;
}

Sequencer::CueWorkTiming Sequencer::cueWorkTiming() const
{
    QMutexLocker lk(&m_mutex);
    return m_workTiming;
}

void Sequencer::resetCueTiming()
{
    QMutexLocker lk(&m_mutex);
    m_timing = CueTiming();
    m_workTiming = CueWorkTiming();
}

bool Sequencer::clockRunning() const { return m_ticking.load(); }

int Sequencer::count() const
{
    QMutexLocker lk(&m_mutex);
    return int(m_sequences.size());
}

Sequencer::Sequence Sequencer::sequence(int i) const
{
    QMutexLocker lk(&m_mutex);
    return i >= 0 && i < int(m_sequences.size()) ? m_sequences[size_t(i)] : Sequence();
}

quint64 Sequencer::sequenceId(int index) const
{
    QMutexLocker lk(&m_mutex);
    return index >= 0 && index < int(m_sequenceIds.size()) ? m_sequenceIds[size_t(index)] : 0;
}

int Sequencer::indexOfSequence(quint64 id) const
{
    QMutexLocker lk(&m_mutex);
    return sequenceIndexLocked(id);
}

void Sequencer::setSequence(int i, const Sequence &s)
{
    {
        QMutexLocker lk(&m_mutex);
        if (i < 0 || i >= int(m_sequences.size())) return;
        const auto &old = m_sequences[size_t(i)].steps;
        const int position = m_positions[size_t(i)];
        const quint64 played = position >= 0 && position < int(old.size()) ? old[size_t(position)].runtimeId : 0;
        // The startup step follows its step when steps are inserted, removed or moved before it
        const quint64 startup = i == m_startupSequence && m_startupStep < int(old.size()) ? old[size_t(m_startupStep)].runtimeId : 0;
        if (s.editMode && !m_sequences[size_t(i)].editMode)
            stopSequenceLocked(i);
        m_sequences[size_t(i)] = s;
        auto &steps = m_sequences[size_t(i)].steps;
        QSet<quint64> seen;
        for (size_t other = 0; other < m_sequences.size(); ++other) if (int(other) != i)
            for (const auto &step : m_sequences[other].steps) seen.insert(step.runtimeId);
        for (Step &step : steps) {
            if (!step.runtimeId || seen.contains(step.runtimeId)) step.runtimeId = m_nextStepId++;
            seen.insert(step.runtimeId);
        }
        auto indexOf = [&](quint64 id) {
            for (size_t k = 0; k < steps.size(); ++k) if (steps[k].runtimeId == id) return int(k);
            return -1;
        };
        if (played) m_positions[size_t(i)] = indexOf(played);
        if (startup) m_startupStep = std::max(0, indexOf(startup)); // its step deleted: the first
        if (m_positions[size_t(i)] >= int(s.steps.size())) m_positions[size_t(i)] = int(s.steps.size()) - 1;
        const quint64 owner = m_sequenceIds[size_t(i)];
        m_runs.erase(std::remove_if(m_runs.begin(), m_runs.end(), [&](const Run &r) {
            return r.sequenceId == owner && indexOf(r.target.runtimeId) < 0;
        }), m_runs.end());
        for (Run &r : m_runs) if (r.sequenceId == owner) r.step = indexOf(r.target.runtimeId);
    }
    emit changed();
}

int Sequencer::add(const Sequence &s, int at)
{
    {
        QMutexLocker lk(&m_mutex);
        if (at < 0 || at > int(m_sequences.size())) at = int(m_sequences.size());
        m_sequences.insert(m_sequences.begin() + at, s);
        for (Step &step : m_sequences[size_t(at)].steps) step.runtimeId = m_nextStepId++;
        m_sequenceIds.insert(m_sequenceIds.begin() + at, m_nextSequenceId++);
        m_positions.insert(m_positions.begin() + at, -1);
        if (m_startupSequence >= at) ++m_startupSequence;
        if (m_current >= at) ++m_current;
        if (m_current < 0) m_current = at;
    }
    emit changed();
    emit positionChanged();
    return at;
}

void Sequencer::remove(int i)
{
    {
        QMutexLocker lk(&m_mutex);
        if (i < 0 || i >= int(m_sequences.size())) return;
        const quint64 owner = m_sequenceIds[size_t(i)];
        if (auto it = m_commandTokens.find(owner); it != m_commandTokens.end()) {
            *it->second = false;
            m_commandTokens.erase(it);
        }
        m_stepStartedNs.erase(owner);
        m_runs.erase(std::remove_if(m_runs.begin(), m_runs.end(),
            [owner](const Run &r) { return r.sequenceId == owner; }), m_runs.end());
        m_sequences.erase(m_sequences.begin() + i);
        m_positions.erase(m_positions.begin() + i);
        m_sequenceIds.erase(m_sequenceIds.begin() + i);
        if (m_startupSequence == i) {
            m_startupSequence = -1;
            m_startupStep = 0;
        } else if (m_startupSequence > i) --m_startupSequence;
        if (m_current == i) {
            m_current = m_sequences.empty() ? -1 : std::min(i, int(m_sequences.size()) - 1);
        } else if (m_current > i) {
            --m_current;
        }
    }
    emit changed();
    emit positionChanged();
}

int Sequencer::current() const
{
    QMutexLocker lk(&m_mutex);
    return m_current;
}

void Sequencer::setCurrent(int i)
{
    {
        QMutexLocker lk(&m_mutex);
        if (i < -1 || i >= int(m_sequences.size()) || i == m_current) return;
        m_current = i; // UI selection never interrupts background cues
    }
    emit positionChanged();
}

int Sequencer::startupSequence() const
{
    QMutexLocker lk(&m_mutex);
    return m_startupSequence;
}

void Sequencer::setStartupSequence(int i)
{
    {
        QMutexLocker lk(&m_mutex);
        if (i < -1 || i >= int(m_sequences.size()) || m_startupSequence == i) return;
        m_startupSequence = i;
    }
    emit changed();
}

int Sequencer::startupStep() const
{
    QMutexLocker lk(&m_mutex);
    return m_startupStep;
}

void Sequencer::setStartupStep(int step)
{
    {
        QMutexLocker lk(&m_mutex);
        step = std::max(0, step);
        if (m_startupStep == step) return;
        m_startupStep = step;
    }
    emit changed();
}

bool Sequencer::startupGo() const
{
    QMutexLocker lk(&m_mutex);
    return m_startupGo;
}

void Sequencer::setStartupGo(bool go)
{
    {
        QMutexLocker lk(&m_mutex);
        if (m_startupGo == go) return;
        m_startupGo = go;
    }
    emit changed();
}

void Sequencer::playStartup()
{
    int sequence = -1, step = 0;
    bool play = true;
    {
        QMutexLocker lk(&m_mutex);
        if (m_startupSequence < 0 || m_startupSequence >= int(m_sequences.size())) return;
        const int n = int(m_sequences[size_t(m_startupSequence)].steps.size());
        if (n == 0) return;
        sequence = m_startupSequence;
        step = std::clamp(m_startupStep, 0, n - 1); // its steps may have changed since it was chosen
        play = m_startupGo;
    }
    setCurrent(sequence);
    if (play) goTo(step);
    else setPosition(step - 1); // GO plays it
}

int Sequencer::position() const
{
    QMutexLocker lk(&m_mutex);
    return m_current >= 0 ? m_positions[size_t(m_current)] : -1;
}

void Sequencer::setPosition(int step)
{
    {
        QMutexLocker lk(&m_mutex);
        if (m_current < 0) return;
        const int n = int(m_sequences[size_t(m_current)].steps.size());
        m_positions[size_t(m_current)] = std::clamp(step, -1, n - 1);
    }
    emit positionChanged();
}

int Sequencer::next() const
{
    QMutexLocker lk(&m_mutex);
    const int loaded = loadedNextLocked(m_current);
    return loaded >= 0 ? loaded : nextOfLocked(m_current);
}

int Sequencer::previous() const
{
    QMutexLocker lk(&m_mutex);
    return previousOfLocked(m_current);
}

// The step GO plays in sequence `index` (-1: none), from its own playhead
int Sequencer::nextOfLocked(int index) const
{
    if (index < 0 || index >= int(m_sequences.size())) return -1;
    const Sequence &s = m_sequences[size_t(index)];
    const int n = int(s.steps.size());
    if (n == 0) return -1;
    const int at = m_positions[size_t(index)];
    if (at + 1 < n) return at + 1;
    return s.loop ? 0 : -1;
}

int Sequencer::previousOfLocked(int index) const
{
    if (index < 0 || index >= int(m_sequences.size())) return -1;
    const Sequence &s = m_sequences[size_t(index)];
    const int n = int(s.steps.size());
    const int at = m_positions[size_t(index)];
    if (n == 0 || at < 0) return -1;
    if (at > 0) return at - 1;
    return s.loop ? n - 1 : -1;
}

double Sequencer::stepElapsed(int index) const
{
    QMutexLocker lock(&m_mutex);
    if (index < 0 || index >= int(m_sequenceIds.size())) return 0;
    const auto found = m_stepStartedNs.find(m_sequenceIds[size_t(index)]);
    return found == m_stepStartedNs.end() ? 0 : std::max(0.0, (pxs::TimingHistogram::nowNs() - found->second) * 1e-9);
}

int Sequencer::positionOf(int index) const
{
    QMutexLocker lk(&m_mutex);
    return index >= 0 && index < int(m_positions.size()) ? m_positions[size_t(index)] : -1;
}

// ---------------------------------------------------------------------------
// Playing: pre-wait, action, post-wait, and what follows

int Sequencer::sequenceIndexLocked(quint64 id) const
{
    const auto found = std::find(m_sequenceIds.begin(), m_sequenceIds.end(), id);
    return found == m_sequenceIds.end() ? -1 : int(found - m_sequenceIds.begin());
}

bool Sequencer::goTo(int step, bool chain)
{
    quint64 owner = 0;
    {
        QMutexLocker lk(&m_mutex);
        if (m_current < 0) return false;
        owner = m_sequenceIds[size_t(m_current)];
    }
    return goToSequence(owner, step, chain);
}

bool Sequencer::goToSequence(quint64 owner, int step, bool chain, std::shared_ptr<std::atomic<bool>> expected, quint64 cue)
{
    auto resolve = [cue](const Sequence &s, int index) {
        if (!cue) return index;
        for (size_t k = 0; k < s.steps.size(); ++k) if (s.steps[k].runtimeId == cue) return int(k);
        return -1;
    };
    if (QThread::currentThread() != thread()) {
        // Bind delayed OSC commands to their original sequence, even if selection changes.
        bool ok = false;
        quint64 stepId = 0;
        std::shared_ptr<std::atomic<bool>> valid;
        {
            QMutexLocker lk(&m_mutex);
            const int index = sequenceIndexLocked(owner);
            if (index >= 0) step = resolve(m_sequences[size_t(index)], step);
            ok = index >= 0 && step >= 0 && step < int(m_sequences[size_t(index)].steps.size());
            if (ok) {
                stepId = m_sequences[size_t(index)].steps[size_t(step)].runtimeId;
                valid = commandTokenLocked(owner);
            }
        }
        if (ok) QMetaObject::invokeMethod(this, [this, owner, stepId, chain, valid] {
            if (!valid->load()) return;
            goToSequence(owner, -1, chain, valid, stepId);
        }, Qt::QueuedConnection);
        return ok;
    }
    // Tracking: a jump (not the step GO plays next) first plays at once the steps from the last snapshot before it
    std::vector<Step> before;
    {
        QMutexLocker lk(&m_mutex);
        const int index = sequenceIndexLocked(owner);
        if (index >= 0 && (!expected || expected->load())) {
            const Sequence &s = m_sequences[size_t(index)];
            const int target = resolve(s, step);
            if (!s.editMode && s.tracking && target >= 0 && target < int(s.steps.size()) &&
                target != nextOfLocked(index) && !s.steps[size_t(target)].snapshot) {
                int from = target - 1;
                while (from > 0 && !s.steps[size_t(from)].snapshot) --from;
                for (int k = std::max(0, from); k < target; ++k) before.push_back(s.steps[size_t(k)]);
            }
        }
    }
    if (!before.empty()) playAtOnce(before);
    {
        QMutexLocker lk(&m_mutex);
        if (expected && !expected->load()) return false;
        m_loadedNext.erase(owner); // a GO or a jump: the step loaded as next is used, or left
        const int index = sequenceIndexLocked(owner);
        if (index < 0) return false; // removed before a queued GO arrived
        const Sequence &s = m_sequences[size_t(index)];
        step = resolve(s, step);
        if (step < 0 || step >= int(s.steps.size())) return false;
        const Step &st = s.steps[size_t(step)];
        if (s.editMode)
            chain = false;
        if (!chain) {
            m_runs.erase(std::remove_if(m_runs.begin(), m_runs.end(),
                [owner](const Run &r) { return r.sequenceId == owner; }), m_runs.end());
        }
        m_engine.resumeAfterStop(); // a deliberate GO must also release Escape before its pre-wait
        Run r = runOf(st, step, chain, owner, m_engine.beatClock(), s);
        r.valid = commandTokenLocked(owner);
        r.duration = stepDuration(st);
        m_runs.push_back(r);
        m_positions[size_t(index)] = step;
        m_stepStartedNs[owner] = pxs::TimingHistogram::nowNs();
    }
    if (!m_engine.isThreaded() || m_engine.fadesManual()) advance(0);
    emit positionChanged();
    startTimer();
    return true;
}

// The steps a jump passes over, each played to its end at once, in order: its snapshot or its preset (their fades and
// delays over now), its timeline told what to do (the timeline then plays on its own time from now)
void Sequencer::playAtOnce(const std::vector<Step> &steps)
{
    for (const Step &st : steps) {
        if (!st.actions.empty()) {
            playAtOnce(st.actions);
            continue;
        }
        if (st.sequence) continue; // a jump does not start other sequences
        if (st.timeline) {
            m_engine.controlAnimation(st.timeline, st.action, st.action == pxs::core::timeline::Action::Speed ? st.speed : st.seekTime, st.loop, st.repeat);
            continue;
        }
        const int index = st.preset ? m_engine.indexOfPreset(st.preset) : m_engine.indexOfSnapshot(st.snapshot);
        if (index < 0) continue;
        if (st.preset) m_engine.recallPreset(index, resolvedFade(st), st.presetOverrides);
        else m_engine.recallSnapshot(index, resolvedFade(st));
        m_engine.finishRecalls();
    }
}

bool Sequencer::loadAsNext(int index, int step)
{
    {
        QMutexLocker lk(&m_mutex);
        if (index < 0 || index >= int(m_sequences.size())) return false;
        const Sequence &s = m_sequences[size_t(index)];
        if (step < 0 || step >= int(s.steps.size())) return false;
        m_loadedNext[m_sequenceIds[size_t(index)]] = s.steps[size_t(step)].runtimeId;
    }
    emit positionChanged();
    return true;
}

int Sequencer::loadedNextLocked(int index) const
{
    if (index < 0 || index >= int(m_sequences.size())) return -1;
    const auto it = m_loadedNext.find(m_sequenceIds[size_t(index)]);
    if (it == m_loadedNext.end()) return -1;
    const auto &steps = m_sequences[size_t(index)].steps;
    for (size_t k = 0; k < steps.size(); ++k)
        if (steps[k].runtimeId == it->second) return int(k);
    return -1;
}

bool Sequencer::go()
{
    int index;
    {
        QMutexLocker lk(&m_mutex);
        index = m_current;
    }
    return goSequence(index);
}

// A step with no timing: at once (no pre-wait, nothing following), and straight to its state: the fade of its snapshot or
// preset, its values' own times and delays, are over as it is recalled
bool Sequencer::goWithoutTiming()
{
    const int step = next();
    return step >= 0 && goCut(step);
}

bool Sequencer::backWithoutTiming()
{
    const int step = previous();
    return step >= 0 && goCut(step);
}

bool Sequencer::goCut(int step)
{
    if (!goTo(step, false)) return false;
    // Where the step was played (here, or on the sequencer's own thread, in the order it was asked)
    if (QThread::currentThread() == thread()) m_engine.finishRecalls();
    else QMetaObject::invokeMethod(this, [this] { m_engine.finishRecalls(); }, Qt::QueuedConnection);
    return true;
}

bool Sequencer::back()
{
    int index;
    {
        QMutexLocker lk(&m_mutex);
        index = m_current;
    }
    return backSequence(index);
}

// GO / GO BACK / a step of a given sequence, whatever is selected (OSC /sequence/<n>/…)
bool Sequencer::goSequence(int index)
{
    quint64 owner;
    {
        QMutexLocker lk(&m_mutex);
        if (index < 0 || index >= int(m_sequences.size())) return false;
        owner = m_sequenceIds[size_t(index)];
    }
    return relativeGo(owner, false);
}

bool Sequencer::backSequence(int index)
{
    quint64 owner;
    {
        QMutexLocker lk(&m_mutex);
        if (index < 0 || index >= int(m_sequences.size())) return false;
        owner = m_sequenceIds[size_t(index)];
    }
    return relativeGo(owner, true);
}

bool Sequencer::goById(quint64 id) { return relativeGo(id, false); }
bool Sequencer::backById(quint64 id) { return relativeGo(id, true); }
bool Sequencer::cueById(quint64 sequence, quint64 cue) { return cue && goToSequence(sequence, -1, true, {}, cue); }

bool Sequencer::selectById(quint64 id)
{
    {
        QMutexLocker lock(&m_mutex);
        const int index = sequenceIndexLocked(id);
        if (index < 0) return false;
        if (index == m_current) return true;
        m_current = index;
    }
    emit positionChanged();
    return true;
}

bool Sequencer::stopById(quint64 id)
{
    {
        QMutexLocker lock(&m_mutex);
        const int index = sequenceIndexLocked(id);
        if (index < 0) return false;
        stopSequenceLocked(index);
    }
    QMutexLocker dispatch(&m_dispatchMutex);
    return true;
}

std::shared_ptr<std::atomic<bool>> Sequencer::commandTokenLocked(quint64 owner)
{
    auto &token = m_commandTokens[owner];
    if (!token || !token->load()) token = std::make_shared<std::atomic<bool>>(true);
    return token;
}

bool Sequencer::relativeGo(quint64 owner, bool back, std::shared_ptr<std::atomic<bool>> expected)
{
    if (QThread::currentThread() != thread()) {
        std::shared_ptr<std::atomic<bool>> valid;
        {
            QMutexLocker lk(&m_mutex);
            if (sequenceIndexLocked(owner) < 0) return false;
            valid = commandTokenLocked(owner);
        }
        // Resolve the playhead when dequeued, not when several OSC commands arrive together.
        QMetaObject::invokeMethod(this, [this, owner, back, valid] {
            if (valid->load()) relativeGo(owner, back, valid);
        }, Qt::QueuedConnection);
        return true; // accepted; the sequence may reach its end before this command executes
    }
    int step;
    {
        QMutexLocker lk(&m_mutex);
        const int index = sequenceIndexLocked(owner);
        const int loaded = back ? -1 : loadedNextLocked(index);
        step = back ? previousOfLocked(index) : loaded >= 0 ? loaded : nextOfLocked(index);
    }
    return goToSequence(owner, step, !back, expected);
}

bool Sequencer::goToStepOf(int index, int step)
{
    quint64 owner;
    {
        QMutexLocker lk(&m_mutex);
        if (index < 0 || index >= int(m_sequences.size())) return false;
        owner = m_sequenceIds[size_t(index)];
    }
    return goToSequence(owner, step, true);
}

void Sequencer::stop()
{
    {
        QMutexLocker lk(&m_mutex);
        stopSequenceLocked(m_current);
    }
    QMutexLocker dispatch(&m_dispatchMutex); // drain an action that had already started
}

void Sequencer::stopSequence(int index)
{
    {
        QMutexLocker lk(&m_mutex);
        stopSequenceLocked(index);
    }
    QMutexLocker dispatch(&m_dispatchMutex);
}

void Sequencer::stopSequenceLocked(int index)
{
    if (index < 0 || index >= int(m_sequenceIds.size())) return;
    const quint64 owner = m_sequenceIds[size_t(index)];
    if (auto it = m_commandTokens.find(owner); it != m_commandTokens.end()) *it->second = false;
    m_runs.erase(std::remove_if(m_runs.begin(), m_runs.end(),
        [owner](const Run &r) { return r.sequenceId == owner; }), m_runs.end());
}

// Every sequence: the pre-waits and follows still to come, in the background too (the operator's panic button)
void Sequencer::stopAll()
{
    {
        QMutexLocker lk(&m_mutex);
        for (auto &[owner, token] : m_commandTokens) *token = false;
        m_pendingSnapshots.clear();
        m_runs.clear();
    }
    // Invalidate first so a batch cannot dispatch more actions while STOP waits.
    // Never wait for dispatch while holding the engine mutex: a recall needs it.
    QMutexLocker dispatch(&m_dispatchMutex);
}

bool Sequencer::anyActive() const
{
    QMutexLocker lk(&m_mutex);
    return !m_runs.empty();
}

std::vector<Sequencer::Run> Sequencer::runs() const
{
    QMutexLocker lk(&m_mutex);
    if (m_current < 0) return {};
    const quint64 owner = m_sequenceIds[size_t(m_current)];
    std::vector<Run> shown;
    for (const Run &r : m_runs)
        if (r.sequenceId == owner) shown.push_back(r);
    return shown;
}

bool Sequencer::running() const
{
    QMutexLocker lk(&m_mutex);
    if (m_current < 0) return false;
    const quint64 owner = m_sequenceIds[size_t(m_current)];
    for (const Run &r : m_runs)
        if (r.sequenceId == owner &&
            (!r.fired || !r.pending.empty() || (r.next != StepContinue::Wait && !r.continued))) return true;
    return false;
}

bool Sequencer::active(int index) const
{
    QMutexLocker lk(&m_mutex);
    if (index < 0 || index >= int(m_sequenceIds.size())) return false;
    const quint64 owner = m_sequenceIds[size_t(index)];
    return std::any_of(m_runs.begin(), m_runs.end(),
                       [owner](const Run &r) { return r.sequenceId == owner; });
}

void Sequencer::startTimer()
{
    if (m_engine.fadesManual()) return;
    {
        QMutexLocker lk(&m_mutex);
        if (m_runs.empty() && m_pendingSnapshots.empty()) return;
    }
    if (!m_clockThread) {
        m_clockThread = std::make_unique<QThread>();
        m_clockThread->setObjectName(QStringLiteral("NyxMap cue clock"));
        m_clockContext = new CueClockContext([this] { runClock(); });
        connect(m_clockThread.get(), &QThread::finished, m_clockContext, [this] { pxs::tsanRelease(this); }, Qt::DirectConnection);
        connect(m_clockThread.get(), &QThread::finished, m_clockContext, &QObject::deleteLater);
        m_clockContext->moveToThread(m_clockThread.get());
        m_clockThread->start(QThread::TimeCriticalPriority);
    }
    if (m_clockContext) QMetaObject::invokeMethod(m_clockContext, "wake", Qt::QueuedConnection);
}

void Sequencer::runClock()
{
    if (!m_timer) {
        m_timer = new QTimer(m_clockContext);
        m_timer->setTimerType(Qt::PreciseTimer);
        m_timer->setInterval(2); // a wait ends within ~2 ms of its time, whatever the interface does
        connect(m_timer, &QTimer::timeout, m_clockContext, [this] { tick(); });
    }
    if (!m_timer->isActive()) {
        m_clock.restart(); // the time since the GO is already in the runs: the clock counts from now
        m_ticking = true;
        m_timer->start();
    }
}

void Sequencer::tick()
{
    // The time that really went by (a monotonic clock): a tick that came late is caught up at once, the waits do not
    // drift with the timer's own lateness
    const double dt = m_clock.nsecsElapsed() * 1e-9 * m_engine.timeScale();
    m_clock.restart();
    std::vector<PendingSnapshot> pending;
    { QMutexLocker lock(&m_mutex); pending.swap(m_pendingSnapshots); }
    for (const auto &request : pending) {
        const bool viaInterface = QThread::currentThread() == thread();
        onOwner([this, request, viaInterface] {
            QMutexLocker dispatch(&m_dispatchMutex);
            if (request.valid->load()) fireSnapshot(request.id, request.fade, viaInterface);
        });
    }
    advance(dt);
    bool empty;
    {
        QMutexLocker lk(&m_mutex);
        empty = m_runs.empty() && m_pendingSnapshots.empty();
    }
    if (empty && m_timer) {
        m_timer->stop();
        m_ticking = false;
    }
}

// Runs `effect` on the thread the sequencer lives in, which owns what the host drives: now when already there, else queued, in order
void Sequencer::onOwner(std::function<void()> effect)
{
    if (QThread::currentThread() == thread()) effect();
    else QMetaObject::invokeMethod(this, std::move(effect), Qt::QueuedConnection);
}

// A step that does something to the show: a preset, a timeline's transport or a snapshot. `viaInterface`: it comes from a GO, which recalls
// through the interface's own recall (with its undo); a cue of the clock recalls by id
void Sequencer::applyStep(const Step &st, bool viaInterface)
{
    if (st.preset) {
        const int index = m_engine.indexOfPreset(st.preset);
        if (index < 0) return;
        std::function<void(int, const StepFade &)> recaller;
        { QMutexLocker lk(&m_mutex); recaller = m_presetRecaller; }
        if (viaInterface && recaller) recaller(index, resolvedFade(st));
        else m_engine.recallPreset(index, resolvedFade(st), st.presetOverrides);
        return;
    }
    if (st.timeline) {
        m_engine.controlAnimation(st.timeline, st.action, st.action == pxs::core::timeline::Action::Speed ? st.speed : st.seekTime, st.loop, st.repeat);
        return;
    }
    fireSnapshot(st.snapshot, resolvedFade(st), viaInterface); // a step without its snapshot (gone): the position moves, nothing else
}

void Sequencer::fireSnapshot(quint64 snapshotId, const StepFade &fade, bool viaInterface)
{
    std::function<void(int, const StepFade &)> recaller;
    std::function<void(int, const RecallBefore &)> recorder;
    {
        QMutexLocker lk(&m_mutex);
        recaller = m_recaller;
        recorder = m_recorder;
    }
    if (viaInterface) { // a GO, on the Sequencer's own thread: through the interface
        // The interface edits snapshots on this thread: the index stays the same until the recall
        const int mi = m_engine.indexOfSnapshot(snapshotId);
        if (mi < 0) return;
        if (recaller) recaller(mi, fade);
        else m_engine.recallSnapshot(mi, fade);
        return;
    }
    // The cue clock: by id only, the interface may add or remove a snapshot meanwhile (an index would then recall
    // its neighbour). Record how long it takes to *actually* execute a
    // snapshot. CueTiming::noteFired() only measures timer lateness, which
    // can be tiny even when Undo capture or scene application is slow.
    quint64 generation;
    { QMutexLocker lock(&m_mutex); generation = m_generation; }
    const qint64 start = pxs::TimingHistogram::nowNs();
    const auto recordWork = [this, start](qint64 captured, qint64 applied) {
        QMutexLocker lk(&m_mutex);
        m_workTiming.capture.add(double(captured - start) / 1e6);
        m_workTiming.recall.add(double(applied - captured) / 1e6);
        m_workTiming.total.add(double(applied - start) / 1e6);
    };
    if (!recorder) {
        if (!m_engine.recallSnapshotById(snapshotId, fade)) return;
        const qint64 done = pxs::TimingHistogram::nowNs();
        recordWork(start, done); // no UI Undo recording, so capture time is zero
        return;
    }
    RecallBefore before = m_engine.captureBeforeRecall(snapshotId);
    const qint64 captured = pxs::TimingHistogram::nowNs();
    if (!m_engine.recallSnapshotById(snapshotId, fade)) return;
    recordWork(captured, pxs::TimingHistogram::nowNs());
    {
        QMutexLocker lock(&m_mutex);
        if (generation != m_generation) return;
        m_recordedRecalls.push_back({snapshotId, generation, std::move(before)});
    }
    QMetaObject::invokeMethod(this, "deliverRecalls", Qt::QueuedConnection);

}

} // namespace pxs

#include "Sequencer.moc"
