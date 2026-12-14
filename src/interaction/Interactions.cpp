#include <pxs/Convert.h>
#include <QJsonDocument>
#include <tuple>
#include "Interactions.h"
#include "InteractionGraph.h"
#include "Anim.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>

namespace pxs::interaction {

// ---------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------
static const char *const kSources[] = {"keyboard", "midi", "osc", "internal", "audio", "device"};
template <size_t N> static int keyIndex(const char *const (&keys)[N], const QString &k, int def)
{
    for (size_t i = 0; i < N; ++i)
        if (k == QLatin1String(keys[i])) return int(i);
    return def;
}
static const char *const kMidi[] = {"cc", "note", "pitch_bend", "program"};

static const char *const kOps[] = {"eq", "ne", "gt", "ge", "lt", "le", "in", "out"};

QString conditionOpName(ConditionOp op)
{
    switch (op) {
    case ConditionOp::Equal: return QStringLiteral("=");
    case ConditionOp::NotEqual: return QStringLiteral("≠");
    case ConditionOp::Greater: return QStringLiteral(">");
    case ConditionOp::GreaterOrEqual: return QStringLiteral("≥");
    case ConditionOp::Less: return QStringLiteral("<");
    case ConditionOp::LessOrEqual: return QStringLiteral("≤");
    case ConditionOp::InRange: return QStringLiteral("in range");
    case ConditionOp::OutOfRange: return QStringLiteral("out of range");
    }
    return QString();
}


QString interactionSourceName(InteractionSource s)
{
    switch (s) {
    case InteractionSource::Keyboard: return QStringLiteral("Keyboard");
    case InteractionSource::Midi: return QStringLiteral("MIDI");
    case InteractionSource::Osc: return QStringLiteral("OSC");
    case InteractionSource::Internal: return QStringLiteral("Internal");
    case InteractionSource::Audio: return QStringLiteral("Audio");
    case InteractionSource::Device: return QStringLiteral("Device");
    }
    return QString();
}

QString interactionFilterName(InteractionFilter f) { return QString::fromUtf8(pxs::core::filter::name(f)); }

QString interactionFilterKey(InteractionFilter f) { return QString::fromLatin1(pxs::core::filter::key(f)); }

InteractionFilter interactionFilterFromKey(const QString &k, bool *ok)
{
    const auto kind = pxs::core::filter::kindFromKey(k.toStdString());
    if (ok) *ok = kind.has_value();
    return kind.value_or(InteractionFilter::Average);
}

QString mathOpName(MathOp op) { return QString::fromUtf8(pxs::core::filter::name(op)); }

bool mathOpUsesValue(MathOp op) { return pxs::core::filter::usesValue(op); }

double applyMathOp(MathOp op, double x, double a) { return pxs::core::filter::apply(op, x, a); }

QString midiMessageName(MidiMessageKind k)
{
    switch (k) {
    case MidiMessageKind::ControlChange: return QStringLiteral("CC");
    case MidiMessageKind::Note: return QStringLiteral("Note");
    case MidiMessageKind::PitchBend: return QStringLiteral("Pitch Bend");
    case MidiMessageKind::ProgramChange: return QStringLiteral("Program");
    }
    return QString();
}

FilterSetting interactionFilterSetting(InteractionFilter f, int which)
{
    const pxs::core::filter::Setting c = pxs::core::filter::setting(f, which);
    if (!c.name) return FilterSetting{};
    return FilterSetting{QString::fromUtf8(c.name), QString::fromUtf8(c.suffix), c.min, c.max, c.def};
}

QString describeEvent(const InteractionEvent &e)
{
    const auto &[source, channel, message, number, argument, holder] = std::tie(e.source, e.channel, e.message, e.number, e.argument, e.holder);
    const QString address = pxs::convert::fromUtf8(e.address);
    switch (source) {
    case InteractionSource::Keyboard: return QStringLiteral("Key %1").arg(address);
    case InteractionSource::Midi: {
        QString s = QStringLiteral("MIDI · ch %1 · %2").arg(channel).arg(midiMessageName(message));
        if (message != MidiMessageKind::PitchBend) s += QStringLiteral(" %1").arg(number);
        return s;
    }
    case InteractionSource::Osc: return QStringLiteral("OSC %1").arg(address) + (argument ? QStringLiteral(" [%1]").arg(argument) : QString());
    case InteractionSource::Internal: return QStringLiteral("Internal");
    case InteractionSource::Audio: return QStringLiteral("Audio");
    case InteractionSource::Device: return QStringLiteral("Device %1 %2").arg(holder).arg(address);
    }
    return QString();
}

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------
static void addHolders(const Interaction &it, std::set<std::uint64_t> &out)
{
    for (const std::uint64_t id : {it.holder, it.sourceHolder})
        if (id) out.insert(id);
    for (const auto *list : {&it.onTrue, &it.onFalse})
        for (const auto &consequence : *list)
            if (consequence.holder) out.insert(consequence.holder);
    for (const Interaction &input : it.xyInputs) addHolders(input, out);
}

std::set<std::uint64_t> referencedHolders(const std::vector<Interaction> &interactions)
{
    std::set<std::uint64_t> out;
    for (const Interaction &it : interactions) addHolders(it, out);
    return out;
}

std::set<std::uint64_t> referencedHolders(const InteractionGraph &graph)
{
    std::set<std::uint64_t> out;
    for (const auto &node : graph.nodes) addHolders(node.settings, out);
    return out;
}

QString interactionLabel(const Interaction &it)
{
    using pxs::convert::fromUtf8;
    const auto &[name, source, key, midiChannel, midiMessage, midiNumber, oscAddress, sourcePath, audioFeature, audioLow, audioHigh, audioInput, id] =
        std::tie(it.name, it.source, it.key, it.midiChannel, it.midiMessage, it.midiNumber, it.oscAddress, it.sourcePath, it.audioFeature, it.audioLow, it.audioHigh, it.audioInput, it.id);
    using AudioFeature = pxs::core::interaction::AudioFeature;
    if (!name.empty()) return fromUtf8(name);
    switch (source) {
    case InteractionSource::Keyboard: return key.empty() ? QStringLiteral("Key") : QStringLiteral("Key %1").arg(fromUtf8(key));
    case InteractionSource::Midi:
        return QStringLiteral("MIDI %1 %2%3")
            .arg(midiChannel ? QStringLiteral("ch %1").arg(midiChannel) : QStringLiteral("any ch"), midiMessageName(midiMessage),
                 midiMessage == MidiMessageKind::PitchBend ? QString() : QStringLiteral(" %1").arg(midiNumber));
    case InteractionSource::Osc: return oscAddress.empty() ? QStringLiteral("OSC") : QStringLiteral("OSC %1").arg(fromUtf8(oscAddress));
    case InteractionSource::Internal: return QStringLiteral("Internal %1").arg(id);
    case InteractionSource::Device: return sourcePath.empty() ? QStringLiteral("Device") : QStringLiteral("Device %1").arg(fromUtf8(sourcePath));
    case InteractionSource::Audio: {
        const QString what = audioFeature==AudioFeature::Band ? QStringLiteral("%1–%2 Hz").arg(audioLow,0,'f',0).arg(audioHigh,0,'f',0) : audioFeature==AudioFeature::Level ? QStringLiteral("level") : audioFeature==AudioFeature::Hit ? QStringLiteral("hits %1–%2 Hz").arg(audioLow,0,'f',0).arg(audioHigh,0,'f',0) : QStringLiteral("attacks");
        return (audioInput ? QStringLiteral("Audio in ") : QStringLiteral("Audio ")) + what;
    }
    }
    return QString();
}

static const char *const kNotState[] = {
    "id",           "name",           "source",          "key",         "port",         "channel",
    "message",      "number",         "address",         "argument",    "source_layer", "source_param", "source_device",
    "audio_low",    "audio_high",     "audio_feature",   "audio_input",
    "layer",       "param",        "mode",
    "conditions",   "conditions_all", "if_true",         "if_false"}; // an Action's: its definition

QJsonObject interactionStateJson(const Interaction &it)
{
    QJsonObject o = interactionToJson(it);
    for (const char *k : kNotState) o.remove(QLatin1String(k));
    o.remove("xy_y"); // source definitions remain unchanged during snapshot recall
    if (!it.xyInputs.empty()) o["xy_y_state"] = interactionStateJson(it.xyInputs.front());
    return o;
}

void applyInteractionState(Interaction &it, const QJsonObject &state)
{
    QJsonObject kept;
    for (auto k = state.begin(); k != state.end(); ++k) {
        bool keep = true;
        for (const char *n : kNotState) keep = keep && k.key() != QLatin1String(n);
        if (keep && k.key() != QLatin1String("xy_y") && k.key() != QLatin1String("xy_y_state")) kept[k.key()] = k.value();
    }
    it = interactionFromJson(mergedJson(interactionToJson(it), kept), it);
    if (!it.xyInputs.empty() && state.contains("xy_y_state")) applyInteractionState(it.xyInputs.front(), state.value("xy_y_state").toObject());
}

// ---------------------------------------------------------------------------
// The filters
// ---------------------------------------------------------------------------
static QJsonArray curveToJson(const std::vector<pxs::core::timeline::Key> &curve)
{
    QJsonArray keys;
    for (const pxs::core::timeline::Key &k : curve) {
        QJsonObject kj{{"t", k.t}, {"v", k.v}, {"curve", k.curve}};
        if (k.hasIn()) kj["in"] = QJsonArray{k.inDt, k.inDv};
        if (k.hasOut()) kj["out"] = QJsonArray{k.outDt, k.outDv};
        keys.append(kj);
    }
    return keys;
}

static std::vector<pxs::core::timeline::Key> curveFromJson(const QJsonArray &a)
{
    std::vector<pxs::core::timeline::Key> curve;
    for (const QJsonValue &v : a) {
        const QJsonObject kj = v.toObject();
        pxs::core::timeline::Key k;
        k.t = std::clamp(kj.value("t").toDouble(), 0.0, 1.0);
        k.v = kj.value("v").toDouble();
        k.curve = kj.value("curve").toInt(0);
        const QJsonArray in = kj.value("in").toArray(), out = kj.value("out").toArray();
        k.inDt = in.at(0).toDouble(0);
        k.inDv = in.at(1).toDouble(0);
        k.outDt = out.at(0).toDouble(0);
        k.outDv = out.at(1).toDouble(0);
        curve.push_back(k);
    }
    std::sort(curve.begin(), curve.end(), [](const pxs::core::timeline::Key &x, const pxs::core::timeline::Key &y) { return x.t < y.t; });
    if (curve.empty()) curve = straightCurve();
    return curve;
}

std::pair<double, double> interactionStageSpan(const pxs::core::interaction::Stage &stage, std::pair<double, double> input)
{
    if (!stage.enabled) return input;
    switch (stage.kind) {
    case InteractionFilter::Remap: return {std::min(stage.c, stage.d), std::max(stage.c, stage.d)};
    case InteractionFilter::Clamp: return {std::min(stage.a, stage.b), std::max(stage.a, stage.b)};
    case InteractionFilter::Curve:
    case InteractionFilter::Steps:
    case InteractionFilter::Threshold:
    case InteractionFilter::Toggle:
    case InteractionFilter::PulseDetection:
    case InteractionFilter::Envelope:
    case InteractionFilter::Speed:
    case InteractionFilter::Physics: return {0.0, 1.0};
    default: return input;
    }
}

QString interactionStageName(const pxs::core::interaction::Stage &stage)
{
    return stage.name.empty() ? interactionFilterName(stage.kind) : QString::fromStdString(stage.name);
}

QJsonObject interactionStageToJson(const pxs::core::interaction::Stage &stage)
{
    QJsonObject o{{"type", interactionFilterKey(stage.kind)}};
    if (!stage.name.empty()) o["name"] = QString::fromStdString(stage.name);
    if (!stage.enabled) o["enabled"] = false;
    for (int w = 0; w < kFilterSettingCount; ++w)
        if (!interactionFilterSetting(stage.kind, w).name.isEmpty()) o[QString(QChar('a' + w))] = stage.value(w);
    if (stage.kind == InteractionFilter::Math) o["op"] = QString::fromLatin1(pxs::core::filter::key(stage.op));
    if (stage.kind == InteractionFilter::Curve) o["curve"] = curveToJson(stage.curve);
    if (stage.kind == InteractionFilter::Envelope && !stage.adsrControl.empty()) o["adsr_control"] = QString::fromStdString(stage.adsrControl);
    return o;
}

pxs::core::interaction::Stage interactionStageFromJson(const QJsonObject &o)
{
    pxs::core::interaction::Stage s = pxs::core::interaction::Stage::made(interactionFilterFromKey(o.value("type").toString()));
    s.name = o.value("name").toString().trimmed().toStdString();
    s.enabled = o.value("enabled").toBool(true);
    for (int w = 0; w < kFilterSettingCount; ++w) {
        const double v = o.value(QString(QChar('a' + w))).toDouble(s.value(w));
        if (std::isfinite(v)) s.value(w) = v;
    }
    s.op = pxs::core::filter::mathOpFromKey(o.value("op").toString().toStdString()).value_or(MathOp::Multiply);
    if (s.kind == InteractionFilter::Curve) s.curve = curveFromJson(o.value("curve").toArray());
    if (s.kind == InteractionFilter::Envelope) s.adsrControl = o.value("adsr_control").toString().toStdString();
    return s;
}

QJsonArray interactionFiltersToJson(const std::vector<pxs::core::interaction::Stage> &filters)
{
    QJsonArray a;
    for (const pxs::core::interaction::Stage &s : filters) a.append(interactionStageToJson(s));
    return a;
}

std::vector<pxs::core::interaction::Stage> interactionFiltersFromJson(const QJsonObject &o)
{
    std::vector<pxs::core::interaction::Stage> out;
    for (const QJsonValue &v : o.value("filters").toArray())
        if (v.isObject()) out.push_back(interactionStageFromJson(v.toObject()));
    return out;
}

QJsonObject mergedJson(QJsonObject base, const QJsonObject &over)
{
    for (auto it = over.begin(); it != over.end(); ++it) base[it.key()] = it.value();
    return base;
}

std::vector<pxs::core::timeline::Key> straightCurve()
{
    pxs::core::timeline::Key a, b;
    a.t = 0;
    a.v = 0;
    b.t = 1;
    b.v = 1;
    return {a, b};
}

QJsonObject interactionGroupToJson(const InteractionGroup &g)
{
    QJsonObject o{{"id", QString::number(g.id)}, {"name", pxs::convert::fromUtf8(g.name)}};
    if (g.parent) o["parent"] = QString::number(g.parent);
    return o;
}

InteractionGroup interactionGroupFromJson(const QJsonObject &o)
{
    InteractionGroup g;
    g.id = o.value("id").toString().toULongLong();
    g.name = pxs::convert::toUtf8(o.value("name").toString());
    g.parent = o.value("parent").toString().toULongLong();
    return g;
}

QJsonObject interactionToJson(const Interaction &it)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(pxs::core::interaction::toJson(it))).object();
}

Interaction interactionFromJson(const QJsonObject &o, const Interaction &fallback)
{
    const auto parsed = pxs::core::interaction::interactionFromJson(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString());
    return parsed ? *parsed : fallback;
}

QJsonObject interactionGraphToJson(const InteractionGraph &graph)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(pxs::core::interaction::toJson(graph))).object();
}

bool interactionGraphFromJson(const QJsonObject &json, InteractionGraph *result, QString *error)
{
    std::string why;
    auto parsed = pxs::core::interaction::graphFromJson(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString(), &why);
    if (!parsed || !result) {
        if (error) *error = why.empty() ? QStringLiteral("Invalid graph document") : pxs::convert::fromUtf8(why);
        return false;
    }
    *result = std::move(*parsed);
    return true;
}


} // namespace pxs::interaction
