#include <pxs/Scenario.h>
#include "Rules.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace anim = core::animation;
namespace logic = core::scenario;

namespace {
logic::Address coreAddress(const Address &address)
{
    return {address.device, address.path.toStdString()};
}
}

Scenario::Scenario(devicemanager::Context &context, QObject *parent)
    : QObject(parent), m_context(context), m_seq(*this)
{
    m_graph.enabled = [this](size_t i) { return armed(m_triggers.at(qsizetype(i))); };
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
    auto tracks = definition.tracks;
    anim::keepCaptured(tracks, live.tracks);
    live.tracks = std::move(tracks);
    live.duration = definition.duration;
    live.speed = definition.speed;
    if (live.loop != definition.loop || live.repeat != definition.repeat)
        live.setLoop(definition.loop, definition.repeat);
    m_driversStale = true;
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
    m_fades.erase(id);
    m_controls.erase(id);
    std::erase_if(m_owners, [id](const auto &item) { return item.second == id; });
    std::erase_if(m_conflicts, [id](const auto &key) { return std::get<2>(key) == id; });
    m_player.clearHistory(0, id);
    m_positions.erase(id);
    m_sessionBaseline.erase(id);
    m_testBaseline.removeAll(id);
    endSpan(id);
    const bool wasCurrent = m_current == id;
    if (wasCurrent) m_current = m_animations.empty() ? 0 : m_animations.begin()->first;
    dropReferences([prefix = QString::number(id) + '/'](const Address &a) {
        return a.device == TimelineHolder && a.path.startsWith(prefix);
    }, id);
    syncGraph();
    if (wasCurrent) emit selectionChanged();
    emit changed();
}

// The timelines a rule names are all there
bool Scenario::complete(const Trigger &rule) const
{
    return std::ranges::all_of(std::array{rule.timeline, rule.other, rule.onlyWhile, rule.completed},
                               [this](quint64 id) { return !id || animation(id); });
}

// The other timeline of a rule that launches in parallel, or launches nothing, is only what it was before: it may go
void Scenario::forgetUnused(Trigger &rule) const
{
    if ((rule.mode == Trigger::Mode::Parallel || !rule.timeline) && !animation(rule.other)) rule.other = 0;
}

// Clears what refers to an address, or to a timeline, that is no longer there: a rule or a preset's entry goes, a track or a cue stays
// without its target
void Scenario::dropReferences(const std::function<bool(const Address &)> &gone, quint64 timeline)
{
    for (auto &rule : m_triggers) forgetUnused(rule);
    m_triggers.removeIf([&](const Trigger &r) { return gone(r.source) || gone(r.target) || !complete(r); });
    // At once: what follows writes values, and the graph numbers the rules as they are here
    syncGraph();
    for (auto &item : m_presets)
        if (item.entries.removeIf([&](const auto &entry) { return gone(entry.target); })) item.syncValues();
    m_ramps.cancelIf([&](const OutputKey &key) { return gone({key.first, key.second}); });
    std::erase_if(m_values, [&](const auto &entry) { return gone({entry.first.first, entry.first.second}); });
    for (auto &[id, animation] : m_animations) {
        for (auto &track : animation.tracks) {
            if (!gone({track.holder, QString::fromStdString(track.path)})) continue;
            track.holder = 0;
            track.path.clear();
        }
    }
    m_driversStale = true;
    for (int index = 0; index < m_seq.count(); ++index) {
        auto sequence = m_seq.sequence(index);
        bool edited = false;
        const auto clear = [&](Sequencer::Step &step) {
            if (!timeline || step.timeline != timeline) return;
            step.timeline = 0;
            edited = true;
        };
        for (auto &step : sequence.steps) {
            clear(step);
            std::ranges::for_each(step.actions, clear);
        }
        if (gone({sequence.clockLayer, QString::fromStdString(sequence.clockParam)})) {
            sequence.clockLayer = 0;
            sequence.clockParam.clear();
            edited = true;
        }
        if (!edited) continue;
        m_seq.stopSequence(index);
        m_seq.setSequence(index, std::move(sequence));
    }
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
    // One that names a timeline that went since (an edit undone after it) is not taken back: the show could not be opened again
    for (auto &rule : triggers) forgetUnused(rule);
    triggers.removeIf([this](const Trigger &rule) {
        if (complete(rule)) return false;
        note(rule.name, tr("Rule removed · Missing timeline"));
        return true;
    });
    m_triggers = std::move(triggers);
    syncGraph();
    emit changed();
}

