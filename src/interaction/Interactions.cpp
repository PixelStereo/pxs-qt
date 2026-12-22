#include <pxs/core/interaction/describe.h>
#include <pxs/Convert.h>
#include <QJsonDocument>
#include <tuple>
#include "Interactions.h"
#include "InteractionGraph.h"
#include "Anim.h"

#include <QJsonArray>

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

// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------
QString interactionLabel(const Interaction &it)
{
    return QString::fromStdString(pxs::core::interaction::label(it));
}

// ---------------------------------------------------------------------------
// The filters
// ---------------------------------------------------------------------------
std::pair<double, double> interactionStageSpan(const pxs::core::interaction::Stage &stage, std::pair<double, double> input)
{
    return pxs::core::interaction::stageSpan(stage, input);
}

QString interactionStageName(const pxs::core::interaction::Stage &stage)
{
    return QString::fromStdString(pxs::core::interaction::stageName(stage));
}

// pxs-core's format, in Qt's JSON types: a filter saved here reads the same everywhere
QJsonObject interactionStageToJson(const pxs::core::interaction::Stage &stage)
{
    return pxs::convert::jsonObjectFromText(pxs::core::interaction::toJson(stage));
}

pxs::core::interaction::Stage interactionStageFromJson(const QJsonObject &o)
{
    return pxs::core::interaction::stageFromJson(pxs::convert::toJsonText(o))
        .value_or(pxs::core::interaction::Stage::made(InteractionFilter::Average));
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

std::vector<pxs::core::timeline::Key> straightCurve()
{
    return pxs::core::filter::straightCurve();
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
