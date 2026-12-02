// The interactions of this layer and pxs-core's, field by field (pxs/InteractionCore.h)
#include <pxs/InteractionCore.h>

#include <pxs/Convert.h>

#include <QJsonDocument>

namespace pxs::interaction {

using pxs::convert::fromUtf8;
using pxs::convert::toUtf8;

// The same numbers on both sides: a change on one side breaks the build here, never a file
static_assert(int(InteractionSource::Keyboard) == int(core::Source::Keyboard) && int(InteractionSource::Midi) == int(core::Source::Midi) &&
              int(InteractionSource::Osc) == int(core::Source::Osc) && int(InteractionSource::Internal) == int(core::Source::Internal) &&
              int(InteractionSource::Audio) == int(core::Source::Audio) && int(InteractionSource::Device) == int(core::Source::Device) &&
              kInteractionSourceCount == core::kSourceCount);
static_assert(int(MidiMessageKind::ControlChange) == int(core::MidiKind::ControlChange) && int(MidiMessageKind::Note) == int(core::MidiKind::Note) &&
              int(MidiMessageKind::PitchBend) == int(core::MidiKind::PitchBend) &&
              int(MidiMessageKind::ProgramChange) == int(core::MidiKind::ProgramChange));
static_assert(int(Takeover::PickUp) == int(core::Takeover::PickUp) && int(Takeover::Jump) == int(core::Takeover::Jump));
static_assert(int(InteractionMode::Mapping) == int(core::Mode::Mapping) && int(InteractionMode::Action) == int(core::Mode::Action));
static_assert(int(ConditionOp::Equal) == int(core::ConditionOp::Equal) && int(ConditionOp::NotEqual) == int(core::ConditionOp::NotEqual) &&
              int(ConditionOp::Greater) == int(core::ConditionOp::Greater) &&
              int(ConditionOp::GreaterOrEqual) == int(core::ConditionOp::GreaterOrEqual) && int(ConditionOp::Less) == int(core::ConditionOp::Less) &&
              int(ConditionOp::LessOrEqual) == int(core::ConditionOp::LessOrEqual) && int(ConditionOp::InRange) == int(core::ConditionOp::InRange) &&
              int(ConditionOp::OutOfRange) == int(core::ConditionOp::OutOfRange) && kConditionOpCount == core::kConditionOpCount);
static_assert(int(Interaction::AudioFeature::Band) == int(core::AudioFeature::Band) &&
              int(Interaction::AudioFeature::Level) == int(core::AudioFeature::Level) &&
              int(Interaction::AudioFeature::Onset) == int(core::AudioFeature::Onset) &&
              int(Interaction::AudioFeature::Hit) == int(core::AudioFeature::Hit));
static_assert(int(InteractionGraph::Kind::Source) == int(core::Graph::Kind::Source) &&
              int(InteractionGraph::Kind::Filter) == int(core::Graph::Kind::Filter) &&
              int(InteractionGraph::Kind::Destination) == int(core::Graph::Kind::Destination) &&
              int(InteractionGraph::Kind::Add) == int(core::Graph::Kind::Add) && int(InteractionGraph::Kind::Maximum) == int(core::Graph::Kind::Maximum) &&
              int(InteractionGraph::Kind::Multiply) == int(core::Graph::Kind::Multiply) &&
              int(InteractionGraph::Kind::Minimum) == int(core::Graph::Kind::Minimum) && int(InteractionGraph::Kind::Mix) == int(core::Graph::Kind::Mix) &&
              int(InteractionGraph::Kind::Select) == int(core::Graph::Kind::Select));
static_assert(int(ParamInfo::Type::Float) == int(core::Info::Type::Float) && int(ParamInfo::Type::Int) == int(core::Info::Type::Int) &&
              int(ParamInfo::Type::Bool) == int(core::Info::Type::Bool) && int(ParamInfo::Type::Choice) == int(core::Info::Type::Choice) &&
              int(ParamInfo::Type::Text) == int(core::Info::Type::Text) && int(ParamInfo::Type::Trigger) == int(core::Info::Type::Trigger));
static_assert(int(ParamInfo::Read) == int(core::Info::Read) && int(ParamInfo::Write) == int(core::Info::Write));
static_assert(onset::kBands == core::onset::kBands && onset::kHistory == core::onset::kHistory && onset::kHop == core::onset::kHop);

// ---- a stage, a consequence, a condition

core::Stage toCore(const InteractionStage &s)
{
    core::Stage c;
    c.kind = s.kind;
    c.enabled = s.enabled;
    c.a = s.a;
    c.b = s.b;
    c.c = s.c;
    c.d = s.d;
    c.op = s.op;
    c.curve = s.curve.keys; // AnimKey is pxs-core's timeline key
    c.name = toUtf8(s.name);
    c.adsrControl = toUtf8(s.adsrControl);
    return c;
}

InteractionStage fromCore(const core::Stage &c)
{
    InteractionStage s;
    s.kind = c.kind;
    s.enabled = c.enabled;
    s.a = c.a;
    s.b = c.b;
    s.c = c.c;
    s.d = c.d;
    s.op = c.op;
    s.curve = AnimTrack{};
    s.curve.keys = c.curve;
    s.name = fromUtf8(c.name);
    s.adsrControl = fromUtf8(c.adsrControl);
    return s;
}

core::Consequence toCore(const InteractionConsequence &q)
{
    core::Consequence c;
    c.holder = q.layer;
    c.path = toUtf8(q.param);
    c.value = q.value;
    c.time = q.time;
    c.curve = q.curve;
    c.oscDestination = toUtf8(q.oscDestination);
    c.oscAddress = toUtf8(q.oscAddress);
    c.oscArguments = q.oscArguments.isEmpty() ? std::string() : QJsonDocument(q.oscArguments).toJson(QJsonDocument::Compact).toStdString();
    return c;
}

InteractionConsequence fromCore(const core::Consequence &c)
{
    InteractionConsequence q;
    q.layer = c.holder;
    q.param = fromUtf8(c.path);
    q.value = c.value;
    q.time = c.time;
    q.curve = c.curve;
    q.oscDestination = fromUtf8(c.oscDestination);
    q.oscAddress = fromUtf8(c.oscAddress);
    if (!c.oscArguments.empty()) q.oscArguments = QJsonDocument::fromJson(QByteArray::fromStdString(c.oscArguments)).array();
    return q;
}

core::Condition toCore(const InteractionCondition &c) { return {core::ConditionOp(int(c.op)), c.a, c.b}; }
InteractionCondition fromCore(const core::Condition &c) { return {ConditionOp(int(c.op)), c.a, c.b}; }

// ---- an interaction

core::Interaction toCore(const Interaction &it)
{
    core::Interaction c;
    c.id = it.id;
    c.name = toUtf8(it.name);
    c.group = it.group;
    c.enabled = it.enabled;
    c.source = core::Source(int(it.source));
    c.key = toUtf8(it.key);
    c.midiPort = toUtf8(it.midiPort);
    c.midiChannel = it.midiChannel;
    c.midiMessage = core::MidiKind(int(it.midiMessage));
    c.midiNumber = it.midiNumber;
    c.oscAddress = toUtf8(it.oscAddress);
    c.oscArgument = it.oscArgument;
    c.sourceHolder = it.sourceLayer;
    c.sourcePath = toUtf8(it.sourceParam);
    c.audioLow = it.audioLow;
    c.audioHigh = it.audioHigh;
    c.audioFeature = core::AudioFeature(int(it.audioFeature));
    c.audioSensitivity = it.audioSensitivity;
    c.audioGap = it.audioGap;
    c.audioInput = it.audioInput;
    c.holder = it.layer;
    c.path = toUtf8(it.param);
    c.colorMapAlpha = it.colorMapAlpha;
    for (const Interaction &y : it.xyInputs) c.xyInputs.push_back(toCore(y));
    c.mode = core::Mode(int(it.mode));
    for (const InteractionCondition &k : it.conditions) c.conditions.push_back(toCore(k));
    c.conditionsAll = it.conditionsAll;
    for (const InteractionConsequence &q : it.onTrue) c.onTrue.push_back(toCore(q));
    for (const InteractionConsequence &q : it.onFalse) c.onFalse.push_back(toCore(q));
    c.master = it.master;
    for (const InteractionStage &s : it.sharedFilters) c.sharedFilters.push_back(toCore(s));
    for (const InteractionStage &s : it.filters) c.filters.push_back(toCore(s));
    c.takeover = core::Takeover(int(it.takeover));
    return c;
}

Interaction fromCore(const core::Interaction &c)
{
    Interaction it;
    it.id = c.id;
    it.name = fromUtf8(c.name);
    it.group = c.group;
    it.enabled = c.enabled;
    it.source = InteractionSource(int(c.source));
    it.key = fromUtf8(c.key);
    it.midiPort = fromUtf8(c.midiPort);
    it.midiChannel = c.midiChannel;
    it.midiMessage = MidiMessageKind(int(c.midiMessage));
    it.midiNumber = c.midiNumber;
    it.oscAddress = fromUtf8(c.oscAddress);
    it.oscArgument = c.oscArgument;
    it.sourceLayer = c.sourceHolder;
    it.sourceParam = fromUtf8(c.sourcePath);
    it.audioLow = c.audioLow;
    it.audioHigh = c.audioHigh;
    it.audioFeature = Interaction::AudioFeature(int(c.audioFeature));
    it.audioSensitivity = c.audioSensitivity;
    it.audioGap = c.audioGap;
    it.audioInput = c.audioInput;
    it.layer = c.holder;
    it.param = fromUtf8(c.path);
    it.colorMapAlpha = c.colorMapAlpha;
    for (const core::Interaction &y : c.xyInputs) it.xyInputs.push_back(fromCore(y));
    it.mode = InteractionMode(int(c.mode));
    for (const core::Condition &k : c.conditions) it.conditions.push_back(fromCore(k));
    it.conditionsAll = c.conditionsAll;
    for (const core::Consequence &q : c.onTrue) it.onTrue.push_back(fromCore(q));
    for (const core::Consequence &q : c.onFalse) it.onFalse.push_back(fromCore(q));
    it.master = c.master;
    for (const core::Stage &s : c.sharedFilters) it.sharedFilters.push_back(fromCore(s));
    for (const core::Stage &s : c.filters) it.filters.push_back(fromCore(s));
    it.takeover = Takeover(int(c.takeover));
    return it;
}

// ---- an event, a group, a graph, the levels, the flux

core::Event toCore(const InteractionEvent &e)
{
    core::Event c;
    c.source = core::Source(int(e.source));
    c.address = toUtf8(e.address);
    c.port = toUtf8(e.port);
    c.channel = e.channel;
    c.message = core::MidiKind(int(e.message));
    c.number = e.number;
    c.argument = e.argument;
    c.value = e.value;
    c.color = e.color;
    c.colorComponents = e.colorComponents;
    c.holder = e.holder;
    return c;
}

InteractionEvent fromCore(const core::Event &c)
{
    InteractionEvent e;
    e.source = InteractionSource(int(c.source));
    e.address = fromUtf8(c.address);
    e.port = fromUtf8(c.port);
    e.channel = c.channel;
    e.message = MidiMessageKind(int(c.message));
    e.number = c.number;
    e.argument = c.argument;
    e.value = c.value;
    e.color = c.color;
    e.colorComponents = c.colorComponents;
    e.holder = c.holder;
    return e;
}

core::Group toCore(const InteractionGroup &g) { return {g.id, toUtf8(g.name), g.parent}; }
InteractionGroup fromCore(const core::Group &g) { return {g.id, fromUtf8(g.name), g.parent}; }

core::Graph toCore(const InteractionGraph &g)
{
    core::Graph c;
    for (const InteractionGraph::Node &n : g.nodes) {
        core::Graph::Node node;
        node.id = n.id;
        node.kind = core::Graph::Kind(int(n.kind));
        node.settings = toCore(n.settings);
        node.mix = n.mix;
        node.selectedInput = n.selectedInput;
        node.x = n.x;
        node.y = n.y;
        node.positioned = n.positioned;
        node.mapping = n.mapping;
        c.nodes.push_back(std::move(node));
    }
    for (const InteractionGraph::Edge &e : g.edges) c.edges.push_back({e.from, e.to, e.port});
    return c;
}

InteractionGraph fromCore(const core::Graph &c)
{
    InteractionGraph g;
    for (const core::Graph::Node &n : c.nodes) {
        InteractionGraph::Node node;
        node.id = n.id;
        node.kind = InteractionGraph::Kind(int(n.kind));
        node.settings = fromCore(n.settings);
        node.mix = n.mix;
        node.selectedInput = n.selectedInput;
        node.x = n.x;
        node.y = n.y;
        node.positioned = n.positioned;
        node.mapping = n.mapping;
        g.nodes.push_back(std::move(node));
    }
    for (const core::Graph::Edge &e : c.edges) g.edges.push_back({e.from, e.to, e.port});
    return g;
}

InteractionTelemetry fromCore(const core::Telemetry &c)
{
    InteractionTelemetry t;
    t.id = c.id;
    t.input = c.input;
    t.output = c.output;
    t.curveInput = c.curveInput;
    t.yInput = c.yInput;
    t.yOutput = c.yOutput;
    t.yCurveInput = c.yCurveInput;
    t.hasY = c.hasY;
    t.met = c.met;
    t.stages = c.stages;
    t.yStages = c.yStages;
    return t;
}

core::OnsetFlux toCore(const OnsetFlux &f)
{
    core::OnsetFlux c;
    c.newest = f.newest;
    c.rate = f.rate;
    c.flux = f.flux;
    return c;
}

core::Info toCore(const ParamInfo &info)
{
    core::Info c;
    c.type = core::Info::Type(int(info.type));
    c.access = info.access;
    c.min = info.min;
    c.max = info.max;
    c.step = info.step;
    for (const QString &k : info.choices) c.choices.push_back(toUtf8(k));
    c.colorComponent = info.colorComponent;
    c.pointComponent = info.pointComponent;
    return c;
}

QVariant toVariant(const pxs::core::Value &v)
{
    if (v.isNil()) return {};
    if (const bool *b = v.get<bool>()) return *b;
    if (const std::string *s = v.get<std::string>()) return fromUtf8(*s);
    return v.number().value_or(0);
}

} // namespace pxs::interaction

bool InteractionGraph::compile(std::vector<size_t> *order, QString *error) const
{
    using namespace pxs::interaction;
    std::string message;
    const bool ok = toCore(*this).compile(order, error ? &message : nullptr);
    if (error) *error = QString::fromStdString(message);
    return ok;
}
