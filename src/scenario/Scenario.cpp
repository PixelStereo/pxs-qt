#include <pxs/Scenario.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <algorithm>
#include <cmath>
#include <limits>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace anim = core::animation;
namespace logic = core::scenario;

namespace {
// Only automatic links participate. A gate or debounce cannot guarantee termination.
template<class Key>
bool cyclic(const std::multimap<Key, Key> &links)
{
    std::map<Key, std::size_t> incoming;
    for (const auto &[from, to] : links) {
        incoming.try_emplace(from, 0);
        ++incoming[to];
    }
    std::vector<Key> ready;
    for (const auto &[node, count] : incoming)
        if (!count) ready.push_back(node);
    auto remaining = links.size();
    while (!ready.empty()) {
        const auto [first, last] = links.equal_range(ready.back());
        ready.pop_back();
        for (auto it = first; it != last; ++it) {
            --remaining;
            if (--incoming.at(it->second) == 0) ready.push_back(it->second);
        }
    }
    return remaining != 0;
}

bool hasFeedback(const QList<Trigger> &rules)
{
    using Key = std::pair<quint64, QString>;
    std::multimap<Key, Key> relays;
    std::multimap<quint64, quint64> completions;
    for (const auto &rule : rules) {
        if (rule.completed) completions.emplace(rule.completed, rule.timeline);
        else if (!rule.timeline) relays.emplace(Key{rule.source.device, rule.source.path},
                                               Key{rule.target.device, rule.target.path});
    }
    return cyclic(relays) || cyclic(completions);
}

logic::Address coreAddress(const Address &address)
{
    return {address.device, address.path.toStdString()};
}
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
}

Scenario::Scenario(devicemanager::Context &context, QObject *parent)
    : QObject(parent), m_context(context), m_seq(*this)
{
    m_uptime.start();
    m_clock.start();
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Scenario::tick);
    connect(&m_seq, &Sequencer::changed, this, [this] {
        m_sequenceClock.setSequences(m_seq.document().sequences);
        emit changed();
    });
    connect(&context.devices, &devices::Devices::received, this,
            [this](quint64 device, const QString &path, double value) {
        receive({device, path}, value);
    });
    m_timer.start(20);
    connect(&m_sessionUiTimer, &QTimer::timeout, this, &Scenario::sessionChanged);
}

const Scenario::Animation *Scenario::animation(quint64 id) const
{
    const auto found = m_animations.find(id);
    return found == m_animations.end() ? nullptr : &found->second;
}

void Scenario::setAnimation(quint64 id, const Animation &definition)
{
    auto found = m_animations.find(id);
    if (found == m_animations.end()) return;
    auto &live = found->second;
    live.name = definition.name;
    live.tracks = definition.tracks;
    live.duration = definition.duration;
    live.speed = definition.speed;
    if (live.loop != definition.loop || live.repeat != definition.repeat)
        live.setLoop(definition.loop, definition.repeat);
    emit changed();
}

quint64 Scenario::addTimeline(const QString &name)
{
    Animation animation;
    animation.id = m_next++;
    animation.name = name.toStdString();
    animation.loop = tl::Loop::Once;
    m_animations.emplace(animation.id, animation);
    setCurrentTimeline(animation.id);
    emit changed();
    return animation.id;
}

void Scenario::removeTimeline(quint64 id)
{
    if (!m_animations.erase(id)) return;
    const bool wasCurrent = m_current == id;
    m_player.clearHistory(0, id);
    m_positions.erase(id);
    std::erase_if(m_conflicts, [id](const auto &key) { return std::get<2>(key) == id; });
    endSpan(id);
    if (wasCurrent) m_current = m_animations.empty() ? 0 : m_animations.begin()->first;
    m_sessionBaseline.erase(id);
    m_testBaseline.removeAll(id);
    const auto belongs = [id](const Address &a) {
        return a.device == TimelineHolder && a.path.startsWith(QString::number(id) + '/');
    };
    m_triggers.removeIf([&](const Trigger &r) {
        return r.timeline == id || r.other == id || r.onlyWhile == id || r.completed == id
            || belongs(r.source) || belongs(r.target);
    });
    for (auto &preset : m_presets)
        preset.entries.removeIf([&](const auto &entry) { return belongs(entry.target); });
    std::erase_if(m_values, [&](const auto &entry) { return belongs({entry.first.first, entry.first.second}); });
    for (auto &[other, animation] : m_animations) {
        for (auto &track : animation.tracks) {
            if (belongs({track.holder, QString::fromStdString(track.path)})) {
                track.holder = 0;
                track.path.clear();
            }
        }
    }
    for (int index = 0; index < m_seq.count(); ++index) {
        auto sequence = m_seq.sequence(index);
        bool edited = false;
        for (auto &step : sequence.steps) {
            for (auto &action : step.actions) {
                if (action.timeline == id) { action.timeline = 0; edited = true; }
            }
            if (step.timeline == id) { step.timeline = 0; edited = true; }
        }
        if (sequence.clockLayer == TimelineHolder && belongs({TimelineHolder, QString::fromStdString(sequence.clockParam)})) {
            sequence.clockLayer = 0;
            sequence.clockParam.clear();
            edited = true;
        }
        if (edited) {
            m_seq.stopSequence(index);
            m_seq.setSequence(index, std::move(sequence));
        }
    }
    syncGraph();
    if (wasCurrent) emit selectionChanged();
    emit changed();
}

