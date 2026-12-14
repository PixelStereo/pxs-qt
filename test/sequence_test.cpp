// Sequences (pxs/Sequencer.h) with a host of the test's own: the JSON of every kind of step as NyxMap's projects hold it, and what GO
// does with its waits, follows, groups, back, stop and loop, moved by hand (SequencerHost::fadesManual)
#include <pxs/Sequencer.h>

#include <QCoreApplication>
#include <QJsonDocument>

#include <cmath>
#include <cstdio>
#include <map>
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

// Snapshots 10 and 11, preset 20, timelines 5 and 6 (each plays 2 s)
class Host : public SequencerHost
{
public:
    std::vector<quint64> recalled, presets;
    std::vector<std::pair<quint64, pxs::core::timeline::Action>> controlled;
    std::map<quint64, double> remaining;
    BeatClock clock;

    int indexOfSnapshot(quint64 id) const override { return id == 10 ? 0 : id == 11 ? 1 : -1; }
    void recallSnapshot(int index, const StepFade &) override { recalled.push_back(index == 0 ? 10 : 11); }
    bool recallSnapshotById(quint64 id, const StepFade &) override
    {
        if (indexOfSnapshot(id) < 0) return false;
        recalled.push_back(id);
        return true;
    }
    int indexOfPreset(quint64 id) const override { return id == 20 ? 0 : -1; }
    void recallPreset(int, const StepFade &, const pxs::core::tree::Preset &) override { presets.push_back(20); }
    void controlAnimation(quint64 id, pxs::core::timeline::Action action, double, pxs::core::timeline::Loop, int) override
    {
        controlled.emplace_back(id, action);
        if (action == pxs::core::timeline::Action::Play) remaining[id] = 2;
        if (action == pxs::core::timeline::Action::Stop) remaining[id] = 0;
    }
    double animationPlayTime(quint64 id) const override { return id == 5 || id == 6 ? 2 : 0; }
    double animationRemaining(quint64 id) const override
    {
        const auto it = remaining.find(id);
        return it == remaining.end() ? 0 : it->second;
    }
    const BeatClock &beatClock() const override { return clock; }
    bool fadesManual() const override { return true; } // only advance() moves the waits
    void pass(Sequencer &seq, double seconds)          // the timelines and the waits move on together
    {
        for (auto &[id, left] : remaining) left = std::max(0.0, left - seconds);
        seq.advance(seconds);
    }
};

bool playedAt(const Host &h, quint64 timeline, size_t at)
{
    return h.controlled.size() > at && h.controlled[at].first == timeline && h.controlled[at].second == pxs::core::timeline::Action::Play;
}

// Every kind of step and of sequence setting, as the JSON holds them
const char *kSequences = R"([
 {"id":"1","name":"Show","loop":false,"beats":false,"tracking":true,"edit_mode":false,
  "closed_folders":["9"],"timecode":{"layer":"3","param":"playhead"},
  "steps":[
   {"snapshot":"10","description":"House","fade_override":2.5,"pre_wait":1,"post_wait":0.5,"continue":"auto_follow"},
   {"preset":"20","quantize":4},
   {"timeline":"5","action":"play","at":12.5},
   {"timeline":"5","action":"seek","time":1.5},
   {"timeline":"6","action":"speed","speed":0.5},
   {"timeline":"6","action":"loop_mode","loop":"pingpong","repeat":3},
   {"snapshot":"0","folder":"9","closed":true,
    "actions":[{"timeline":"5","action":"play"},{"timeline":"6","action":"stop","pre_wait":0.25}]},
   {"sequence":"2"}
  ]},
 {"id":"2","name":"Second","loop":true,"beats":true,"tracking":false,"edit_mode":false,"steps":[{"snapshot":"11"}]}
])";