void Scenario::saveVariable(Variable variable)
{
    if (!variable.id) variable.id = m_next++;
    const auto found = std::ranges::find(m_variables, variable.id, &Variable::id);
    // Its value is forgotten only when it no longer means the same: a new name must not release the cues it holds
    const bool sameSignal = found != m_variables.end() && found->sameSignal(variable);
    if (found == m_variables.end()) m_variables.append(variable);
    else *found = variable;
    if (!sameSignal) {
        m_values.erase({VariableHolder, QString::number(variable.id)});
        m_received.erase(variable.id);
        m_variableTargets.erase(variable.id);
        checkHolds();
    }
    syncGraph();
    emit changed();
}

void Scenario::removeVariable(quint64 id)
{
    if (!m_variables.removeIf([id](const Variable &v) { return v.id == id; })) return;
    m_received.erase(id);
    m_variableTargets.erase(id);
    dropReferences([address = Address{VariableHolder, QString::number(id)}](const Address &a) { return a == address; });
    checkHolds();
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
    if (m_outputs && address.device < TimelineHolder &&
        m_context.devices.value(address.device, address.path, &number)) return number;
    const auto found = m_values.find({address.device, address.path});
    if (found != m_values.end()) return found->second;
    if (address.device < TimelineHolder && m_context.devices.value(address.device, address.path, &number))
        return number;
    return {};
}

bool Scenario::capturable(const core::tree::ParamInfo &param)
{
    using Param = core::tree::ParamInfo;
    return (param.access & Param::Write) && !param.components() &&
        param.type != Param::Type::Text && param.type != Param::Type::Trigger;
}

