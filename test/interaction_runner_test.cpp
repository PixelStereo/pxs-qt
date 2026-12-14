// InteractionRunner (pxs-core's runner through its Qt face) against a host of its own: what an application gives (its values, their
// declarations) and what it is written
#include <algorithm>
#include <pxs/InteractionRunner.h>

#include <cmath>
#include <cstdio>
#include <map>

using namespace pxs;
using namespace pxs::interaction;

namespace {

struct Value {
    ParamInfo info;
    double number = 0;
    int writes = 0, fires = 0;
};

class FakeHost : public InteractionHost
{
public:
    std::map<std::pair<quint64, QString>, Value> values;
    std::vector<std::pair<quint64, bool>> answers;

    Value &add(quint64 holder, const QString &path, ParamInfo::Type type = ParamInfo::Type::Float, double min = 0, double max = 1)
    {
        Value &v = values[{holder, path}];
        v.info.path = path.toStdString();
        v.info.type = type;
        v.info.min = v.info.lo = min;
        v.info.max = v.info.hi = max;
        v.info.step = 0.001;
        if (type == ParamInfo::Type::Choice) v.info.choices = {"a", "b", "c"};
        return v;
    }
    Value &at(quint64 holder, const QString &path) { return values.at({holder, path}); }

    bool parameterInfo(quint64 holder, const QString &path, ParamInfo *info) const override
    {
        const auto v = values.find({holder, path});
        if (v == values.end()) return false;
        *info = v->second.info;
        return true;
    }
    bool readNumber(quint64 holder, const QString &path, double *value) const override
    {
        const auto v = values.find({holder, path});
        if (v == values.end()) return false;
        *value = v->second.number;
        return true;
    }
    bool writeValue(quint64 holder, const QString &path, const QVariant &value) override
    {
        auto v = values.find({holder, path});
        if (v == values.end()) return false;
        if (!value.isValid()) {
            ++v->second.fires;
            return true;
        }
        if (v->second.info.type == ParamInfo::Type::Choice)
            v->second.number =
                double(std::find(v->second.info.choices.begin(), v->second.info.choices.end(), value.toString().toStdString()) -
                       v->second.info.choices.begin());
        else v->second.number = value.toDouble();
        ++v->second.writes;
        return true;
    }
    void fired(quint64 interaction, bool met) override { answers.emplace_back(interaction, met); }
};

InteractionEvent key(const QString &name, double value)
{
    InteractionEvent e;
    e.source = InteractionSource::Keyboard;
    e.address = name.toStdString();
    e.value = value;
    return e;
}

pxs::core::interaction::Stage times(double a)
{
    auto stage = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    stage.op = MathOp::Multiply;
    stage.a = a;
    return stage;
}

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

} // namespace