void Scenario::setCurrentTimeline(quint64 id)
{
    if (m_current == id || (id && !animation(id))) return;
    m_current = id;
    emit selectionChanged();
}

void Scenario::setTriggers(QList<Trigger> triggers)
{
    if (hasFeedback(triggers)) {
        note(tr("Rules"), tr("Change rejected · automatic feedback loop"));
        return;
    }
    m_triggers = std::move(triggers);
    syncGraph();
    emit changed();
}

void Scenario::saveVariable(Variable variable)
{
    if (!variable.id) variable.id = m_next++;
    const auto found = std::ranges::find(m_variables, variable.id, &Variable::id);
    if (found == m_variables.end()) m_variables.append(variable);
    else *found = variable;
    m_values.erase({VariableHolder, QString::number(variable.id)});
    m_variableTargets.erase(variable.id);
    syncGraph();
    emit changed();
}

void Scenario::removeVariable(quint64 id)
{
    const Address address{VariableHolder, QString::number(id)};
    if (!m_variables.removeIf([id](const Variable &v) { return v.id == id; })) return;
    m_triggers.removeIf([&](const Trigger &r) { return r.source == address || r.target == address; });
    for (auto &preset : m_presets)
        preset.entries.removeIf([&](const auto &entry) { return entry.target == address; });
    m_values.erase({address.device, address.path});
    m_variableTargets.erase(id);
    for (auto &[timeline, animation] : m_animations) {
        for (auto &track : animation.tracks) {
            if (track.holder == address.device && track.path == address.path.toStdString()) {
                track.holder = 0;
                track.path.clear();
            }
        }
    }
    for (int index = 0; index < m_seq.count(); ++index) {
        auto sequence = m_seq.sequence(index);
        if (sequence.clockLayer != address.device || sequence.clockParam != address.path.toStdString()) continue;
        sequence.clockLayer = 0;
        sequence.clockParam.clear();
        m_seq.stopSequence(index);
        m_seq.setSequence(index, std::move(sequence));
    }
    syncGraph();
    emit changed();
}

std::optional<double> Scenario::value(const Address &address) const
{
    if (address.device == TimelineHolder) {
        const auto *selected = animation(address.path.section('/', 0, 0).toULongLong());
        if (!selected) return {};
        const auto field = address.path.section('/', 1);
        if (field == "seek") return selected->position();
        if (field == "speed") return selected->speed;
    }
    double number;
    if (!m_simulation && address.device < TimelineHolder &&
        m_context.devices.value(address.device, address.path, &number)) return number;
    const auto found = m_values.find({address.device, address.path});
    if (found != m_values.end()) return found->second;
    if (address.device < TimelineHolder && m_context.devices.value(address.device, address.path, &number))
        return number;
    return {};
}

QList<Address> Scenario::presetScope() const
{
    QList<Address> result;
    for (const auto *device : m_context.devices.all()) {
        for (const auto &param : m_context.devices.params(device->id)) {
            using Param = core::tree::ParamInfo;
            if ((param.access & Param::Write) && !param.components() &&
                param.type != Param::Type::Text && param.type != Param::Type::Trigger)
                result.append({device->id, QString::fromStdString(param.path)});
        }
    }
    for (const auto &v : m_variables) result.append({VariableHolder, QString::number(v.id)});
    for (const auto &[id, animation] : m_animations) {
        result.append({TimelineHolder, QString::number(id) + "/seek"});
        result.append({TimelineHolder, QString::number(id) + "/speed"});
    }
    return result;
}

