// The cue clock: with a host that does not move the waits by hand (fadesManual() false), a step's pre-wait ends on the sequencer's own
// clock thread, and that is where the host is called from. The other sequence tests move the waits by hand, so they never leave the
// calling thread: this one is the contract of SequencerHost's threads, written as a test.
//
// What it says (see SequencerHost.h): a GO (go()) answers on the caller's thread; what a pre-wait releases is done on the clock thread,
// under the shared lock. A host that needs its own thread for what it does with these calls moves them there itself.
#include <pxs/Sequencer.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

// Which thread each call of the sequencer came from
class Host : public SequencerHost
{
public:
    struct Call {
        const char *what;
        std::thread::id thread;
    };
    mutable QMutex lock; // the clock thread writes while the test reads
    mutable std::vector<Call> calls;
    BeatClock clock;

    void note(const char *what) const
    {
        QMutexLocker l(&lock);
        calls.push_back({what, std::this_thread::get_id()});
    }
    std::vector<Call> copy() const
    {
        QMutexLocker l(&lock);
        return calls;
    }

    int indexOfSnapshot(quint64 id) const override { return id == 10 ? 0 : -1; }
    void recallSnapshot(int, const StepFade &) override { note("recallSnapshot"); }
    bool recallSnapshotById(quint64 id, const StepFade &) override
    {
        note("recallSnapshotById");
        return id == 10;
    }
    double snapshotDuration(quint64, const StepFade &) const override
    {
        note("snapshotDuration");
        return 0;
    }
    void controlAnimation(quint64, pxs::core::timeline::Action, double, pxs::core::timeline::Loop, int) override { note("controlAnimation"); }
    double animationPlayTime(quint64) const override { return 0; }
    double animationRemaining(quint64) const override { return 0; }
    const BeatClock &beatClock() const override { return clock; }
    double timeScale() const override
    {
        note("timeScale");
        return 1.0;
    }
    // fadesManual() is false (the default): the sequencer runs its own clock thread
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const std::thread::id caller = std::this_thread::get_id();
    Host host;
    pxs::Annotated<QRecursiveMutex> mutex;
    Sequencer seq(host, mutex);
    Sequencer::Step step;
    step.snapshot = 10;
    step.preWait = 0.05; // released by the clock, not by the call
    Sequencer::Sequence s;
    s.steps = {step};
    seq.add(s);
    seq.setCurrent(0);
    check(seq.go(), "GO");

    // Wait for the pre-wait to end on the clock (bounded: a clock that never ticks fails here, not by hanging)
    QElapsedTimer timer;
    timer.start();
    const auto recalled = [&] {
        for (const auto &c : host.copy())
            if (std::string(c.what).find("recallSnapshot") == 0) return true;
        return false;
    };
    while (!recalled() && timer.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
    check(recalled(), "the pre-wait ended and the snapshot was recalled");

    bool recallOnClock = false, anyRecall = false;
    for (const auto &c : host.copy()) {
        if (std::string(c.what).find("recallSnapshot") == 0) {
            anyRecall = true;
            recallOnClock = c.thread != caller;
        }
    }
    check(anyRecall && recallOnClock, "what a pre-wait releases is recalled on the clock thread, not the caller's");
    // Which call came from which thread, once each (the clock asks timeScale at every tick)
    std::vector<std::pair<std::string, bool>> seen;
    for (const auto &c : host.copy()) {
        const std::pair<std::string, bool> one{c.what, c.thread == caller};
        if (std::find(seen.begin(), seen.end(), one) == seen.end()) seen.push_back(one);
    }
    for (const auto &[what, onCaller] : seen) std::printf("  %-20s %s\n", what.c_str(), onCaller ? "caller" : "clock");
    seq.stopAll();
    return failures ? 1 : 0;
}
