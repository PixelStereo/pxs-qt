// The show as JSON (version 2). A document is read whole before anything of the current show changes: a bad one changes nothing.
#include <pxs/Scenario.h>
#include "Rules.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace pxs::scenario {
namespace anim = core::animation;
namespace logic = core::scenario;

namespace {
QString idText(quint64 id) { return QString::number(id); }
quint64 readId(const QJsonValue &value) { return value.toString().toULongLong(); }
QJsonObject saveAddress(const Address &address)
{
    return {{"device", idText(address.device)}, {"path", address.path}};
}
Address readAddress(const QJsonValue &value)
{
    const auto object = value.toObject();
    return {readId(object["device"]), object["path"].toString()};
}
} // namespace

QJsonObject Scenario::toJson() const
{
    QJsonArray timelines, rules, presets, variables, positions, samples, baseline, initialValues;
    for (const auto &[id, animation] : m_animations)
        timelines.append(QJsonDocument::fromJson(QByteArray::fromStdString(anim::toJson(animation))).object());
    for (const auto &t : m_triggers) {
        QJsonObject rule{{"name", t.name}, {"source", saveAddress(t.source)}, {"target", saveAddress(t.target)},
            {"timeline", idText(t.timeline)}, {"other", idText(t.other)}, {"threshold", t.threshold},
            {"debounce", t.debounce}, {"mode", int(t.mode)}, {"retrigger", int(t.retrigger)},
            {"onlyWhile", idText(t.onlyWhile)}, {"edge", int(t.edge)}, {"completed", idText(t.completed)}};
        if (!t.scene.isEmpty()) rule["scene"] = t.scene;
        if (t.graphPosition) rule["position"] = QJsonArray{t.graphPosition->x(), t.graphPosition->y()};
        rules.append(rule);
    }
    for (const auto &[id, pos] : m_positions) positions.append(QJsonArray{idText(id), pos.x(), pos.y()});
    for (const auto &sample : m_session.samples())
        samples.append(QJsonArray{qint64(sample.offset), idText(sample.source.device), QString::fromStdString(sample.source.path), sample.value});
    for (const auto &[id, time] : m_sessionBaseline) baseline.append(QJsonArray{idText(id), time});
    for (const auto &[key, value] : m_sessionInitialValues)
        initialValues.append(QJsonArray{idText(key.first), key.second, value});
    for (const auto &p : m_presets) {
        QJsonArray entries;
        for (const auto &entry : p.entries)
            entries.append(QJsonObject{{"target", saveAddress(entry.target)}, {"value", entry.value}});
        auto timing = p.timing;
        timing.values.clear();
        presets.append(QJsonObject{{"id", idText(p.id)}, {"name", p.name}, {"scope", int(p.scope)}, {"entries", entries},
            {"timing", QJsonDocument::fromJson(QByteArray::fromStdString(timing.toJson())).object()}});
    }
    for (const auto &v : m_variables)
        variables.append(QJsonObject{{"id", idText(v.id)}, {"name", v.name}, {"source", saveAddress(v.source)},
            {"mapping", v.mapping}, {"clamp", v.clamp}, {"inputLow", v.inputLow}, {"inputHigh", v.inputHigh},
            {"outputLow", v.outputLow}, {"outputHigh", v.outputHigh}, {"smoothing", v.smoothing}});
    return {{"version", 2}, {"nextPresetId", idText(m_nextPreset)},
            {"timelines", timelines}, {"sequences", QJsonDocument::fromJson(QByteArray::fromStdString(m_seq.toJson())).object()},
            {"triggers", rules}, {"variables", variables}, {"presets", presets}, {"current", idText(m_current)}, {"nextId", idText(m_next)},
            {"positions", positions}, {"session", QJsonObject{{"samples", samples}, {"baseline", baseline}, {"initialValues", initialValues}}}};
}

