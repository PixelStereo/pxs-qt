#include <pxs/core/interaction/describe.h>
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
QString conditionOpName(ConditionOp op)
{
    return QString::fromStdString(pxs::core::interaction::conditionOpName(op));
}

QString interactionSourceName(InteractionSource s)
{
    return QString::fromStdString(pxs::core::interaction::sourceName(s));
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
    return QString::fromStdString(pxs::core::interaction::midiKindName(k));
}

FilterSetting interactionFilterSetting(InteractionFilter f, int which)
{
    const pxs::core::filter::Setting c = pxs::core::filter::setting(f, which);
    if (!c.name) return FilterSetting{};
    return FilterSetting{QString::fromUtf8(c.name), QString::fromUtf8(c.suffix), c.min, c.max, c.def};
}

QString describeEvent(const InteractionEvent &e)
{
    return QString::fromStdString(pxs::core::interaction::describe(e));
}

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------
QString interactionLabel(const Interaction &it)
{
    return QString::fromStdString(pxs::core::interaction::label(it));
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
    return pxs::core::interaction::stageSpan(stage, input);
}

QString interactionStageName(const pxs::core::interaction::Stage &stage)
{
    return QString::fromStdString(pxs::core::interaction::stageName(stage));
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