void json()
{
    Host host;
    pxs::Annotated<QRecursiveMutex> mutex;
    Sequencer seq(host, mutex);
    const QJsonArray in = QJsonDocument::fromJson(kSequences).array();
    seq.fromJson(in, 0);
    check(seq.count() == 2, "two sequences read");
    const QJsonArray out = seq.toJson();
    check(out == in, "every kind of step written back as it was read");
    if (out != in) std::fprintf(stderr, "%s\n", QJsonDocument(out).toJson(QJsonDocument::Compact).constData());
    const Sequencer::Step s = Sequencer::stepFromJson(in[0].toObject()["steps"].toArray()[0].toObject());
    check(s.snapshot == 10 && s.preWait == 1 && s.postWait == 0.5 && s.next == Sequencer::StepContinue::AutoFollow && s.fadeOverride == 2.5,
          "a step's settings read");
}

Sequencer::Step snapshotStep(quint64 id, double preWait = 0, double postWait = 0, bool follow = false)
{
    Sequencer::Step st;
    st.snapshot = id;
    st.preWait = preWait;
    st.postWait = postWait;
    st.next = follow ? Sequencer::StepContinue::AutoFollow : Sequencer::StepContinue::Wait;
    return st;
}

Sequencer::Step timelineStep(quint64 id, pxs::core::timeline::Action action, double preWait = 0)
{
    Sequencer::Step st;
    st.timeline = id;
    st.action = action;
    st.preWait = preWait;
    return st;
}

void go()
{
    Host host;
    pxs::Annotated<QRecursiveMutex> mutex;
    Sequencer seq(host, mutex);
    Sequencer::Sequence s;
    s.name = QStringLiteral("Show");
    s.steps = {snapshotStep(10, 0, 0.5, true), timelineStep(5, pxs::core::timeline::Action::Play), snapshotStep(11, 1)};
    seq.add(s);
    seq.setCurrent(0);
    check(seq.next() == 0, "GO plays the first step");
    check(seq.go(), "GO");
    check(host.recalled == std::vector<quint64>{10}, "the first step's snapshot, at once");
    host.pass(seq, 0.4);
    check(host.controlled.empty(), "the follow waits its post-wait");
    host.pass(seq, 0.2);
    check(playedAt(host, 5, 0), "then the next step gets its GO: its timeline plays");
    check(seq.position() == 1 && seq.next() == 2, "the step played, the next one");
    check(seq.go(), "GO the third");
    host.pass(seq, 0.5);
    check(host.recalled.size() == 1, "its pre-wait is not over");
    seq.stop();
    host.pass(seq, 1);
    check(host.recalled.size() == 1, "stopped: its pre-wait goes nowhere");
    check(seq.back(), "GO BACK");
    check(seq.position() == 1, "back to the step before");
}

void groups()
{
    Host host;
    pxs::Annotated<QRecursiveMutex> mutex;
    Sequencer seq(host, mutex);
    Sequencer::Step group = snapshotStep(10);
    group.actions = {timelineStep(5, pxs::core::timeline::Action::Play), timelineStep(6, pxs::core::timeline::Action::Play, 0.5)};
    Sequencer::Sequence s;
    s.steps = {group};
    s.loop = true;
    seq.add(s);
    seq.setCurrent(0);
    seq.go();
    check(playedAt(host, 5, 0) && host.controlled.size() == 1, "a group: its first action at once");
    host.pass(seq, 0.6);
    check(playedAt(host, 6, 1), "its second after its own pre-wait");
    check(seq.next() == 0, "a loop: after the last, the first");
    check(seq.anyActive(), "a timeline of the group plays: the step is on its way");
    seq.stopAll();
    check(!seq.anyActive(), "stop all: nothing on its way");
}

// A host that plays the step's whole timing (StepFade): it is given the mode, and its duration drives the follow
class TimedHost : public Host
{
public:
    std::vector<StepFade> fades;
    void recallSnapshot(int index, const StepFade &fade) override
    {
        fades.push_back(fade);
        Host::recallSnapshot(index, fade);
    }
    double snapshotDuration(quint64, const StepFade &fade) const override
    {
        return fade.mode == StepFade::Mode::Scale ? 3 : 1; // what the host makes of it: the sequencer only follows it
    }
};

