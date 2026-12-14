// The interactions of this layer and pxs-core's, field by field (pxs/InteractionCore.h)
#include <pxs/InteractionCore.h>

#include <pxs/Convert.h>

#include <QJsonDocument>

namespace pxs::interaction {

using pxs::convert::fromUtf8;
using pxs::convert::toUtf8;

// The same numbers on both sides: a change on one side breaks the build here, never a file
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

// ---- an interaction

core::Interaction toCore(const Interaction &it)
{
    core::Interaction c;
    c.id = it.id;
    c.name = toUtf8(it.name);
    c.group = it.group;
    c.enabled = it.enabled;
    c.source = it.source;
    c.key = toUtf8(it.key);
    c.midiPort = toUtf8(it.midiPort);
    c.midiChannel = it.midiChannel;
    c.midiMessage = it.midiMessage;
    c.midiNumber = it.midiNumber;
    c.oscAddress = toUtf8(it.oscAddress);
    c.oscArgument = it.oscArgument;
    c.sourceHolder = it.sourceLayer;
    c.sourcePath = toUtf8(it.sourceParam);
    c.audioLow = it.audioLow;
    c.audioHigh = it.audioHigh;
    c.audioFeature = it.audioFeature;
    c.audioSensitivity = it.audioSensitivity;
    c.audioGap = it.audioGap;
    c.audioInput = it.audioInput;
    c.holder = it.layer;
    c.path = toUtf8(it.param);
    c.colorMapAlpha = it.colorMapAlpha;
    for (const Interaction &y : it.xyInputs) c.xyInputs.push_back(toCore(y));
    c.mode = it.mode;
    c.conditions = it.conditions;
    c.conditionsAll = it.conditionsAll;
    c.onTrue = it.onTrue;
    c.onFalse = it.onFalse;
    c.master = it.master;
    c.sharedFilters = it.sharedFilters;
    c.filters = it.filters;
    c.takeover = it.takeover;
    return c;
}

Interaction fromCore(const core::Interaction &c)
{
    Interaction it;
    it.id = c.id;
    it.name = fromUtf8(c.name);
    it.group = c.group;
    it.enabled = c.enabled;
    it.source = c.source;
    it.key = fromUtf8(c.key);
    it.midiPort = fromUtf8(c.midiPort);
    it.midiChannel = c.midiChannel;
    it.midiMessage = c.midiMessage;
    it.midiNumber = c.midiNumber;
    it.oscAddress = fromUtf8(c.oscAddress);
    it.oscArgument = c.oscArgument;
    it.sourceLayer = c.sourceHolder;
    it.sourceParam = fromUtf8(c.sourcePath);
    it.audioLow = c.audioLow;
    it.audioHigh = c.audioHigh;
    it.audioFeature = c.audioFeature;
    it.audioSensitivity = c.audioSensitivity;
    it.audioGap = c.audioGap;
    it.audioInput = c.audioInput;
    it.layer = c.holder;
    it.param = fromUtf8(c.path);
    it.colorMapAlpha = c.colorMapAlpha;
    for (const core::Interaction &y : c.xyInputs) it.xyInputs.push_back(fromCore(y));
    it.mode = c.mode;
    it.conditions = c.conditions;
    it.conditionsAll = c.conditionsAll;
    it.onTrue = c.onTrue;
    it.onFalse = c.onFalse;
    it.master = c.master;
    it.sharedFilters = c.sharedFilters;
    it.filters = c.filters;
    it.takeover = c.takeover;
    return it;
}

// ---- an event, a group, a graph, the levels, the flux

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

bool pxs::interaction::InteractionGraph::compile(std::vector<size_t> *order, QString *error) const
{
    using namespace pxs::interaction;
    std::string message;
    const bool ok = toCore(*this).compile(order, error ? &message : nullptr);
    if (error) *error = QString::fromStdString(message);
    return ok;
}