void Scenario::setPresets(QList<Preset> presets)
{
    auto next = m_nextPreset;
    std::set<quint64> ids;
    for (const auto &preset : presets) {
        if (!preset.id) continue;
        if (!ids.insert(preset.id).second || preset.id == std::numeric_limits<quint64>::max()) return;
        next = std::max(next, preset.id + 1);
    }
    for (auto &preset : presets) {
        if (preset.id) continue;
        if (next == std::numeric_limits<quint64>::max()) return;
        preset.id = next++;
    }
    m_nextPreset = next;
    m_presets = std::move(presets);
    emit changed();
}

std::vector<std::pair<quint64, QString>> Scenario::timelines() const
{
    std::vector<std::pair<quint64, QString>> result;
    for (const auto &[id, animation] : m_animations)
        result.emplace_back(id, QString::fromStdString(animation.name));
    return result;
}

void Scenario::transport(quint64 id, tl::Action action, double value)
{
    const auto *a = animation(id);
    if (a) controlTimeline(id, action, value, a->loop, a->repeat);
}

void Scenario::controlTimeline(std::uint64_t id, tl::Action action, double value, tl::Loop loop, int repeat)
{
    auto found = m_animations.find(id);
    if (found == m_animations.end()) return;
    QScopedValueRollback writing(m_writing, quint64(id));
    auto &a = found->second;
    const auto previous = a.state;
    m_player.control(a, action, value, loop, repeat, *this);
    const auto updateSpan = action == tl::Action::LoopMode || action == tl::Action::Speed || action == tl::Action::Rewind
        || action == tl::Action::Seek;
    if (previous != a.state || updateSpan) {
        endSpan(id);
        if (a.state == tl::State::Playing) {
            if (m_runs.size() >= 500) {
                for (auto it = m_runs.begin(); it != m_runs.end(); ++it) {
                    if (it->end >= 0) { m_runs.erase(it); break; }
                }
            }
            const double seconds = a.speed > 0 ? a.passDuration() / a.speed : 0;
            if (m_runs.size() >= 500) m_runs.removeFirst();
            m_runs.append({quint64(id), elapsed(), -1, seconds, a.loop == tl::Loop::Once ? 1 : a.repeat});
        }
        const auto status = a.state == tl::State::Playing ? tr("Playing")
            : a.state == tl::State::Paused ? tr("Paused") : tr("Stopped");
        note(QString::fromStdString(a.name), status);
    }
    emit frame();
}

double Scenario::timelinePlayTime(std::uint64_t id) const
{
    const auto *a = animation(id);
    return a ? a->played() : 0;
}

double Scenario::timelineRemaining(std::uint64_t id) const
{
    const auto *a = animation(id);
    if (!a || a->state == tl::State::Stopped) return 0;
    return a->state == tl::State::Paused || a->speed == 0
        ? std::numeric_limits<double>::infinity() : std::max(0.0, (a->length() - a->clock) / a->speed);
}

void Scenario::stopAll(Sequencer &sequencer)
{
    sequencer.stopAll();
    m_graph.cancelWaiting();
    m_waiting.clear();
    stopReplay();
    for (const auto &[id, a] : m_animations)
        if (a.state != tl::State::Stopped) transport(id, tl::Action::Stop);
    m_deferredWrites.clear();
}

bool Scenario::recall(int index)
{
    if (index < 0 || index >= m_presets.size()) return false;
    const auto preset = m_presets[index];
    int sent = 0;
    for (const auto &entry : preset.entries)
        if (output(entry.target, entry.value, true)) ++sent;
    const auto count = preset.entries.size();
    const auto result = sent == count ? tr("Preset recalled · %1 values").arg(sent)
                                       : tr("Preset recalled · %1 / %2 values sent").arg(sent).arg(count);
    m_lastPreset = tr("%1 · %2").arg(preset.name, result);
    note(preset.name, result);
    return sent == count;
}

int Scenario::presetIndex(quint64 id) const
{
    const auto it = std::ranges::find(m_presets, id, &Preset::id);
    return it == m_presets.end() ? -1 : int(it - m_presets.begin());
}

QString Scenario::snapshotName(quint64 id) const
{
    const int index = presetIndex(id);
    return index >= 0 ? m_presets[index].name : tr("Missing preset");
}

bool Scenario::hasSnapshot(std::uint64_t id) const { return presetIndex(id) >= 0; }

bool Scenario::recallSnapshot(std::uint64_t id, const Sequencer::StepFade &)
{
    return recall(presetIndex(id));
}

void Scenario::simulate(const Address &source, double value)
{
    if (m_replaying || !source.device || source.path.isEmpty() || !std::isfinite(value)) return;
    setSimulation(true);
    m_lastTest = std::pair{source, value};
    m_testBaseline.clear();
    for (const auto &[id, a] : m_animations)
        if (a.state == tl::State::Playing) m_testBaseline.append(id);
    input(source, value);
}