QList<Address> Scenario::presetScope() const
{
    QList<Address> result;
    for (const auto *device : m_context.devices.all()) {
        for (const auto &param : m_context.devices.params(device->id)) {
            if (capturable(param))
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

std::optional<double> Scenario::captureValue(const Address &target) const
{
    if (target.device < TimelineHolder) {
        const auto *device = m_context.devices.find(target.device);
        if (!device) return {};
        // OSCQuery capture samples the remote device even when the outputs are off.
        if (device->kind == devices::Kind::OscQuery) {
            double number = 0;
            if (!m_context.devices.online(target.device) || !m_context.devices.value(target.device, target.path, &number)) return {};
            return number;
        }
    }
    return value(target);
}

logic::CaptureScope::Result Scenario::capture(const logic::CaptureScope &scope) const
{
    std::vector<logic::Address> all;
    if (scope.mode == Preset::Scope::Full)
        for (const auto &target : presetScope()) all.push_back(coreAddress(target));
    return scope.capture(all, [this](const logic::Address &a) {
        return captureValue({a.device, QString::fromStdString(a.path)});
    });
}

quint64 Scenario::timelineFromPreset(int index, const QString &name)
{
    if (index < 0 || index >= m_presets.size() || name.trimmed().isEmpty()) return 0;
    const auto preset = m_presets.at(index);
    Animation definition;
    definition.name = name.trimmed().toStdString();
    definition.loop = tl::Loop::Once;
    for (const auto &entry : preset.entries) {
        if (entry.target.device == TimelineHolder) continue;
        auto &track = definition.tracks.emplace_back();
        track.name = addressName(entry.target).toStdString();
        track.holder = entry.target.device;
        track.path = entry.target.path.toStdString();
        auto &key = track.keys.emplace_back();
        key.t = 0;
        key.v = entry.value;
    }
    if (definition.tracks.empty()) return 0;
    const auto id = m_next++;
    definition.id = id;
    m_animations.emplace(id, std::move(definition));
    setCurrentTimeline(id);
    emit changed();
    return id;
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
    for (auto &item : presets) item.syncValues();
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

core::sequence::CueControl::Assessment Scenario::assess(const core::sequence::CueControl &control) const
{
    return control.assess([this](quint64 id) { return value({VariableHolder, QString::number(id)}); },
        [this](quint64 id) {
            if (!connected(id)) return true; // no source, so no heartbeat to lose: its value is what was put in it
            auto seen = m_received.find(id);
            return seen != m_received.end() && (seen->second.lasting || m_uptime.elapsed() - seen->second.time <= HeartbeatMs);
        });
}

bool Scenario::connected(quint64 variable) const
{
    const auto found = std::ranges::find(m_variables, variable, &Variable::id);
    return found != m_variables.end() && found->source.device;
}

bool Scenario::permits(const core::sequence::CueControl &control) const
{
    return assess(control).permitted;
}

void Scenario::cueTimeline(const Sequencer::Step &st)
{
    if (st.action == tl::Action::Play) {
        if (m_fades.contains(st.timeline)) transport(st.timeline, tl::Action::Stop);
        if (st.control.controlled()) m_controls[st.timeline] = st.control;
        else m_controls.erase(st.timeline);
    }
    Sequencer::Host::cueTimeline(st);
}

void Scenario::checkHolds()
{
    m_seq.revokeScenes();
    QList<quint64> lost;
    for (const auto &[id, control] : m_controls)
        if (!permits(control)) lost.append(id);
    using Mode = core::sequence::CueRelease::Mode;
    QList<quint64> presets;
    for (auto id : lost) {
        const auto *a = animation(id);
        if (!a || !m_controls.contains(id)) continue;
        const auto release = m_controls.at(id).release;
        if (release.mode == Mode::Pause && a->state == tl::State::Paused) continue;
        if (release.mode == Mode::Pause || release.mode == Mode::Fade) {
            transport(id, tl::Action::Pause);
            if (release.mode == Mode::Pause) {
                note(tr("Hold released"), tr("Paused · restore input and press Play"));
                continue;
            }
            Fade fade{elapsed(), release, {}};
            for (const auto &[key, owner] : m_owners)
                if (owner == id && m_values.contains(key)) fade.values.emplace(key, m_values.at(key));
            m_controls.erase(id);
            m_fades.emplace(id, std::move(fade));
            note(tr("Hold released"), tr("Fading to zero · %1 s").arg(release.seconds));
        } else {
            transport(id, tl::Action::Stop);
            if (release.mode == Mode::Preset) {
                if (!presets.contains(release.snapshot)) presets.append(release.snapshot);
            }
            else note(tr("Hold released"), tr("Timeline stopped · GO required"));
        }
    }
    // Stop all affected voices before recalling a shared preset once.
    for (auto snapshot : presets)
        if (!recallPreset(snapshot, {}, {})) note(tr("Hold released"), tr("Preset missing or incomplete"));
}

void Scenario::advanceFades()
{
    const double now = elapsed();
    QList<quint64> done;
    for (auto &[id, fade] : m_fades) {
        QScopedValueRollback writing(m_writing, id);
        const bool ended = fade.advance(now, [&](const OutputKey &key, double value) {
            const auto owner = m_owners.find(key);
            if (owner != m_owners.end() && owner->second == id)
                output({key.first, key.second}, value);
        });
        if (ended) done.append(id);
    }
    for (auto id : done) transport(id, tl::Action::Stop);

}

void Scenario::controlTimeline(std::uint64_t id, tl::Action action, double value, tl::Loop loop, int repeat)
{
    auto found = m_animations.find(id);
    if (found == m_animations.end()) return;
    if (action == tl::Action::Stop) {
        m_controls.erase(id);
        m_fades.erase(id);
        std::erase_if(m_owners, [id](const auto &item) { return item.second == id; });
    } else if (action != tl::Action::Pause) {
        if (m_fades.contains(id)) return;
        if (auto it = m_controls.find(id); it != m_controls.end() && !permits(it->second)) return;
    }
    QScopedValueRollback writing(m_writing, quint64(id));
    auto &a = found->second;
    const auto previous = a.state;
    m_player.control(a, action, value, loop, repeat, *this);
    if (previous != a.state) m_driversStale = true;
    const bool playing = a.state == tl::State::Playing;
    const double seconds = a.speed > 0 ? a.passDuration() / a.speed : 0;
    const int passes = a.loop == tl::Loop::Once ? 1 : a.repeat;
    if (previous != a.state || (playing && action == tl::Action::Rewind)) {
        endSpan(id);
        if (playing) {
            if (m_runs.size() >= 500) {
                for (auto it = m_runs.begin(); it != m_runs.end(); ++it) {
                    if (it->end >= 0) { m_runs.erase(it); break; }
                }
            }
            if (m_runs.size() >= 500) m_runs.removeFirst();
            m_runs.append({quint64(id), elapsed(), -1, seconds, passes});
        }
        const auto status = playing ? tr("Playing")
            : a.state == tl::State::Paused ? tr("Paused") : tr("Stopped");
        note(QString::fromStdString(a.name), status);
    } else if (playing) {
        // A seek or a speed can be driven by a track, at each tick: the span goes on, with its new pace
        const auto open = std::find_if(m_runs.rbegin(), m_runs.rend(), [id](const RunSpan &run) { return run.timeline == id && run.end < 0; });
        if (open != m_runs.rend()) {
            open->passDuration = seconds;
            open->passes = passes;
        }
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
    m_fades.clear();
    m_ramps.clear();
    m_owners.clear();
    m_graph.cancelWaiting();
    stopReplay();
    for (const auto &[id, a] : m_animations)
        if (a.state != tl::State::Stopped) transport(id, tl::Action::Stop);
    m_deferredWrites.clear();
}

std::string Preset::key(const Address &target)
{
    const auto path = target.path.toStdString();
    return "/" + std::to_string(target.device) + (path.starts_with('/') ? "" : "/") + path;
}

void Preset::syncValues()
{
    timing.name = name.toStdString();
    timing.values.clear();
    for (const auto &entry : entries)
        timing.values[key(entry.target)] = QJsonDocument(QJsonArray{entry.value}).toJson(QJsonDocument::Compact).toStdString();
}

bool Scenario::recall(int index)
{
    return index >= 0 && index < m_presets.size() && recallPreset(m_presets.at(index).id, {}, {});
}

QString Scenario::presetTargetName(const std::string &path) const
{
    const auto text = QString::fromStdString(path);
    const auto id = text.section('/', 1, 1).toULongLong();
    const auto suffix = text.section('/', 2);
    if (id == TimelineHolder || id == VariableHolder) {
        if (!suffix.isEmpty()) return addressName({id, suffix});
        return id == VariableHolder ? tr("Variables") : tr("Timelines");
    }
    if (!suffix.isEmpty()) return "/" + suffix;
    const auto name = m_context.devices.nameOf(id);
    return name.isEmpty() ? tr("Device %1").arg(id) : name;
}

QString Scenario::cueName(const Sequencer::Step &step, int index) const
{
    if (!step.description.empty()) return QString::fromStdString(step.description);
    if (const auto *a = animation(step.timeline)) return QString::fromStdString(a->name);
    if (step.preset) return presetName(step.preset);
    if (!step.actions.empty()) return tr("%1 actions").arg(step.actions.size());
    return tr("Cue %1").arg(index + 1);
}

int Scenario::presetIndex(quint64 id) const
{
    const auto it = std::ranges::find(m_presets, id, &Preset::id);
    return it == m_presets.end() ? -1 : int(it - m_presets.begin());
}

QString Scenario::presetName(quint64 id) const
{
    return hasPreset(id) ? m_presets.at(presetIndex(id)).name : tr("Missing preset");
}

bool Scenario::hasPreset(std::uint64_t id) const { return presetIndex(id) >= 0; }

const core::tree::Preset *Scenario::preset(quint64 id) const
{
    return hasPreset(id) ? &m_presets.at(presetIndex(id)).timing : nullptr;
}

// Timeline transport commands are events: they keep their delay but never fade.
static bool isCommand(const Address &target)
{
    return target.device == TimelineHolder && !target.path.endsWith("/seek") && !target.path.endsWith("/speed");
}

double Scenario::presetDuration(std::uint64_t id, const Sequencer::StepFade &fade,
                                const core::tree::Preset &overrides) const
{
    if (!hasPreset(id)) return 0;
    const auto &item = m_presets.at(presetIndex(id));
    const auto plan = item.timing.resolved(overrides, fade.seconds, fade.curve);
    double result = 0;
    for (const auto &entry : item.entries) {
        const auto key = Preset::key(entry.target);
        result = std::max(result, plan.delayAt(key) + (isCommand(entry.target) ? 0 : plan.timeAt(key)));
    }
    return result;
}

bool Scenario::recallPreset(std::uint64_t id, const Sequencer::StepFade &fade, const core::tree::Preset &overrides)
{
    if (!hasPreset(id)) return false;
    const auto item = m_presets.at(presetIndex(id));
    const auto plan = item.timing.resolved(overrides, fade.seconds, fade.curve);
    const auto recall = m_ramps.begin(plan.name, elapsed());
    int accepted = 0;
    for (const auto &entry : item.entries) {
        const auto key = Preset::key(entry.target);
        core::tree::PresetRamp ramp;
        ramp.target = entry.value;
        if (overrides.values.contains(key)) {
            const auto goal = overrides.scalar(key);
            if (!goal) continue;
            ramp.target = *goal;
        }
        ramp.delay = plan.delayAt(key);
        ramp.duration = isCommand(entry.target) ? 0 : plan.timeAt(key);
        ramp.curve = plan.curveAt(key);
        if (m_ramps.schedule(recall, {entry.target.device, entry.target.path}, ramp,
                [this](const OutputKey &k) { return value({k.first, k.second}); },
                [this](const OutputKey &k, double v, bool done) { return output({k.first, k.second}, v, done); }))
            ++accepted;
    }
    const auto result = tr("Preset · %1 / %2 values").arg(accepted).arg(item.entries.size());
    m_lastPreset = item.name + " · " + result;
    note(item.name, result);
    return accepted == item.entries.size();
}

void Scenario::advancePresets(bool finish)
{
    m_ramps.advance(elapsed(), finish,
        [this](const OutputKey &key) { return value({key.first, key.second}); },
        [this](const OutputKey &key, double v, bool done) {
            const Address target{key.first, key.second};
            if (!output(target, v, done) && done) {
                m_lastPreset = tr("Preset output failed · %1").arg(addressName(target));
                note(addressName(target), tr("Preset output failed"));
            }
        });
}

void Scenario::finishRecalls() { advancePresets(true); }

void Scenario::simulate(const Address &source, double value)
{
    if (m_replaying || !source.device || source.path.isEmpty() || !std::isfinite(value)) return;
    // The same input again changes nothing: a replay starts from before the last change
    if (!m_lastTest || m_lastTest->source != source || m_lastTest->value != value) m_lastTest = Test{source, value, m_values};
    m_testBaseline.clear();
    for (const auto &[id, a] : m_animations)
        if (a.state == tl::State::Playing) m_testBaseline.append(id);
    input(source, value, now(), true);
}

void Scenario::replay()
{
    if (!m_lastTest || m_replaying || m_recording) return;
    setOutputsEnabled(false);
    restart(m_lastTest->before);
    for (const auto id : m_testBaseline) transport(id, tl::Action::Play);
    input(m_lastTest->source, m_lastTest->value, now(), true);
}

void Scenario::setOutputsEnabled(bool on)
{
    if (m_outputs == on) return;
    if (m_replaying) stopAll(m_seq); // a replay never reaches the devices
    m_outputs = on;
    note(tr("Outputs"), on ? tr("On") : tr("Off"));
    emit outputsChanged(on);
}

bool Scenario::playing() const
{
    return m_seq.anyActive() || m_ramps.active()
        || std::ranges::any_of(m_animations, [](const auto &entry) { return entry.second.state == tl::State::Playing; });
}

bool Scenario::armed(const Trigger &rule) const
{
    if (rule.scene.isEmpty()) return true;
    for (int i = 0; i < m_seq.count(); ++i) {
        const auto row = m_seq.positionOf(i);
        const auto &steps = m_seq.sequence(i).steps;
        if (m_seq.sceneActive(i) && steps[std::size_t(row)].scene == rule.scene.toStdString()) return true;
    }
    return false;
}

void Scenario::syncGraph()
{
    std::vector<logic::Rule> rules;
    rules.reserve(size_t(m_triggers.size()));
    for (const auto &t : m_triggers)
        rules.push_back({coreAddress(t.source), coreAddress(t.target), t.timeline, t.other, t.onlyWhile,
                         t.completed, t.threshold, t.debounce, t.mode, t.retrigger, t.edge});
    // An identical rule keeps its state: a launch waiting, its minimum interval
    m_graph.setRules(std::move(rules));
    seedGraph();
}

void Scenario::seedGraph()
{
    for (const auto &[key, number] : m_values) m_graph.seed({key.first, key.second.toStdString()}, number);
}

// Everything stopped, and the rules as if these values had always been there
void Scenario::restart(Values values)
{
    stopAll(m_seq);
    m_variableTargets.clear();
    m_values = std::move(values);
    m_graph.reset();
    seedGraph();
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
    setOutputsEnabled(false);
    restart(m_sessionInitialValues);
    m_sequenceClock.reset();
    m_sequenceClock.setSequences(m_seq.document().sequences);
    m_sequenceClock.advance([this](auto device, const std::string &path) {
        const auto found = m_sessionInitialValues.find({device, QString::fromStdString(path)});
        return found == m_sessionInitialValues.end() ? std::numeric_limits<double>::quiet_NaN() : found->second;
    }, [](auto, auto) {});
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
    note(tr("Session"), tr("Replay started · outputs off"));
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
    if (m_replaying || !std::isfinite(value)) return;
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
        if (!m_replaying) input(next.source, next.value, next.time, false);
    }
    if (std::exchange(m_overflow, false)) note(tr("Inputs"), tr("Input buffer full · samples dropped"));
}

void Scenario::input(const Address &source, double value, logic::Time time, bool lasting)
{
    if (!std::isfinite(value)) return;
    const QScopedValueRollback pass(m_passTime, std::optional(time));
    if (m_recording) {
        // In the order they are played: one that waited in the queue is recorded with the last one, not before it
        const auto &samples = m_session.samples();
        const auto offset = std::max(samples.empty() ? logic::Time(0) : samples.back().offset, logic::Time(time - m_captureOrigin));
        if (!m_session.append({offset, coreAddress(source), value})) {
            stopRecording();
            note(tr("Session"), tr("Capture limit reached"));
        }
    }
    const QScopedValueRollback cause(m_cause, m_nextCause++);
    if (lasting && !m_replaying) note(addressName(source), tr("Input %1").arg(value));
    evaluate(source, value);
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
        m_received[variable.id] = {time, lasting};
        if (variable.smoothing && this->value(destination)) m_variableTargets[variable.id] = mapped;
        else evaluate(destination, mapped);
    }
}

void Scenario::evaluate(const Address &source, double value)
{
    const auto key = std::pair{source.device, source.path};
    if (!std::isfinite(value) || m_evaluating.size() >= 64 || !m_evaluating.insert(key).second) return;
    const auto address = coreAddress(source);
    m_values[key] = value;
    if (source.device == VariableHolder && value < .5) checkHolds();
    const auto monitored = std::ranges::find_if(m_triggers, [&](const Trigger &rule) {
        return !rule.completed && rule.source == source && rule.timeline != 0;
    });
    if (monitored != m_triggers.end()) {
        if (m_samples.size() >= 2400) m_samples.removeFirst();
        m_samples.append({elapsed(), source, value, monitored->threshold, m_cause});
    }
    m_sequenceClock.advance([&](auto device, const std::string &path) {
        return address.device == device && address.path == path ? value : std::numeric_limits<double>::quiet_NaN();
    }, [this](auto sequence, auto cue) { m_seq.cueById(sequence, cue); });
    m_graph.input(address, value, now(), m_cause,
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
    case Kind::Start: transport(decision.timeline, tl::Action::Play); break;
    case Kind::Stop: transport(decision.timeline, tl::Action::Stop); break;
    case Kind::Missing: note(rule.name, tr("Missing timeline or invalid dependency")); break;
    case Kind::Blocked: note(rule.name, tr("Condition no longer met")); break;
    case Kind::Cooldown: note(rule.name, tr("Ignored · debounce")); break;
    case Kind::Busy: note(rule.name, tr("Ignored · already running")); break;
    case Kind::Waiting: note(rule.name, tr("Waiting for completion")); break;
    }
}

void Scenario::tick()
{
    if (m_ticking || m_draining) return;
    const QScopedValueRollback ticking(m_ticking, true);
    checkHolds();
    advanceFades();
    advancePresets();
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
        input({sample.source.device, QString::fromStdString(sample.source.path)}, sample.value, m_replayOrigin + sample.offset, true);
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

void Scenario::advanceTimelines(double dt, logic::Time time)
{
    const QScopedValueRollback pass(m_passTime, std::optional(time));
    bool active = false;
    QList<quint64> completed;
    for (auto &[id, animation] : m_animations) {
        if (animation.state != tl::State::Playing) continue;
        active = true;
        const QScopedValueRollback writing(m_writing, id);
        m_player.advance(animation, dt, *this);
        if (animation.state == tl::State::Stopped) {
            m_driversStale = true;
            m_controls.erase(id);
            std::erase_if(m_owners, [id](const auto &item) { return item.second == id; });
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
        evaluate(destination, settled ? goal : next);
    }
    const auto status = [this](auto id) { return state(id); };
    const auto send = [this](const auto &decision) { dispatch(decision); };
    for (const auto id : completed)
        m_graph.completed(id, time, m_nextCause++, status, send);
    m_graph.advance(status, send);
    publishTimelineSignals();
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

void Scenario::publishTimelineSignals()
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
                evaluate(signal, number);
            }
        }
    }
}

// The timeline that drives an address: of those playing, the last one (0: none). Kept between the changes of the timelines, as every value
// written asks for it
quint64 Scenario::driver(const OutputKey &key)
{
    if (std::exchange(m_driversStale, false)) {
        m_drivers.clear();
        for (const auto &[id, a] : m_animations) {
            if (a.state != tl::State::Playing) continue;
            for (const auto &track : a.tracks) {
                if (!track.enabled || track.isEvents() || !track.holder || track.path.empty()) continue;
                if (!track.oscillating && track.keys.empty() && !track.isPoint()) continue;
                for (const auto &path : track.drivenPaths()) m_drivers[{track.holder, QString::fromStdString(path)}] = id;
            }
        }
    }
    const auto found = m_drivers.find(key);
    return found == m_drivers.end() ? 0 : found->second;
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
        evaluate(address, value);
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
    const OutputKey key{address.device, address.path};
    if (m_writing && !event) {
        // A later track owner wins without alternating packets each frame.
        if (const auto winner = driver(key); winner > m_writing) {
            if (m_conflicts.size() >= 4096) m_conflicts.erase(m_conflicts.begin());
            if (m_conflicts.emplace(address.device, address.path, winner).second)
                note(addressName(address), tr("Shared target · priority to %1")
                    .arg(QString::fromStdString(m_animations.at(winner).name)));
            return false;
        }
    }
    if (m_outputs && !m_context.devices.send(address.device, address.path, value, event)) return false;
    if (m_writing && !event && (m_controls.contains(m_writing) || m_fades.contains(m_writing)))
        m_owners[key] = m_writing;
    else m_owners.erase(key);
    m_values[key] = value;
    return true;
}

bool Scenario::setNumber(std::uint64_t id, const std::string &path, double value)
{
    if (const auto it = m_controls.find(m_writing); it != m_controls.end() && it->second.weight && id < TimelineHolder) {
        const auto &control = it->second;
        value *= control.factor(this->value({VariableHolder, QString::number(control.weight)}).value_or(0));
    }
    return output({id, QString::fromStdString(path)}, value);
}

bool Scenario::setPoint(std::uint64_t id, const std::string &path, double x, double y)
{
    // NaN: that axis is off, and left alone
    const bool first = std::isnan(x) || setNumber(id, path + "/x", x);
    const bool second = std::isnan(y) || setNumber(id, path + "/y", y);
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
    return id && !address.isEmpty() && (!m_outputs || m_context.devices.sendEvent(id, address, key.args));
}

bool Scenario::currentNumber(std::uint64_t id, const std::string &path, double *value) const
{
    const auto current = this->value({id, QString::fromStdString(path)});
    if (current) *value = *current;
    return current.has_value();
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

} // namespace pxs::scenario