void stepFade()
{
    // Written only when it is not Follow; read back as it was
    QJsonObject o = QJsonDocument::fromJson(R"({"snapshot":"10","fade_override":4,"fade_mode":"scale","fade_curve":2})").object();
    Sequencer::Step st = Sequencer::stepFromJson(o);
    check(st.fadeMode == StepFade::Mode::Scale && st.fadeCurve == 2 && st.fadeOverride == 4, "a step's fade mode and curve read");
    check(Sequencer::stepToJson(st) == o, "and written back as they were");
    st = Sequencer::stepFromJson(QJsonDocument::fromJson(R"({"snapshot":"10","fade_mode":"uniform"})").object());
    check(st.fadeMode == StepFade::Mode::Uniform, "uniform read");
    st = Sequencer::stepFromJson(QJsonDocument::fromJson(R"({"snapshot":"10","fade_override":2,"fade_mode":"warp"})").object());
    check(st.fadeMode == StepFade::Mode::Follow && st.fadeCurve == -1, "a mode it does not know: Follow");
    check(!Sequencer::stepToJson(st).contains("fade_mode") && !Sequencer::stepToJson(st).contains("fade_curve"),
          "Follow and no curve: not written, as a project before the modes");

    // What a step says of some values and categories: only what is set is written, and read back as it was
    {
        QJsonObject withRules = QJsonDocument::fromJson(R"({"snapshot":"10","fade_rules":{
            "layer:3/opacity":{"time":0},
            "layer:3/cat:color":{"delay":1.5,"curve":2},
            "*/cat:spatial":{"time":4},
            "layer:3/source/file":{"anchor":2,"offset":0.25}}})").object();
        const Sequencer::Step ruled = Sequencer::stepFromJson(withRules);
        check(ruled.fadeRules.size() == 4, "four rules read");
        const auto &opacity = ruled.fadeRules.at("layer:3/opacity");
        check(opacity.time == 0 && opacity.delay < 0 && opacity.curve < 0 && opacity.anchor < 0, "a cut is a time of 0, the rest unsaid");
        const auto &color = ruled.fadeRules.at("layer:3/cat:color");
        check(color.time < 0 && color.delay == 1.5 && color.curve == 2, "a category's delay and curve");
        check(ruled.fadeRules.at("layer:3/source/file").anchor == 2 && ruled.fadeRules.at("layer:3/source/file").offset == 0.25,
              "a moment: its anchor and offset");
        check(Sequencer::stepToJson(ruled) == withRules, "the rules written back as they were");
        check(ruled.fade().rules == ruled.fadeRules && !ruled.fade().isDefault(), "the step's fade carries them");
        Sequencer::Step empty = ruled;
        for (auto &[key, rule] : empty.fadeRules) rule = {};
        check(!Sequencer::stepToJson(empty).contains("fade_rules"), "empty rules are not written");
        check(!Sequencer::stepToJson(Sequencer::stepFromJson(QJsonDocument::fromJson(R"({"snapshot":"10","fade_rules":{"a":{}}})").object()))
                   .contains("fade_rules"), "a rule that says nothing is dropped");
    }

    // Timing profiles: a way to time a recall, kept under a name; a step that uses one says only what it changes
    {
        TimedHost host;
        pxs::Annotated<QRecursiveMutex> mutex;
        Sequencer seq(host, mutex);
        StepFade slow;
        slow.seconds = 12;
        slow.mode = StepFade::Mode::Scale;
        slow.curve = 2;
        slow.rules["*/cat:color"].delay = 1;
        slow.rules["*/cat:color"].time = 6;
        const quint64 id = seq.addProfile(QStringLiteral("Slow build"), slow);
        check(id != 0 && seq.profiles().size() == 1, "a profile is added");

        Sequencer::Step plain = snapshotStep(10);
        plain.fadeProfile = id;
        const StepFade fromProfile = seq.resolvedFade(plain);
        check(fromProfile.seconds == 12 && fromProfile.mode == StepFade::Mode::Scale && fromProfile.curve == 2 && fromProfile.profile == 0,
              "a step that says nothing takes its profile's time, mode and curve");
        check(fromProfile.rules.at("*/cat:color").delay == 1 && fromProfile.rules.at("*/cat:color").time == 6, "and its rules");

        Sequencer::Step changed = plain;
        changed.fadeOverride = 4;
        changed.fadeMode = StepFade::Mode::Follow;
        changed.fadeModeSet = true; // Follow chosen, over the profile's Scale
        changed.fadeRules["*/cat:color"].time = 2;
        const StepFade over = seq.resolvedFade(changed);
        check(over.seconds == 4 && over.mode == StepFade::Mode::Follow && over.curve == 2, "what the step sets wins: its time, its mode (even Follow), the rest from the profile");
        check(over.rules.at("*/cat:color").time == 2 && over.rules.at("*/cat:color").delay == 1, "a rule is merged field by field");
        check(!plain.fade().isDefault() && !Sequencer::Step().fade().isDefault() == false, "a step with a profile is not default; one without is");

        const QJsonObject json = Sequencer::stepToJson(changed);
        check(json["profile"].toString() == QString::number(id) && json["fade_mode"].toString() == "follow", "the profile and an explicit Follow are saved");
        const Sequencer::Step back = Sequencer::stepFromJson(json);
        check(back.fadeProfile == id && back.fadeModeSet && back.fadeMode == StepFade::Mode::Follow, "and read back");
        check(!Sequencer::stepToJson(snapshotStep(10)).contains("profile"), "no profile, nothing written");

        // The host is given the resolved fade, never the profile
        Sequencer::Sequence s;
        s.steps = {plain, snapshotStep(11)};
        seq.add(s);
        seq.setCurrent(0);
        seq.go();
        check(host.fades.size() == 1 && host.fades[0].seconds == 12 && host.fades[0].mode == StepFade::Mode::Scale && host.fades[0].profile == 0,
              "the host plays the resolved timing");

        // Saved with the project, and gone: the step plays by itself
        const QJsonArray saved = seq.profilesToJson();
        Sequencer other(host, mutex);
        other.profilesFromJson(saved);
        check(other.profiles().size() == 1 && other.profiles()[0].name == "Slow build" && other.profiles()[0].fade.seconds == 12
                  && other.profiles()[0].fade.rules.at("*/cat:color").delay == 1, "profiles saved and read");
        check(other.profilesToJson() == saved, "as they were");
        other.setProfiles({});
        check(other.resolvedFade(plain).seconds < 0 && other.resolvedFade(plain).mode == StepFade::Mode::Follow, "a profile that is gone: the step's own timing");
        other.clear();
        check(other.profiles().empty(), "clear() drops the profiles");
    }

    // A GO gives the host the step's whole timing, and the follow waits for the duration the host gives for it
    TimedHost host;
    pxs::Annotated<QRecursiveMutex> mutex;
    Sequencer seq(host, mutex);
    Sequencer::Step scaled = snapshotStep(10, 0, 0, true);
    scaled.setFade({4, StepFade::Mode::Scale, 1});
    Sequencer::Sequence s;
    s.steps = {scaled, snapshotStep(11)};
    seq.add(s);
    seq.setCurrent(0);
    seq.go();
    check(host.fades.size() == 1 && host.fades[0] == StepFade{4, StepFade::Mode::Scale, 1}, "the host is given the step's mode");
    host.pass(seq, 2.5);
    check(host.recalled.size() == 1, "the follow waits for the duration of the scaled recall");
    host.pass(seq, 1);
    check(host.recalled.size() == 2 && host.recalled[1] == 11, "and then the next step");

    // A host that does not know the modes is given the seconds, as before
    Host plain;
    Sequencer seq2(plain, mutex);
    seq2.add(s);
    seq2.setCurrent(0);
    seq2.go();
    check(!plain.recalled.empty() && plain.recalled[0] == 10, "a host without the modes: the recall with the step's seconds");
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    json();
    go();
    groups();
    stepFade();
    if (failures) std::fprintf(stderr, "sequence: %d failure(s)\n", failures);
    else std::puts("sequence: ok");
    return failures ? 1 : 0;
}