void Scenario::replay()
{
    if (!m_lastTest || m_replaying || m_recording) return;
    setSimulation(true);
    stopAll(m_seq);
    m_graph.reset();
    m_waiting.clear();
    m_variableTargets.clear();
    for (const auto id : m_testBaseline) transport(id, tl::Action::Play);
    input(m_lastTest->first, m_lastTest->second);
}

void Scenario::setSimulation(bool on)
{
    if (m_simulation == on) return;
    if (on) m_simulation = true;
    if (m_recording) stopRecording();
    stopAll(m_seq);
    m_inputs.clear();
    m_simulation = on;
    m_values.clear();
    m_graph.reset();
    m_waiting.clear();
    m_variableTargets.clear();
    emit simulationChanged(on);
}

void Scenario::syncGraph()
{
    std::vector<logic::Rule> rules;
    rules.reserve(size_t(m_triggers.size()));
    for (const auto &t : m_triggers)
        rules.push_back({coreAddress(t.source), coreAddress(t.target), t.timeline, t.other, t.onlyWhile,
                         t.completed, t.threshold, t.debounce, t.mode, t.retrigger, t.edge});
    m_graph.setRules(std::move(rules));
    m_waiting.clear();
    for (std::size_t i = 0; i < std::size_t(m_triggers.size()); ++i)
        if (m_graph.waiting(i)) m_waiting.insert(i);
    for (const auto &[key, number] : m_values) m_graph.seed(coreAddress({key.first, key.second}), number);
}

logic::State Scenario::state(logic::Id id) const
{
    const auto *a = animation(id);
    if (!a) return logic::State::Missing;
    if (a->state == tl::State::Playing) return logic::State::Playing;
    if (a->state == tl::State::Paused) return logic::State::Paused;
    return logic::State::Stopped;
}

void Scenario::startRecording()
{
    if (m_recording || m_replaying) return;
    m_session.clear();
    m_sessionBaseline.clear();
    m_sessionInitialValues = m_values;
    for (const auto &[id, a] : m_animations)
        if (a.state == tl::State::Playing) m_sessionBaseline.emplace(id, a.clock);
    m_sessionClock.start();
    m_captureOrigin = m_uptime.elapsed();
    m_recording = true;
    m_sessionUiTimer.start(250);
    emit sessionChanged();
}

void Scenario::stopRecording()
{
    if (!m_recording) return;
    m_recording = false;
    m_sessionUiTimer.stop();
    emit sessionChanged();
}

void Scenario::replaySession()
{
    if (m_recording || m_replaying || m_session.samples().empty()) return;
    setSimulation(true);
    stopAll(m_seq);
    m_graph.reset();
    m_waiting.clear();
    m_variableTargets.clear();
    m_sequenceClock.reset();
    m_sequenceClock.setSequences(m_seq.document().sequences);
    m_values = m_sessionInitialValues;
    m_sequenceClock.advance([this](auto device, const std::string &path) {
        const auto found = m_sessionInitialValues.find({device, QString::fromStdString(path)});
        return found == m_sessionInitialValues.end() ? std::numeric_limits<double>::quiet_NaN() : found->second;
    }, [](auto, auto) {});
    for (const auto &[key, value] : m_sessionInitialValues)
        m_graph.seed(coreAddress({key.first, key.second}), value);
    for (const auto &[id, time] : m_sessionBaseline) {
        transport(id, tl::Action::Seek, time);
        transport(id, tl::Action::Play);
    }
    m_session.rewind();
    m_sessionClock.start();
    m_replayOrigin = m_uptime.elapsed();
    ++m_replayGeneration;
    m_replayOffset = 0;
    m_replaying = true;
    m_sessionUiTimer.start(250);
    note(tr("Session"), tr("Replay started · outputs simulated"));
    emit sessionChanged();
}

void Scenario::stopReplay()
{
    if (!m_replaying) return;
    m_replaying = false;
    m_sessionUiTimer.stop();
    emit sessionChanged();
}

void Scenario::receive(Address source, double value)
{
    if ((m_simulation && !m_recording) || m_replaying || !std::isfinite(value)) return;
    if (m_inputs.size() >= 4096) {
        m_overflow = true;
        return;
    }
    m_inputs.append({std::move(source), value, m_uptime.elapsed()});
    if (!m_ticking && !m_writing && !m_draining) drainInputs();
}

