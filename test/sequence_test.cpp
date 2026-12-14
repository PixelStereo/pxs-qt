// The Qt face of the sequencer (pxs/Sequencer.h): its signals, the timer that moves its time (and the pace of that time), a command posted from
// another thread, and the musical clock's Qt JSON. What GO, the waits, the follows and the tracking do is pxs-core's, tested there.
#include <pxs/Sequencer.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QThread>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

using namespace pxs;

namespace {

int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

// Snapshots 10 and 11; remembers which thread each recall came from
class Host : public pxs::core::sequence::Host
{
public:
    std::vector<std::uint64_t> recalled;
    std::vector<std::thread::id> threads;
    BeatClock clock;
    bool hasSnapshot(std::uint64_t id) const override { return id == 10 || id == 11; }
    bool recallSnapshot(std::uint64_t id, const pxs::core::sequence::StepFade &) override
    {
        recalled.push_back(id);
        threads.push_back(std::this_thread::get_id());
        return true;
    }
    void controlTimeline(std::uint64_t, pxs::core::timeline::Action, double, pxs::core::timeline::Loop, int) override {}
    double timelinePlayTime(std::uint64_t) const override { return 0; }
    double timelineRemaining(std::uint64_t) const override { return 0; }
    const BeatClock &beatClock() const override { return clock; }
};

Sequencer::Step snapshotStep(std::uint64_t id, double preWait = 0)
{
    Sequencer::Step st;
    st.snapshot = id;
    st.preWait = preWait;
    return st;
}

// Runs the event loop until `done` or `ms` have gone by
template <class F> bool waitFor(F done, int ms = 3000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    return done();
}

void signals_()
{
    Host host;
    Sequencer seq(host);
    int changes = 0, moves = 0;
    QObject::connect(&seq, &Sequencer::changed, [&] { ++changes; });
    QObject::connect(&seq, &Sequencer::positionChanged, [&] { ++moves; });
    Sequencer::Sequence s;
    s.steps = {snapshotStep(10), snapshotStep(11)};
    seq.add(s);
    check(changes == 1 && moves >= 1, "adding a sequence says it changed, and the selection moved");
    const int before = moves;
    seq.go();
    check(moves > before && seq.position() == 0, "GO moves the playhead, and says so");
    check(host.recalled.size() == 1 && host.recalled[0] == 10, "and recalls at once");
    check(!seq.clockRunning(), "a step with nothing to wait for leaves the clock stopped");
    seq.setSequence(0, s);
    check(changes == 2, "an edit says it changed");
}

void timer()
{
    Host host;
    Sequencer seq(host);
    Sequencer::Sequence s;
    s.steps = {snapshotStep(10, 0.05), snapshotStep(11)};
    seq.add(s);
    QElapsedTimer t;
    t.start();
    seq.go();
    check(seq.clockRunning() && host.recalled.empty(), "a pre-wait starts the clock");
    check(waitFor([&] { return !host.recalled.empty(); }), "and ends on its own, with the event loop");
    const qint64 took = t.elapsed();
    check(took >= 45 && took < 400, "after about its time");
    check(waitFor([&] { return !seq.clockRunning(); }, 500), "the clock stops when nothing is on its way");

    // The pace of time: paused, a wait does not end; resumed, it does
    host.recalled.clear();
    seq.setTimeScale(0);
    seq.setPosition(-1);
    seq.go();
    check(!waitFor([&] { return !host.recalled.empty(); }, 200), "at pace 0 a wait does not end");
    check(seq.anyActive(), "it is still on its way");
    seq.setTimeScale(1);
    check(waitFor([&] { return !host.recalled.empty(); }), "at pace 1 it does");
    seq.setTimeScale(std::nan(""));
    check(seq.timeScale() == 1.0, "a pace that is not a number is real time");
    seq.setTimeScale(1e9);
    check(seq.timeScale() == 100.0, "and a pace is kept within reason");
}

void posted()
{
    Host host;
    Sequencer seq(host);
    Sequencer::Sequence s;
    s.steps = {snapshotStep(10), snapshotStep(11), snapshotStep(10)};
    seq.add(s);
    const std::thread::id owner = std::this_thread::get_id();
    std::atomic<int> sent{0};
    std::thread osc([&] {
        // From another thread, as OSC does: three GOs in a row
        for (int i = 0; i < 3; ++i) {
            seq.post([](core::sequence::Sequencer &q) { q.go(); });
            ++sent;
        }
    });
    osc.join();
    check(sent == 3 && host.recalled.empty(), "nothing is played on the other thread");
    check(waitFor([&] { return host.recalled.size() == 3; }), "the commands run on the sequencer's thread");
    check(host.recalled == std::vector<std::uint64_t>({10, 11, 10}), "in the order they were posted");
    bool all = true;
    for (const auto &id : host.threads) all = all && id == owner;
    check(all, "every recall came from the thread that owns the host");
    // From its own thread: at once
    seq.setPosition(-1);
    seq.post([](core::sequence::Sequencer &q) { q.go(); });
    check(host.recalled.size() == 4, "posted from the owner's thread, it runs now");
}

void beatClock()
{
    BeatClock c;
    c.setBpm(133);
    c.setBeatsPerBar(7);
    const QJsonObject o = c.toJson();
    check(o.value("bpm").toDouble() == 133 && o.value("beats_per_bar").toInt() == 7, "the clock's settings as Qt JSON");
    BeatClock d;
    d.fromJson(o);
    check(d.bpm() == 133 && d.beatsPerBar() == 7 && !d.running(), "read back, stopped");
    d.fromJson(QJsonObject{{"bpm", 9999}});
    check(d.bpm() == BeatClock::kMaxBpm && d.beatsPerBar() == 4, "kept within its limits, the rest by default");
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    signals_();
    timer();
    posted();
    beatClock();
    if (failures) std::fprintf(stderr, "sequence: %d failure(s)\n", failures);
    else std::puts("sequence: ok");
    return failures ? 1 : 0;
}
