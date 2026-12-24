// The show as pxs-core saves it (core::scenario::Document): a document is read whole before anything of the current show changes, a bad
// one changes nothing
#include <pxs/Convert.h>
#include <pxs/Scenario.h>
#include "Rules.h"

#include <pxs/core/scenario/document.h>

namespace pxs::scenario {
namespace logic = core::scenario;

namespace {
Address qtAddress(const logic::Address &address) { return {address.device, QString::fromStdString(address.path)}; }
} // namespace

logic::Document Scenario::document() const
{
    logic::Document d;
    d.timelines.insert(m_animations.begin(), m_animations.end());
    d.sequences = m_seq.document();
    const auto rules = coreRules(m_triggers);
    for (qsizetype i = 0; i < m_triggers.size(); ++i) {
        const auto &t = m_triggers[i];
        logic::Document::NamedRule rule{rules[size_t(i)], t.name.toStdString(), t.scene.toStdString(), {}};
        if (t.graphPosition) rule.position = {t.graphPosition->x(), t.graphPosition->y()};
        d.rules.push_back(std::move(rule));
    }
    for (const auto &v : m_variables) d.variables.push_back({v, v.id, v.name.toStdString(), coreAddress(v.source)});
    for (const auto &p : m_presets) {
        logic::Document::Preset preset{p.id, p.name.toStdString(), p.scope, {}, p.timing};
        for (const auto &entry : p.entries) preset.entries.push_back({coreAddress(entry.target), entry.value});
        d.presets.push_back(std::move(preset));
    }
    d.current = m_current;
    d.nextId = m_next;
    d.nextPreset = m_nextPreset;
    for (const auto &[id, at] : m_positions) d.positions[id] = {at.x(), at.y()};
    d.session = m_session;
    d.sessionTimelines.insert(m_sessionBaseline.begin(), m_sessionBaseline.end());
    for (const auto &[key, value] : m_sessionInitialValues) d.sessionValues[{key.first, key.second.toStdString()}] = value;
    return d;
}

QJsonObject Scenario::toJson() const { return convert::jsonObjectFromText(logic::toJson(document())); }

bool Scenario::fromJson(const QJsonObject &object, const std::function<bool()> &prepare)
{
    auto d = logic::documentFromJson(convert::toJsonText(object));
    if (!d) return false;
    if (prepare && !prepare()) return false;
    setOutputsEnabled(false);
    stopRecording();
    restart({});
    m_inputs.clear();
    m_session = std::move(d->session);
    m_sessionBaseline = {d->sessionTimelines.begin(), d->sessionTimelines.end()};
    m_sessionInitialValues.clear();
    for (const auto &[key, value] : d->sessionValues) m_sessionInitialValues[{key.first, QString::fromStdString(key.second)}] = value;
    m_positions.clear();
    for (const auto &[id, at] : d->positions) m_positions[id] = {at.x, at.y};
    m_animations.clear();
    for (auto &[id, animation] : d->timelines) m_animations.emplace(id, std::move(animation));
    m_drivers.changed();
    m_player.clear();
    m_next = d->nextId;
    m_current = d->current;
    m_triggers.clear();
    for (const auto &r : d->rules)
        m_triggers.append({QString::fromStdString(r.name), qtAddress(r.source), qtAddress(r.target), r.timeline, r.other, r.threshold,
                           int(r.cooldown), r.mode, r.retrigger, r.onlyWhile, r.edge, r.completed,
                           r.position ? std::optional(QPointF(r.position->x, r.position->y)) : std::nullopt, QString::fromStdString(r.scene)});
    m_presets.clear();
    for (auto &p : d->presets) {
        Preset preset{QString::fromStdString(p.name), p.scope, {}, std::move(p.timing), p.id};
        for (const auto &entry : p.entries) preset.entries.append({qtAddress(entry.target), entry.value});
        preset.syncValues();
        m_presets.append(std::move(preset));
    }
    m_nextPreset = d->nextPreset;
    m_lastPreset.clear();
    m_variables.clear();
    for (const auto &v : d->variables) m_variables.append({v, v.id, QString::fromStdString(v.name), qtAddress(v.source)});
    m_inputsOf.clear();
    m_holds.clear();
    syncGraph();
    m_conflicts.clear();
    m_events.clear();
    m_runs.clear();
    m_samples.clear();
    m_testBaseline.clear();
    m_lastTest.reset();
    m_sequenceClock.reset();
    m_seq.setDocument(std::move(d->sequences));
    emit projectLoaded();
    emit sessionChanged();
    emit selectionChanged();
    emit eventAdded();
    emit changed();
    return true;
}

} // namespace pxs::scenario
