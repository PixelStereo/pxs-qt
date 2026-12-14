// The interactions of this layer and pxs-core's, field by field: what pxs-core writes of a converted interaction is what this layer writes
// (the same JSON, compared as JSON), and converted there and back nothing is lost. Every kind of source, an XY mapping, an Action with a
// value set and an OSC message, a Bézier curve, an Envelope following an ADSR control, shared filters, a graph with a reused Mapping.
#include <pxs/InteractionCore.h>
#include <pxs/InteractionRunner.h>
#include <Anim.h>

#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

using namespace pxs;

using namespace pxs::interaction;

namespace {

int failures = 0;
void check(bool value, const char *reason)
{
    if (!value) {
        ++failures;
        std::printf("FAIL: %s\n", reason);
    }
}

QJsonObject parsed(const std::string &text) { return QJsonDocument::fromJson(QByteArray::fromStdString(text)).object(); }

pxs::core::interaction::Stage times(double a)
{
    auto s = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    s.op = MathOp::Multiply;
    s.a = a;
    return s;
}

std::vector<Interaction> sample()
{
    std::vector<Interaction> list;
    Interaction key = Interaction::made(InteractionSource::Keyboard);
    key.id = 1;
    key.name = "Go key";
    key.key = "Space";
    key.layer = 3;
    key.param = "go";
    key.group = 2;
    list.push_back(key);
    Interaction midi = Interaction::made(InteractionSource::Midi);
    midi.id = 2;
    midi.midiPort = "nanoKONTROL";
    midi.midiChannel = 4;
    midi.midiMessage = MidiMessageKind::Note;
    midi.midiNumber = 60;
    midi.layer = 5;
    midi.param = "opacité"; // not ASCII
    midi.master = 0.8;
    midi.enabled = false;
    midi.sharedFilters = {times(2), pxs::core::interaction::Stage::remap(0, 1, 0.2, 0.9)};
    auto curve = pxs::core::interaction::Stage::made(InteractionFilter::Curve);
    curve.curve[0].curve = pxs::core::timeline::kBezier;
    curve.curve[0].outDt = 0.25;
    curve.curve[0].outDv = 0.1;
    curve.curve[1].inDt = -0.2;
    curve.curve[1].inDv = 0.05;
    curve.name = "Shape";
    auto envelope = pxs::core::interaction::Stage::made(InteractionFilter::Envelope);
    envelope.adsrControl = "adsr1";
    envelope.enabled = false;
    auto power = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    power.op = MathOp::Power;
    power.a = 2.5;
    midi.filters = {curve, envelope, power, pxs::core::interaction::Stage::made(InteractionFilter::Toggle), pxs::core::interaction::Stage::made(InteractionFilter::Physics)};
    list.push_back(midi);
    Interaction osc = Interaction::made(InteractionSource::Osc);
    osc.id = 3;
    osc.oscAddress = "/pad";
    osc.layer = 6;
    osc.param = "position";
    Interaction y = osc;
    y.id = 0;
    y.layer = 0;
    y.param.clear();
    y.oscArgument = 1;
    y.filters = {times(-1)};
    osc.xyInputs.push_back(y);
    list.push_back(osc);
    Interaction internal = Interaction::made(InteractionSource::Internal);
    internal.id = 4;
    internal.sourceParam = "timelines/main/tracks/dimmer/output";
    internal.param = "output/dmx/1/0/12";
    internal.colorMapAlpha = true;
    internal.takeover = Takeover::PickUp;
    list.push_back(internal);
    Interaction audio = Interaction::made(InteractionSource::Audio);
    audio.id = 5;
    audio.audioLow = 40;
    audio.audioHigh = 180;
    audio.audioFeature = Interaction::AudioFeature::Hit;
    audio.audioSensitivity = 0.7;
    audio.audioGap = 0.12;
    audio.audioInput = true;
    audio.layer = 8;
    audio.param = "flash";
    list.push_back(audio);
    Interaction action = Interaction::made(InteractionSource::Internal);
    action.id = 6;
    action.sourceParam = "control/fader";
    action.mode = InteractionMode::Action;
    action.conditionsAll = false;
    action.conditions = {{ConditionOp::InRange, 0.2, 0.8}, {ConditionOp::NotEqual, 0.5, 1}};
    InteractionConsequence set;
    set.layer = 9;
    set.param = "speed";
    set.value = 2.5;
    set.time = 1.5;
    set.curve = 1;
    InteractionConsequence send;
    send.oscDestination = "10.0.0.2:9000";
    send.oscAddress = "/cue/go";
    send.oscArguments = QJsonArray{"$value", 3, 2.5, "go", true, QJsonValue()};
    action.onTrue = {set, send};
    action.onFalse = {set};
    list.push_back(action);
    return list;
}

InteractionGraph sampleGraph(const Interaction &osc)
{
    using Kind = InteractionGraph::Kind;
    InteractionGraph graph;
    InteractionGraph::Node source{10, Kind::Source, {}};
    source.mapping = 4;
    source.settings.source = InteractionSource::Internal;
    source.settings.sourceParam = "shared";
    source.x = 12;
    source.y = 40;
    source.positioned = true;
    Interaction toA;
    toA.layer = 1;
    toA.param = "a";
    Interaction toB;
    toB.layer = 2;
    toB.param = "b";
    toB.filters = {times(3)};
    InteractionGraph::Node mix{13, Kind::Mix, {}};
    mix.mix = 0.3;
    graph.nodes = {source, {11, Kind::Destination, toA}, {12, Kind::Destination, toB}, mix, {14, Kind::Source, osc}, {15, Kind::Destination, toA}};
    graph.connect(10, 11);
    graph.connect(10, 12);
    graph.connect(10, 13);
    graph.connect(14, 13);
    graph.connect(13, 15);
    return graph;
}

class NoHost : public InteractionHost
{
public:
    bool parameterInfo(quint64, const QString &, ParamInfo *) const override { return false; }
    bool readNumber(quint64, const QString &, double *) const override { return false; }
    bool writeValue(quint64, const QString &, const QVariant &) override { return false; }
};

} // namespace