int main()
{
    int failures = 0;
    auto check = [&](bool value, const char *reason) {
        if (!value) {
            ++failures;
            std::printf("FAIL: %s\n", reason);
        }
    };
    constexpr double dt = 1.0 / 60;
    // A timeline's track, as OSCQlock publishes it: its value at its own address, the source of what it drives
    const QString track = QStringLiteral("timelines/main/tracks/dimmer/output");

    {   // Internal source → shared filters → its target
        FakeHost host;
        host.add(0, track).number = 0.25;
        host.add(7, "level", ParamInfo::Type::Float, 0, 10);
        InteractionRunner runner(host);
        Interaction it = Interaction::made(InteractionSource::Internal);
        it.sourcePath = track.toStdString();
        it.sharedFilters = {times(2)};
        it.filters = {times(10)};
        it.holder = 7;
        it.path = "level";
        const quint64 id = runner.addInteraction(it);
        runner.step(dt);
        check(near(host.at(7, "level").number, 5), "internal source through shared then own filters");
        check(runner.sharedOutput(id) && near(*runner.sharedOutput(id), 0.5), "shared result kept");
        const int writes = host.at(7, "level").writes;
        runner.step(dt);
        check(host.at(7, "level").writes == writes, "unchanged source writes nothing");
        host.at(0, track).number = 0.3;
        runner.step(dt);
        check(near(host.at(7, "level").number, 6), "a new source value follows");
        check(runner.interactions().front().name == "Interaction 1", "named");
    }

    {   // The same source, its shared filters, then fanned out to two destinations through the graph (each with its own filter)
        FakeHost host;
        host.add(0, track).number = 0.25;
        host.add(1, "a", ParamInfo::Type::Float, 0, 10);
        host.add(2, "b", ParamInfo::Type::Float, 0, 10);
        InteractionRunner runner(host);
        Interaction it = Interaction::made(InteractionSource::Internal);
        it.sourcePath = track.toStdString();
        it.sharedFilters = {times(2)}; // no target of its own
        const quint64 id = runner.addInteraction(it);
        using Kind = InteractionGraph::Kind;
        InteractionGraph graph;
        InteractionGraph::Node source{10, Kind::Source, {}};
        source.mapping = id;
        source.settings.source = InteractionSource::Internal;
        source.settings.sourcePath = "shared";
        Interaction toA;
        toA.holder = 1;
        toA.path = "a";
        Interaction toB;
        toB.holder = 2;
        toB.path = "b";
        toB.filters = {times(3)};
        graph.nodes = {source, {11, Kind::Destination, toA}, {12, Kind::Destination, toB}};
        check(graph.connect(10, 11) && graph.connect(10, 12), "fan-out wired");
        QString error;
        check(runner.setGraph(graph, &error), "graph accepted");
        runner.step(dt);
        check(near(host.at(1, "a").number, 0.5), "first destination: shared result");
        check(near(host.at(2, "b").number, 1.5), "second destination: shared result, then its own filter");
        host.at(0, track).number = 0.5;
        runner.step(dt);
        check(near(host.at(1, "a").number, 1) && near(host.at(2, "b").number, 3), "both follow the source");
    }

    {   // Pick-up waits to meet the target once it was moved by something else; Jump sets it at once
        FakeHost host;
        host.add(0, "fader").number = 0.2;
        host.add(1, "x").number = 0.8;
        host.add(1, "y").number = 0.8;
        InteractionRunner runner(host);
        Interaction pick = Interaction::made(InteractionSource::Internal);
        pick.sourcePath = "fader";
        pick.takeover = Takeover::PickUp;
        pick.holder = 1;
        pick.path = "x";
        Interaction jump = pick;
        jump.takeover = Takeover::Jump;
        jump.path = "y";
        runner.addInteraction(pick);
        runner.addInteraction(jump);
        runner.step(dt);
        check(near(host.at(1, "x").number, 0.8), "pick-up: held while far from the target");
        check(near(host.at(1, "y").number, 0.2), "jump: set at once");
        host.at(0, "fader").number = 0.9; // crosses the target's 0.8
        runner.step(dt);
        check(near(host.at(1, "x").number, 0.9), "pick-up: taken over once met");
    }

    {   // Every rising edge of a batch fires an action, even several in a frame
        FakeHost host;
        host.add(0, "go", ParamInfo::Type::Trigger);
        InteractionRunner runner(host);
        Interaction it = Interaction::made(InteractionSource::Keyboard);
        it.key = "Space";
        it.path = "go";
        runner.addInteraction(it);
        for (double v : {1.0, 0.0, 1.0, 0.0}) runner.feed(key("Space", v));
        runner.step(dt);
        check(host.at(0, "go").fires == 2, "two presses in a frame: two fires");
    }

    {   // A Toggle counts each press, even several in a frame
        FakeHost host;
        host.add(0, "on", ParamInfo::Type::Bool);
        InteractionRunner runner(host);
        Interaction it = Interaction::made(InteractionSource::Keyboard);
        it.key = "T";
        it.path = "on";
        it.filters = {pxs::core::interaction::Stage::made(InteractionFilter::Toggle)};
        runner.addInteraction(it);
        runner.feed(key("T", 1));
        runner.feed(key("T", 0));
        runner.step(dt);
        check(near(host.at(0, "on").number, 1), "one press: on");
        for (double v : {1.0, 0.0, 1.0, 0.0}) runner.feed(key("T", v));
        runner.step(dt);
        check(near(host.at(0, "on").number, 1), "two presses in a frame: off then on again");
        runner.feed(key("T", 1));
        runner.step(dt);
        check(near(host.at(0, "on").number, 0), "another press: off");
    }

    {   // An Action does its "if true" when its answer becomes true, its "if false" when it becomes false; a first false does nothing
        FakeHost host;
        host.add(0, "fader").number = 0.2;
        host.add(3, "mode", ParamInfo::Type::Choice);
        InteractionRunner runner(host);
        Interaction it = Interaction::made(InteractionSource::Internal);
        it.sourcePath = "fader";
        it.mode = InteractionMode::Action;
        it.conditions = {InteractionCondition{ConditionOp::GreaterOrEqual, 0.5, 1}};
        InteractionConsequence toC;
        toC.holder = 3;
        toC.path = "mode";
        toC.value = 2;
        InteractionConsequence toA = toC;
        toA.value = 0;
        it.onTrue = {toC};
        it.onFalse = {toA};
        const quint64 id = runner.addInteraction(it);
        runner.step(dt);
        check(host.at(3, "mode").writes == 0 && host.answers.empty(), "first answer false: nothing");
        host.at(0, "fader").number = 0.8;
        runner.step(dt);
        check(near(host.at(3, "mode").number, 2) && host.answers.size() == 1 && host.answers.back() == std::make_pair(id, true),
              "becomes true: if true done");
        host.at(0, "fader").number = 0.9;
        runner.step(dt);
        check(host.answers.size() == 1, "still true: nothing again");
        host.at(0, "fader").number = 0.1;
        runner.step(dt);
        check(near(host.at(3, "mode").number, 0) && host.answers.back() == std::make_pair(id, false), "becomes false: if false done");
    }

    {   // The queue, the learning, what is claimed
        FakeHost host;
        InteractionRunner runner(host);
        Interaction osc = Interaction::made(InteractionSource::Osc);
        osc.oscAddress = "/fader/1";
        runner.addInteraction(osc);
        check(runner.oscAddressClaimed("/fader/1") && !runner.oscAddressClaimed("/fader/2"), "OSC address claimed");
        check(!runner.wantsMidi(), "no MIDI source");
        runner.setLearning(true);
        check(runner.wantsMidi(), "learning listens to MIDI");
        runner.feed(key("A", 1));
        runner.feed(key("A", 1));
        runner.feed(key("B", 0)); // released: not learned
        check(runner.takeLearned(0.3).empty(), "learning settles on the steps' time");
        runner.step(0.4);
        const auto learned = runner.takeLearned(0.3);
        check(learned.size() == 1 && learned.front().address == "A", "distinct pressed sources learned");
        for (int i = 0; i < 9000; ++i) runner.feed(key("A", 1));
        check(runner.droppedEvents() > 0, "a flood is cut");
        runner.step(dt);
    }

    if (failures) std::printf("%d failure(s)\n", failures);
    else std::printf("interaction runner: all passed\n");
    return failures ? 1 : 0;
}