bool Scenario::fromJson(const QJsonObject &object, const std::function<bool()> &prepare)
{
    using core::sequence::documentFromJson;
    if (object["version"].toInt(-1) != 2) return false;
    if (object["triggers"].toArray().size() > 10000 || object["presets"].toArray().size() > 10000) return false;
    if (!object["timelines"].isArray() || !object["sequences"].isObject()
        || !object["triggers"].isArray() || !object["presets"].isArray()
        || !object["variables"].isArray()) return false;
    const auto sequence = documentFromJson(QJsonDocument(object["sequences"].toObject()).toJson().toStdString());
    if (!sequence) return false;

    std::map<quint64, Animation> loaded;
    quint64 next = std::max<quint64>(readId(object["nextId"]), 1);
    for (const auto &entry : object["timelines"].toArray()) {
        auto animation = anim::animationFromJson(QJsonDocument(entry.toObject()).toJson().toStdString());
        if (!animation || !animation->id || animation->id >= TimelineHolder - 1
            || loaded.contains(animation->id)) return false;
        next = std::max(next, quint64(animation->id) + 1);
        loaded.emplace(animation->id, std::move(*animation));
    }
    if (next >= TimelineHolder - 1) return false;
    QList<Trigger> triggers;
    for (const auto &entry : object["triggers"].toArray()) {
        const auto t = entry.toObject();
        const int mode = t["mode"].toInt(-1), retrigger = t["retrigger"].toInt(-1);
        const int edge = t["edge"].toInt(-1);
        if (mode < 0 || mode > 2 || retrigger < 0 || retrigger > 2 || edge < 0 || edge > 1) return false;
        const auto position = t["position"].toArray();
        if (t.contains("position") && (position.size() != 2 || !position[0].isDouble() || !position[1].isDouble())) return false;
        for (const auto *key : {"timeline", "other", "onlyWhile", "completed"}) {
            const auto id = readId(t[key]);
            if (t[key].toString() != idText(id)) return false;
            if (id && !loaded.contains(id)) return false;
        }
        const auto source = readAddress(t["source"]);
        const auto target = readAddress(t["target"]);
        if (readId(t["completed"]) ? !readId(t["timeline"]) : (!source.device || source.path.isEmpty())) return false;
        if (!readId(t["timeline"]) && (!target.device || target.path.isEmpty())) return false;
        triggers.append({t["name"].toString(), source, target,
            readId(t["timeline"]), readId(t["other"]), t["threshold"].toDouble(0.65),
            qBound(0, t["debounce"].toInt(300), 60000), Trigger::Mode(mode), Trigger::Retrigger(retrigger),
            readId(t["onlyWhile"]), Trigger::Edge(edge), readId(t["completed"]),
            position.size() == 2 ? std::optional(QPointF(position[0].toDouble(), position[1].toDouble())) : std::nullopt, t["scene"].toString()});
    }
    if (hasFeedback(triggers)) return false;
    QList<Preset> presets;
    std::set<quint64> presetIds;
    quint64 nextPreset = readId(object["nextPresetId"]);
    if (!nextPreset) return false;
    for (const auto &entry : object["presets"].toArray()) {
        const auto p = entry.toObject();
        const int scope = p["scope"].toInt(-1);
        if (scope < 0 || scope > 2 || !p["entries"].isArray()) return false;
        Preset preset{p["name"].toString(), Preset::Scope(scope), {}};
        preset.timing = core::tree::Preset::fromJson(QJsonDocument(p["timing"].toObject()).toJson(QJsonDocument::Compact).toStdString());
        preset.id = readId(p["id"]);
        if (!preset.id || preset.id >= nextPreset || !presetIds.insert(preset.id).second) return false;
        for (const auto &item : p["entries"].toArray()) {
            const auto presetEntry = item.toObject();
            const auto target = readAddress(presetEntry["target"]);
            if (!target.device || target.path.isEmpty() || !presetEntry["value"].isDouble()) return false;
            preset.entries.append({target, presetEntry["value"].toDouble()});
        }
        presets.append(std::move(preset));
    }
    // A missing preset must never become a different one after a later insertion.
    for (const auto &list : sequence->sequences) {
        const auto reserved = [&](const auto &step) { return step.snapshot < nextPreset && step.preset < nextPreset; };
        for (const auto &step : list.steps) {
            if (!reserved(step) || !std::ranges::all_of(step.actions, reserved)) return false;
            const auto &release = step.control.release;
            if (release.mode == core::sequence::CueRelease::Mode::Preset && release.snapshot >= nextPreset) return false;
        }
    }
    QList<Variable> variables;
    for (const auto &entry : object["variables"].toArray()) {
        const auto v = entry.toObject();
        const auto id = readId(v["id"]);
        if (!id || id >= TimelineHolder - 1 || loaded.contains(id) ||
            std::ranges::find(variables, id, &Variable::id) != variables.end()) return false;
        next = std::max(next, id + 1);
        Variable variable{id, v["name"].toString(), readAddress(v["source"]), v["mapping"].toBool(),
            v["clamp"].toBool(), v["inputLow"].toDouble(), v["inputHigh"].toDouble(),
            v["outputLow"].toDouble(), v["outputHigh"].toDouble(), v["smoothing"].toInt(-1)};
        if (variable.name.isEmpty() || variable.source.device >= TimelineHolder ||
            (variable.mapping && variable.inputLow == variable.inputHigh) ||
            variable.smoothing < 0 || variable.smoothing > 60000) return false;
        variables.append(std::move(variable));
    }
    logic::Session session;
    const auto stored = object["session"].toObject();
    if (!stored["samples"].isArray() || !stored["baseline"].isArray()
        || !stored["initialValues"].isArray() || !object["positions"].isArray()) return false;
    for (const auto &entry : stored["samples"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() != 4 || !session.append({row[0].toInteger(-1),
                {readId(row[1]), row[2].toString().toStdString()}, row[3].toDouble(NAN)})) return false;
    }
    decltype(m_sessionBaseline) baseline;
    decltype(m_sessionInitialValues) initialValues;
    decltype(m_positions) positions;
    for (const auto &entry : stored["baseline"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() != 2 || !loaded.contains(readId(row[0])) || !row[1].isDouble()
            || !baseline.emplace(readId(row[0]), row[1].toDouble()).second) return false;
    }
    for (const auto &entry : stored["initialValues"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() != 3 || !readId(row[0]) || row[1].toString().isEmpty() || !row[2].isDouble()
            || !initialValues.emplace(std::pair{readId(row[0]), row[1].toString()}, row[2].toDouble()).second) return false;
    }
    for (const auto &entry : object["positions"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() != 3 || !loaded.contains(readId(row[0])) || !row[1].isDouble() || !row[2].isDouble()
            || !positions.emplace(readId(row[0]), QPointF(row[1].toDouble(), row[2].toDouble())).second) return false;
    }
    if (prepare && !prepare()) return false;
    setSimulation(true);
    stopRecording();
    stopAll(m_seq);
    m_inputs.clear();
    m_session = std::move(session);
    m_sessionBaseline = std::move(baseline);
    m_sessionInitialValues = std::move(initialValues);
    m_positions = std::move(positions);
    m_animations = std::move(loaded);
    m_player.clear();
    m_next = next;
    m_current = readId(object["current"]);
    if (!animation(m_current)) m_current = m_animations.empty() ? 0 : m_animations.begin()->first;
    m_triggers = std::move(triggers);
    for (auto &item : presets) item.syncValues();
    m_presets = std::move(presets);
    m_nextPreset = nextPreset;
    m_lastPreset.clear();
    m_variableTargets.clear();
    m_deferredWrites.clear();
    m_variables = std::move(variables);
    m_received.clear();
    m_controls.clear();
    m_values.clear();
    m_graph.reset();
    syncGraph();
    m_conflicts.clear();
    m_events.clear();
    m_runs.clear();
    m_samples.clear();
    m_testBaseline.clear();
    m_lastTest.reset();
    m_sequenceClock.reset();
    m_seq.setDocument(*sequence);
    emit projectLoaded();
    emit sessionChanged();
    emit selectionChanged();
    emit eventAdded();
    emit changed();
    return true;
}

} // namespace pxs::scenario