void Scenario::drainInputs()
{
    const QScopedValueRollback draining(m_draining, true);
    // Do not process a feedback loop indefinitely in one event-loop turn.
    for (int i = 0; i < 4096 && !m_inputs.isEmpty(); ++i) {
        const auto next = m_inputs.takeFirst();
        if ((!m_simulation || m_recording) && !m_replaying)
            input(next.source, next.value, next.time);
    }
    if (std::exchange(m_overflow, false)) note(tr("Inputs"), tr("Input buffer full · samples dropped"));
}

void Scenario::input(Address source, double value, logic::Time logicalTime)
{
    if (!std::isfinite(value) || (m_replaying && logicalTime < 0)) return;
    const auto address = coreAddress(source);
    const auto time = logicalTime < 0 ? m_uptime.elapsed() : logicalTime;
    const auto offset = std::max<qint64>(0, time - m_captureOrigin);
    if (m_recording && !m_session.append({offset, address, value})) {
        stopRecording();
        note(tr("Session"), tr("Capture limit reached"));
    }
    const QScopedValueRollback cause(m_cause, m_nextCause++);
    evaluate(source, value, time);
    const auto variables = m_variables;
    for (const auto &variable : variables) {
        if (source != variable.source) continue;
        const Address destination{VariableHolder, QString::number(variable.id)};
        double mapped = value;
        if (variable.mapping) {
            double ratio = (value - variable.inputLow) / (variable.inputHigh - variable.inputLow);
            if (variable.clamp) ratio = qBound(0.0, ratio, 1.0);
            mapped = std::lerp(variable.outputLow, variable.outputHigh, ratio);
        }
        if (!std::isfinite(mapped)) continue;
        if (variable.smoothing && this->value(destination)) m_variableTargets[variable.id] = mapped;
        else evaluate(destination, mapped, time);
    }
}

void Scenario::evaluate(const Address &source, double value, logic::Time time)
{
    const auto key = std::pair{source.device, source.path};
    if (!std::isfinite(value) || m_evaluating.size() >= 64 || !m_evaluating.insert(key).second) return;
    const auto address = coreAddress(source);
    m_values[{source.device, source.path}] = value;
    const auto monitored = std::ranges::find_if(m_triggers, [&](const Trigger &rule) {
        return !rule.completed && rule.source == source && rule.timeline != 0;
    });
    if (monitored != m_triggers.end()) {
        if (m_samples.size() >= 2400) m_samples.removeFirst();
        m_samples.append({elapsed(), source, value, monitored->threshold, m_cause});
    }
    if (m_simulation && !m_replaying) note(addressName(source), tr("Input %1").arg(value));
    m_sequenceClock.advance([&](auto device, const std::string &path) {
        return address.device == device && address.path == path ? value : std::numeric_limits<double>::quiet_NaN();
    }, [this](auto sequence, auto cue) { m_seq.cueById(sequence, cue); });
    m_graph.input(address, value, time, m_cause,
                  [this](auto id) { return state(id); },
                  [this](const auto &decision) { dispatch(decision); });
    m_evaluating.erase(key);
}

void Scenario::dispatch(const logic::Decision &decision)
{
    using Kind = logic::Decision::Kind;
    if (decision.rule >= std::size_t(m_triggers.size())) return;
    const auto rule = m_triggers[qsizetype(decision.rule)];
    const QScopedValueRollback cause(m_cause, quint64(decision.cause));
    switch (decision.kind) {
    case Kind::Crossed:
        note(addressName(rule.source), tr("Threshold crossed · %1").arg(decision.value));
        break;
    case Kind::Relay: output(rule.target, decision.value); break;
    case Kind::Start: m_waiting.erase(decision.rule); transport(decision.timeline, tl::Action::Play); break;
    case Kind::Stop: transport(decision.timeline, tl::Action::Stop); break;
    case Kind::Missing: m_waiting.erase(decision.rule); note(rule.name, tr("Missing timeline or invalid dependency")); break;
    case Kind::Blocked:
        if (!m_graph.waiting(decision.rule)) m_waiting.erase(decision.rule);
        note(rule.name, tr("Required timeline is not playing"));
        break;
    case Kind::Cooldown: note(rule.name, tr("Ignored · debounce")); break;
    case Kind::Busy: note(rule.name, tr("Ignored · already running")); break;
    case Kind::Waiting: m_waiting.insert(decision.rule); note(rule.name, tr("Waiting for completion")); break;
    }
}

