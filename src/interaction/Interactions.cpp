#include <pxs/Convert.h>
#include <QJsonDocument>
#include <tuple>
#include "Interactions.h"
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


bool Interaction::movesOverTime() const
{
    return std::any_of(filters.begin(), filters.end(), [](const pxs::core::interaction::Stage &f) {
        return f.enabled && f.kind != InteractionFilter::Curve && f.kind != InteractionFilter::Math &&
               f.kind != InteractionFilter::Clamp && f.kind != InteractionFilter::Steps && f.kind != InteractionFilter::Threshold;
    });
}

bool Interaction::conditionsMet(double x) const
{
    if (conditions.empty()) return true;
    if (conditionsAll) return std::all_of(conditions.begin(), conditions.end(), [x](const auto &c) { return c.test(x); });
    return std::any_of(conditions.begin(), conditions.end(), [x](const auto &c) { return c.test(x); });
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
bool Interaction::matches(const InteractionEvent &event) const
{
    if (event.source != source) return false;
    const auto &e = event;
    const QString address = pxs::convert::fromUtf8(e.address), port = pxs::convert::fromUtf8(e.port);
    switch (source) {
    case InteractionSource::Keyboard: return !key.isEmpty() && address.compare(key, Qt::CaseInsensitive) == 0;
    case InteractionSource::Midi:
        if (!midiPort.isEmpty() && port != midiPort) return false;
        if (midiChannel && e.channel != midiChannel) return false;
        if (e.message != midiMessage) return false;
        return midiMessage == MidiMessageKind::PitchBend || e.number == midiNumber;
    case InteractionSource::Osc: return !oscAddress.isEmpty() && address == oscAddress && e.argument == oscArgument;
    case InteractionSource::Device: return sourceLayer && e.holder == sourceLayer && !sourceParam.isEmpty() && address == sourceParam;
    case InteractionSource::Audio:
    case InteractionSource::Internal: return false; // read from the show each frame, not sent
    }
    return false;
}

QString Interaction::label() const
{
    if (!name.isEmpty()) return name;
    switch (source) {
    case InteractionSource::Keyboard: return key.isEmpty() ? QStringLiteral("Key") : QStringLiteral("Key %1").arg(key);
    case InteractionSource::Midi:
        return QStringLiteral("MIDI %1 %2%3")
            .arg(midiChannel ? QStringLiteral("ch %1").arg(midiChannel) : QStringLiteral("any ch"), midiMessageName(midiMessage),
                 midiMessage == MidiMessageKind::PitchBend ? QString() : QStringLiteral(" %1").arg(midiNumber));
    case InteractionSource::Osc: return oscAddress.isEmpty() ? QStringLiteral("OSC") : QStringLiteral("OSC %1").arg(oscAddress);
    case InteractionSource::Internal: return QStringLiteral("Internal %1").arg(id);
    case InteractionSource::Device: return sourceParam.isEmpty() ? QStringLiteral("Device") : QStringLiteral("Device %1").arg(sourceParam);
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

QJsonObject Interaction::stateJson() const
{
    QJsonObject o = toJson();
    for (const char *k : kNotState) o.remove(QLatin1String(k));
    o.remove("xy_y"); // source definitions remain unchanged during snapshot recall
    if (!xyInputs.empty()) o["xy_y_state"] = xyInputs.front().stateJson();
    return o;
}

void Interaction::applyState(const QJsonObject &state)
{
    QJsonObject kept;
    for (auto it = state.begin(); it != state.end(); ++it) {
        bool keep = true;
        for (const char *k : kNotState) keep = keep && it.key() != QLatin1String(k);
        if (keep && it.key() != QLatin1String("xy_y") && it.key() != QLatin1String("xy_y_state")) kept[it.key()] = it.value();
    }
    *this = fromJson(merged(toJson(), kept));
    if (!xyInputs.empty() && state.contains("xy_y_state")) xyInputs.front().applyState(state.value("xy_y_state").toObject());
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
    if (curve.empty()) curve = Interaction::straightCurve();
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

QJsonArray Interaction::filtersToJson(const std::vector<pxs::core::interaction::Stage> &filters)
{
    QJsonArray a;
    for (const pxs::core::interaction::Stage &s : filters) a.append(interactionStageToJson(s));
    return a;
}

std::vector<pxs::core::interaction::Stage> Interaction::filtersFromJson(const QJsonObject &o)
{
    std::vector<pxs::core::interaction::Stage> out;
    for (const QJsonValue &v : o.value("filters").toArray())
        if (v.isObject()) out.push_back(interactionStageFromJson(v.toObject()));
    return out;
}

QJsonObject Interaction::merged(QJsonObject base, const QJsonObject &over)
{
    for (auto it = over.begin(); it != over.end(); ++it) base[it.key()] = it.value();
    return base;
}

std::vector<pxs::core::timeline::Key> Interaction::straightCurve()
{
    pxs::core::timeline::Key a, b;
    a.t = 0;
    a.v = 0;
    b.t = 1;
    b.v = 1;
    return {a, b};
}

Interaction Interaction::made(InteractionSource s)
{
    Interaction it;
    it.source = s;
    // A fader or a knob: it waits to meet the value (pick-up); a key, a link: it sets it
    it.takeover = s == InteractionSource::Midi || s == InteractionSource::Osc ? Takeover::PickUp : Takeover::Jump;
    return it;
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

QJsonObject Interaction::toJson() const
{
    QJsonObject o;
    o["id"] = QString::number(id); // ids are strings in files
    if (!name.isEmpty()) o["name"] = name;
    if (group) o["group"] = QString::number(group);
    o["enabled"] = enabled;
    o["source"] = kSources[int(source)];
    switch (source) {
    case InteractionSource::Keyboard: o["key"] = key; break;
    case InteractionSource::Midi:
        if (!midiPort.isEmpty()) o["port"] = midiPort;
        o["channel"] = midiChannel;
        o["message"] = kMidi[int(midiMessage)];
        o["number"] = midiNumber;
        break;
    case InteractionSource::Osc:
        o["address"] = oscAddress;
        o["argument"] = oscArgument;
        break;
    case InteractionSource::Internal:
        o["source_layer"] = QString::number(sourceLayer);
        o["source_param"] = sourceParam;
        break;
    case InteractionSource::Device:
        o["source_device"] = QString::number(sourceLayer);
        o["source_param"] = sourceParam;
        break;
    case InteractionSource::Audio:
        o["audio_low"] = audioLow;
        o["audio_high"] = audioHigh;
        o["audio_feature"] = int(audioFeature);
        o["audio_input"] = audioInput;
        if (audioFeature == AudioFeature::Hit) {
            o["audio_sensitivity"] = audioSensitivity;
            o["audio_gap"] = audioGap;
        }
        break;
    }
    o["layer"] = QString::number(layer);
    o["param"] = param;
    o["color_map_alpha"] = colorMapAlpha;
    if (!xyInputs.empty()) {
        Interaction y = xyInputs.front();
        y.xyInputs.clear();
        o["xy_y"] = y.toJson();
    }
    o["master"] = master;
    o["filters"] = filtersToJson(filters);
    if (!sharedFilters.empty()) o["shared_filters"] = filtersToJson(sharedFilters);
    o["takeover"] = takeover == Takeover::PickUp ? "pickup" : "jump";
    if (isAction()) {
        o["mode"] = QStringLiteral("action");
        QJsonArray conds;
        for (const InteractionCondition &c : conditions)
            conds.append(QJsonObject{{"op", kOps[std::clamp(int(c.op), 0, kConditionOpCount - 1)]}, {"a", c.a}, {"b", c.b}});
        o["conditions"] = conds;
        o["conditions_all"] = conditionsAll;
        auto list = [](const std::vector<InteractionConsequence> &v) {
            QJsonArray a;
            for (const InteractionConsequence &c : v) {
                if (c.sendsOsc())
                    a.append(QJsonObject{{"osc_destination", pxs::convert::fromUtf8(c.oscDestination)}, {"osc_address", pxs::convert::fromUtf8(c.oscAddress)},
                                         {"osc_arguments", c.oscArguments.empty() ? QJsonArray() : QJsonDocument::fromJson(QByteArray::fromStdString(c.oscArguments)).array()}});
                else
                    a.append(QJsonObject{{"layer", QString::number(c.holder)}, {"param", pxs::convert::fromUtf8(c.path)}, {"value", c.value},
                                         {"time", c.time}, {"curve", c.curve}});
            }
            return a;
        };
        o["if_true"] = list(onTrue);
        o["if_false"] = list(onFalse);
    }
    return o;
}

Interaction Interaction::fromJson(const QJsonObject &o)
{
    Interaction it;
    it.id = o.value("id").toString().toULongLong();
    it.name = o.value("name").toString();
    it.group = o.value("group").toString().toULongLong();
    it.enabled = o.value("enabled").toBool(true);
    it.source = InteractionSource(keyIndex(kSources, o.value("source").toString(), 0));
    it.key = o.value("key").toString();
    it.midiPort = o.value("port").toString();
    it.midiChannel = std::clamp(o.value("channel").toInt(0), 0, 16);
    it.midiMessage = MidiMessageKind(keyIndex(kMidi, o.value("message").toString(), 0));
    it.midiNumber = std::clamp(o.value("number").toInt(0), 0, 127);
    it.oscAddress = o.value("address").toString();
    it.oscArgument = std::max(0, o.value("argument").toInt(0));
    it.sourceLayer = o.value(it.source == InteractionSource::Device ? "source_device" : "source_layer").toString().toULongLong();
    it.sourceParam = o.value("source_param").toString();
    auto bounded=[](double v,double fallback){return std::isfinite(v)?std::clamp(v,20.,20000.):fallback;};
    it.audioLow=bounded(o.value("audio_low").toDouble(20),20);
    it.audioHigh=bounded(o.value("audio_high").toDouble(20000),20000);
    if(it.audioLow>it.audioHigh)std::swap(it.audioLow,it.audioHigh);
    it.audioFeature=AudioFeature(std::clamp(o.value("audio_feature").toInt(),0,3));
    { const double s=o.value("audio_sensitivity").toDouble(0.5),g=o.value("audio_gap").toDouble(0.08);
      it.audioSensitivity=std::isfinite(s)?std::clamp(s,0.,1.):0.5; it.audioGap=std::isfinite(g)?std::clamp(g,0.04,2.):0.08; }
    it.audioInput=o.value("audio_input").toBool(false);
    it.layer = o.value("layer").toString().toULongLong();
    it.param = o.value("param").toString();
    it.colorMapAlpha = o.value("color_map_alpha").toBool(false);
    if (o.value("xy_y").isObject()) {
        auto y = o.value("xy_y").toObject();
        y.remove("xy_y"); // fixed arity; never parse nested interactions
        it.xyInputs.push_back(fromJson(y));
    }
    it.master = std::clamp(o.value("master").toDouble(1), 0.0, 1.0);
    it.filters = filtersFromJson(o);
    it.sharedFilters = filtersFromJson(QJsonObject{{"filters", o.value("shared_filters")}});
    it.takeover = o.value("takeover").toString() == QLatin1String("pickup") ? Takeover::PickUp : Takeover::Jump;
    // An XY mapping drives its point: never an Action
    it.mode = o.value("mode").toString() == QLatin1String("action") && it.xyInputs.empty() ? InteractionMode::Action
                                                                                           : InteractionMode::Mapping;
    for (const QJsonValue &v : o.value("conditions").toArray()) {
        const QJsonObject c = v.toObject();
        InteractionCondition cond;
        cond.op = ConditionOp(keyIndex(kOps, c.value("op").toString(), int(ConditionOp::GreaterOrEqual)));
        const double a = c.value("a").toDouble(0.5), b = c.value("b").toDouble(1);
        cond.a = std::isfinite(a) ? a : 0.5;
        cond.b = std::isfinite(b) ? b : 1;
        it.conditions.push_back(cond);
    }
    it.conditionsAll = o.value("conditions_all").toBool(true);
    auto list = [](const QJsonValue &v) {
        std::vector<InteractionConsequence> out;
        for (const QJsonValue &x : v.toArray()) {
            const QJsonObject c = x.toObject();
            InteractionConsequence q;
            q.holder = c.value("layer").toString().toULongLong();
            q.path = pxs::convert::toUtf8(c.value("param").toString());
            const double value = c.value("value").toDouble(1);
            q.value = std::isfinite(value) ? value : 1;
            const double time = c.value("time").toDouble(0);
            q.time = std::isfinite(time) ? std::clamp(time, 0.0, 600.0) : 0;
            q.curve = std::clamp(c.value("curve").toInt(3), 0, 5);
            q.oscDestination = pxs::convert::toUtf8(c.value("osc_destination").toString());
            q.oscAddress = pxs::convert::toUtf8(c.value("osc_address").toString());
            const QJsonArray arguments = c.value("osc_arguments").toArray();
            if (!arguments.isEmpty()) q.oscArguments = QJsonDocument(arguments).toJson(QJsonDocument::Compact).toStdString();
            if (q.sendsOsc() || !q.path.empty()) out.push_back(q);
        }
        return out;
    };
    it.onTrue = list(o.value("if_true"));
    it.onFalse = list(o.value("if_false"));
    return it;
}

} // namespace pxs::interaction