int main()
{
    const auto list = sample();
    for (const Interaction &it : list) {
        // What pxs-core writes of it is what this layer writes
        check(parsed(pxs::core::interaction::toJson(toCore(it))) == it.toJson(), "pxs-core writes the interaction as this layer does");
        // There and back: nothing lost
        check(fromCore(toCore(it)).toJson() == it.toJson(), "converted there and back, the same interaction");
    }
    const InteractionGraph graph = sampleGraph(list[2]);
    check(parsed(pxs::core::interaction::toJson(toCore(graph))) == graph.toJson(), "pxs-core writes the graph as this layer does");
    check(fromCore(toCore(graph)).toJson() == graph.toJson(), "the graph there and back");
    const InteractionGroup group{7, "Wings", 2};
    check(fromCore(toCore(group)) == group, "a group there and back");

    InteractionEvent e;
    e.source = InteractionSource::Midi;
    e.port = "nanoKONTROL";
    e.channel = 3;
    e.message = MidiMessageKind::PitchBend;
    e.value = 0.25;
    e.color = {{0.1, 0.2, 0.3, 0.4}};
    e.colorComponents = 4;
    const InteractionEvent back = fromCore(toCore(e));
    check(back.source == e.source && back.port == e.port && back.channel == 3 && back.message == e.message && back.value == 0.25 &&
              back.color == e.color && back.colorComponents == 4,
          "an event there and back");

    // A document of this layer read by the runner (pxs-core) and written back the same
    NoHost host;
    InteractionRunner runner(host);
    runner.setInteractions(list, {InteractionGroup{2, "Stage", 0}});
    QString error;
    check(runner.setGraph(graph, &error) && error.isEmpty(), "the graph is taken");
    InteractionRunner reopened(host);
    check(reopened.load(runner.toJson(), &error), "the document reads back");
    check(reopened.toJson() == runner.toJson(), "and writes back the same");
    check(reopened.interactions().size() == list.size() && reopened.graph().nodes.size() == graph.nodes.size(), "everything in it");
    check(!reopened.load("{", &error) && !error.isEmpty() && reopened.interactions().size() == list.size(), "a bad one changes nothing");

    if (failures) std::printf("%d failure(s)\n", failures);
    else std::printf("interaction core: all passed\n");
    return failures ? 1 : 0;
}