void Scenario::tick()
{
    if (m_ticking || m_draining) return;
    const QScopedValueRollback ticking(m_ticking, true);
    const double dt = double(m_clock.nsecsElapsed()) / 1e9;
    m_clock.restart();
    if (!m_replaying) {
        advanceTimelines(dt, m_uptime.elapsed());
        drainInputs();
        return;
    }

    // Split the elapsed interval at recorded input times, preserving capture order.
    const auto offset = m_sessionClock.elapsed();
    const auto due = m_session.due(offset);
    const auto replay = m_replayGeneration;
    const auto revision = m_seq.documentRevision();
    for (const auto &entry : due) {
        const auto sample = entry;
        if (sample.offset > m_replayOffset)
            advanceTimelines(double(sample.offset - m_replayOffset) / 1000., m_replayOrigin + sample.offset);
        if (!m_replaying || replay != m_replayGeneration || m_seq.documentRevision() != revision) return;
        m_replayOffset = sample.offset;
        input({sample.source.device, QString::fromStdString(sample.source.path)}, sample.value, m_replayOrigin + sample.offset);
        if (!m_replaying || replay != m_replayGeneration || m_seq.documentRevision() != revision) return;
    }
    if (offset > m_replayOffset) advanceTimelines(double(offset - m_replayOffset) / 1000., m_replayOrigin + offset);
    if (!m_replaying || replay != m_replayGeneration || m_seq.documentRevision() != revision) return;
    m_replayOffset = offset;
    if (m_session.finished()) {
        stopReplay();
        note(tr("Session"), tr("All recorded inputs replayed"));
    }
}

void Scenario::advanceTimelines(double dt, logic::Time now)
{
    bool active = false;
    QList<quint64> completed;
    for (auto &[id, animation] : m_animations) {
        if (animation.state != tl::State::Playing) continue;
        active = true;
        const QScopedValueRollback writing(m_writing, id);
        m_player.advance(animation, dt, *this);
        if (animation.state == tl::State::Stopped) {
            completed.append(id);
            endSpan(id, true);
            note(QString::fromStdString(animation.name), tr("Completed"));
        }
    }
    for (const auto &write : std::exchange(m_deferredWrites, {}))
        output(write.address, write.value, write.event);
    const auto variables = m_variables;
    for (const auto &variable : variables) {
        const auto target = m_variableTargets.find(variable.id);
        if (target == m_variableTargets.end()) continue;
        const Address destination{VariableHolder, QString::number(variable.id)};
        const double goal = target->second;
        const auto last = value(destination).value_or(goal);
        const QScopedValueRollback cause(m_cause, m_nextCause++);
        const double next = std::lerp(last, goal, -std::expm1(-1000 * dt / variable.smoothing));
        const bool settled = std::abs(next - goal) <= 1e-8 * std::max(1.0, std::abs(goal));
        if (settled) m_variableTargets.erase(target);
        evaluate(destination, settled ? goal : next, now);
    }
    const auto status = [this](auto id) { return state(id); };
    const auto send = [this](const auto &decision) { dispatch(decision); };
    for (const auto id : completed)
        m_graph.completed(id, now, m_nextCause++, status, send);
    m_graph.advance(status, send);
    publishTimelineSignals(now);
    if (active) emit frame();
}

void Scenario::note(const QString &source, const QString &result)
{
    if (m_events.size() >= 500) m_events.removeFirst();
    m_events.append({elapsed(), source, result, m_cause});
    emit eventAdded();
}

void Scenario::endSpan(quint64 id, bool completed)
{
    for (auto it = m_runs.rbegin(); it != m_runs.rend(); ++it) {
        if (it->timeline != id || it->end >= 0) continue;
        it->end = elapsed();
        it->completed = completed;
        break;
    }
}

QString Scenario::addressName(const Address &a) const
{
    if (a.device == VariableHolder) {
        const auto found = std::ranges::find(m_variables, a.path.toULongLong(), &Variable::id);
        return found == m_variables.end() ? tr("Missing variable") : found->name;
    }
    if (a.device == TimelineHolder) {
        const auto *selected = animation(a.path.section('/', 0, 0).toULongLong());
        return selected ? QString::fromStdString(selected->name) + " · " + a.path.section('/', 1)
                        : tr("Missing timeline");
    }
    return a.device ? m_context.devices.nameOf(a.device) + "  " + a.path : tr("Unassigned");
}

void Scenario::publishTimelineSignals(logic::Time now)
{
    for (const auto &[id, animation] : m_animations) {
        const auto prefix = QString::number(id) + '/';
        for (const auto &[path, number] : {std::pair{QString("position"), animation.position()},
                                          std::pair{QString("progress"), animation.progress()},
                                          std::pair{QString("playing"), double(animation.state == tl::State::Playing)}}) {
            const Address signal{TimelineHolder, prefix + path};
            const auto prior = value(signal);
            if (!prior || *prior != number) {
                const QScopedValueRollback cause(m_cause, m_nextCause++);
                evaluate(signal, number, now);
            }
        }
    }
}

bool Scenario::output(Address address, double value, bool event)
{
    if (!address.device || address.path.isEmpty() || !std::isfinite(value)) return false;
    if (address.device >= TimelineHolder && m_writing) {
        m_deferredWrites.append({address, value, event});
        return true;
    }
    if (address.device == VariableHolder) {
        if (std::ranges::find(m_variables, address.path.toULongLong(), &Variable::id) == m_variables.end()
            || m_evaluating.contains({address.device, address.path})) return false;
        m_variableTargets.erase(address.path.toULongLong());
        evaluate(address, value, m_uptime.elapsed());
        return true;
    }
    if (address.device == TimelineHolder) {
        const auto id = address.path.section('/', 0, 0).toULongLong();
        if (!animation(id)) return false;
        const auto action = address.path.section('/', 1);
        if (action == "seek") transport(id, tl::Action::Seek, value);
        else if (action == "speed") transport(id, tl::Action::Speed, value);
        else if ((event || value != 0) && action == "play") transport(id, tl::Action::Play);
        else if ((event || value != 0) && action == "pause") transport(id, tl::Action::Pause);
        else if ((event || value != 0) && action == "stop") transport(id, tl::Action::Stop);
        else if ((event || value != 0) && action == "rewind") transport(id, tl::Action::Rewind);
        else return false;
        return true;
    }
    if (m_writing && !event) {
        // A later track owner wins without alternating packets each frame.
        for (auto it = m_animations.upper_bound(m_writing); it != m_animations.end(); ++it) {
            const auto &a = it->second;
            if (a.state != tl::State::Playing) continue;
            const auto path = address.path.toStdString();
            const auto owns = [&](const anim::Track &t) {
                return t.enabled && !t.isEvents() && t.holder == address.device && t.drives(path)
                    && (t.oscillating || !t.keys.empty() || t.isPoint());
            };
            if (std::ranges::any_of(a.tracks, owns)) {
                if (m_conflicts.size() >= 4096) m_conflicts.erase(m_conflicts.begin());
                if (m_conflicts.emplace(address.device, address.path, it->first).second)
                    note(addressName(address), tr("Shared target · priority to %1").arg(QString::fromStdString(a.name)));
                return false;
            }
        }
    }
    if (!m_simulation && !m_context.devices.send(address.device, address.path, value, event)) return false;
    m_values[{address.device, address.path}] = value;
    return true;
}

bool Scenario::setNumber(std::uint64_t id, const std::string &path, double value)
{
    return output({id, QString::fromStdString(path)}, value);
}

bool Scenario::setPoint(std::uint64_t id, const std::string &path, double x, double y)
{
    const bool first = setNumber(id, path + "/x", x);
    const bool second = setNumber(id, path + "/y", y);
    return first && second;
}

bool Scenario::setColor(std::uint64_t id, const std::string &path, const std::array<double, 3> &value)
{
    const bool red = setNumber(id, path + "/r", value[0]);
    const bool green = setNumber(id, path + "/g", value[1]);
    const bool blue = setNumber(id, path + "/b", value[2]);
    return red && green && blue;
}

bool Scenario::setEvent(std::uint64_t id, const std::string &path, const tl::Key &key)
{
    const auto address = QString::fromStdString(path);
    if (id >= TimelineHolder || key.args.empty()) return output({id, address}, key.v, true);
    return id && !address.isEmpty() && (m_simulation || m_context.devices.sendEvent(id, address, key.args));
}

bool Scenario::currentNumber(std::uint64_t id, const std::string &path, double *value) const
{
    const auto name = QString::fromStdString(path);
    if (id >= TimelineHolder) {
        const auto current = this->value({id, name});
        if (!current) return false;
        *value = *current;
        return true;
    }
    if (!m_simulation && id < TimelineHolder) return m_context.devices.value(id, name, value);
    const auto it = m_values.find({id, name});
    if (it == m_values.end()) return false;
    *value = it->second;
    return true;
}

bool Scenario::animParamValue(std::uint64_t id, const std::string &path, double *value) const
{
    return currentNumber(id, path, value);
}

bool Scenario::animationFilterSignal(const anim::Player::Key &key, double *input, std::vector<double> *stages) const
{
    return m_player.signal(key, input, stages);
}

std::vector<core::tree::ParamInfo> Scenario::animatableParams(std::uint64_t id) const
{
    if (id < TimelineHolder) return m_context.devices.params(id);
    std::vector<core::tree::ParamInfo> result;
    const auto add = [&](QString path, QString name) {
        core::tree::ParamInfo param;
        param.path = path.toStdString();
        param.label = name.toStdString();
        param.animatable = true;
        result.push_back(std::move(param));
    };
    if (id == VariableHolder) {
        for (const auto &variable : m_variables) add(QString::number(variable.id), variable.name);
    } else {
        for (const auto &[timeline, name] : timelines()) {
            add(QString::number(timeline) + "/seek", tr("%1 · Position").arg(name));
            add(QString::number(timeline) + "/speed", tr("%1 · Speed").arg(name));
        }
    }
    return result;
}

std::optional<QPointF> Scenario::timelinePosition(quint64 id) const
{
    const auto found = m_positions.find(id);
    return found == m_positions.end() ? std::nullopt : std::optional(found->second);
}

void Scenario::setTimelinePosition(quint64 id, QPointF position)
{
    if (!animation(id)) return;
    m_positions[id] = position;
    emit graphLayoutChanged();
}

void Scenario::setRulePosition(int index, QPointF position)
{
    if (index < 0 || index >= m_triggers.size()) return;
    m_triggers[index].graphPosition = position;
    emit graphLayoutChanged();
}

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
        presets.append(QJsonObject{{"id", idText(p.id)}, {"name", p.name}, {"scope", int(p.scope)}, {"entries", entries}});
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
    const int version = object.contains("version") ? object["version"].toInt(-1) : 1;
    if (version != 1 && version != 2) return false;
    if (object["triggers"].toArray().size() > 10000 || object["presets"].toArray().size() > 10000) return false;
    if (!object["timelines"].isArray() || !object["sequences"].isObject()
        || !object["triggers"].isArray() || !object["presets"].isArray()
        || ((version == 2 || object.contains("variables")) && !object["variables"].isArray())) return false;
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
            if (version == 2 && t[key].toString() != idText(id)) return false;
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
            position.size() == 2 ? std::optional(QPointF(position[0].toDouble(), position[1].toDouble())) : std::nullopt});
    }
    if (hasFeedback(triggers)) return false;
    QList<Preset> presets;
    std::set<quint64> presetIds;
    quint64 nextPreset = version == 1 ? 1 : readId(object["nextPresetId"]);
    if (!nextPreset) return false;
    for (const auto &entry : object["presets"].toArray()) {
        const auto p = entry.toObject();
        // Older pxs-qt saves stored a single target/value directly on each preset.
        const bool scalar = version == 1 && !p.contains("entries");
        const int scope = scalar ? int(Preset::Scope::Custom) : p["scope"].toInt(-1);
        if (scope < 0 || scope > 2 || (!scalar && !p["entries"].isArray())) return false;
        const auto entries = scalar ? QJsonArray{p} : p["entries"].toArray();
        Preset preset{p["name"].toString(), Preset::Scope(scope), {}};
        preset.id = version == 1 ? nextPreset++ : readId(p["id"]);
        if (!preset.id || preset.id >= nextPreset || !presetIds.insert(preset.id).second) return false;
        for (const auto &item : entries) {
            const auto presetEntry = item.toObject();
            const auto target = readAddress(presetEntry["target"]);
            if (!target.device || target.path.isEmpty() || !presetEntry["value"].isDouble()) return false;
            preset.entries.append({target, presetEntry["value"].toDouble()});
        }
        presets.append(std::move(preset));
    }
    // A missing snapshot must never become a different preset after a later insertion.
    for (const auto &list : sequence->sequences) {
        const auto reserveSnapshot = [&](const auto &step) {
            if (step.snapshot < nextPreset) return true;
            if (version == 2 || step.snapshot == std::numeric_limits<quint64>::max()) return false;
            nextPreset = step.snapshot + 1;
            return true;
        };
        for (const auto &step : list.steps)
            if (!reserveSnapshot(step) || !std::ranges::all_of(step.actions, reserveSnapshot)) return false;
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
    if (version == 2 && (!stored["samples"].isArray() || !stored["baseline"].isArray()
        || !stored["initialValues"].isArray() || !object["positions"].isArray())) return false;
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
    m_presets = std::move(presets);
    m_nextPreset = nextPreset;
    m_lastPreset.clear();
    m_variableTargets.clear();
    m_deferredWrites.clear();
    m_variables = std::move(variables);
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
    emit sessionChanged();
    emit selectionChanged();
    emit eventAdded();
    emit changed();
    return true;
}

} // namespace pxs::scenario
