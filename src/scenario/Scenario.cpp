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
    m_fades.erase(id);
    std::erase_if(m_owners, [id](const auto &item) { return item.second == id; });
    m_controls.erase(id);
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
    for (auto &item : m_presets)
        if (item.entries.removeIf([&](const auto &entry) { return belongs(entry.target); })) item.syncValues();
    m_ramps.cancelIf([&](const OutputKey &key) { return belongs({key.first, key.second}); });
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
    m_received.erase(variable.id);
    m_variableTargets.erase(variable.id);
    checkHolds();
    syncGraph();
    emit changed();
}

void Scenario::removeVariable(quint64 id)
{
    const Address address{VariableHolder, QString::number(id)};
    if (!m_variables.removeIf([id](const Variable &v) { return v.id == id; })) return;
    m_triggers.removeIf([&](const Trigger &r) { return r.source == address || r.target == address; });
    for (auto &item : m_presets)
        if (item.entries.removeIf([&](const auto &entry) { return entry.target == address; })) item.syncValues();
    m_ramps.cancel({address.device, address.path});
    m_values.erase({address.device, address.path});
    m_received.erase(id);
    m_variableTargets.erase(id);
    checkHolds();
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
        // OSCQuery capture samples the remote device even when rehearsing locally.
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
            auto seen = m_received.find(id);
            return seen != m_received.end() && (m_simulation || m_uptime.elapsed() - seen->second <= 750);
        });
}

QString Scenario::waitingFor(const core::sequence::CueControl &control) const
{
    using Gate = core::sequence::CueControl::Condition;
    const auto assessment = assess(control);
    QStringList blockers;
    for (std::size_t i = 0; i < assessment.gates.size(); ++i) {
        const auto gate = assessment.gates[i];
        if (gate == Gate::Unused || gate == Gate::Held) continue;
        const auto name = addressName({VariableHolder, QString::number(control.holds[i])});
        const QString reason = gate == Gate::Missing ? tr("no input") :
            gate == Gate::Expired ? tr("heartbeat lost") : tr("below 0.5");
        const auto label = tr("%1 (%2)").arg(name, reason);
        if (!blockers.contains(label)) blockers.append(label);
    }
    // A cue can be blocked by its weight alone: say which input is missing.
    if (control.weight && !assessment.multiplier)
        blockers.append(tr("%1 (%2)").arg(addressName({VariableHolder, QString::number(control.weight)}), tr("no input")));
    return blockers.isEmpty() ? QString{} : tr("Waiting for %1").arg(blockers.join(", "));
}

bool Scenario::permits(const core::sequence::CueControl &control) const
{
    return assess(control).permitted;
}

QList<Scenario::Cause> Scenario::causes(const Sequencer::Step &step, bool currentCue) const
{
    using Gate = core::sequence::CueControl::Condition;
    using Mode = core::sequence::CueRelease::Mode;
    QList<Cause> rows;
    const auto &control = step.control;
    const auto assessment = assess(control);
    const auto reading = [&](const Address &a) {
        const auto v = value(a);
        return v ? QString::number(*v, 'g', 4) : QStringLiteral("—");
    };
    const auto inputName = [&](const Address &address) {
        if (address.device == VariableHolder) {
            for (const auto &v : m_variables)
                if (v.id == address.path.toULongLong())
                    return v.source.path + "  →  " + v.name + "  " + reading(address);
            return tr("Missing variable #%1").arg(address.path);
        }
        return addressName(address) + "  " + reading(address);
    };
    const auto &release = control.release;
    QString response = tr("Stop");
    if (release.mode == Mode::Pause) response = tr("Pause · manual resume");
    if (release.mode == Mode::Fade) response = tr("Fade to zero · %1 s").arg(release.seconds);
    if (release.mode == Mode::Preset) response = tr("Stop + recall %1").arg(presetName(release.snapshot));
    const QStringList levels{tr("Section"), tr("Group"), tr("Cue")};
    for (int i = 0; i < 3; ++i) {
        const auto gate = assessment.gates[std::size_t(i)];
        if (gate == Gate::Unused) continue;
        const auto state = gate == Gate::Held ? tr("Held") : gate == Gate::Missing ? tr("No input")
            : gate == Gate::Expired ? tr("Heartbeat lost") : tr("Below 0.5");
        rows.append({inputName({VariableHolder, QString::number(control.holds[std::size_t(i)])}),
                     levels[i] + " · " + state, tr("On release · %1").arg(response), gate != Gate::Held});
    }
    if (control.weight) {
        rows.append({inputName({VariableHolder, QString::number(control.weight)}),
            tr("Weight · %1% depth").arg(qRound(control.depth * 100)),
            assessment.multiplier ? tr("Numeric outputs × %1").arg(*assessment.multiplier, 0, 'f', 2)
                                  : tr("Waiting for first value"), !assessment.multiplier});
    }
    const auto describe = [&](const Sequencer::Step &action, QString source, QString condition, bool waiting) {
        if (action.preset) {
            if (!hasPreset(action.preset)) rows.append({source, tr("Missing preset"), {}, true});
            else {
                const auto &preset = m_presets.at(presetIndex(action.preset));
                if (preset.entries.empty()) rows.append({source, preset.name, tr("Empty preset")});
                for (const auto &entry : preset.entries)
                    rows.append({source, preset.name, addressName(entry.target) + " ← " + QString::number(entry.value), waiting});
            }
            return;
        }
        const auto *a = animation(action.timeline);
        if (!a) {
            rows.append({source, condition, action.sequence ? tr("Start sequence #%1").arg(action.sequence) : tr("Missing timeline"), !action.sequence});
            return;
        }
        const auto name = QString::fromStdString(a->name);
        const auto fade = m_fades.find(action.timeline);
        const auto state = fade != m_fades.end() ? tr("Fading %1%").arg(qRound(100 * fade->second.gain(elapsed())))
            : a->state == tl::State::Playing ? tr("Playing") : a->state == tl::State::Paused ? tr("Paused") : tr("Stopped");
        const auto title = condition + " · " + name;
        bool any = false;
        for (const auto &track : a->tracks) {
            if (!track.enabled || !track.holder) continue;
            const Address target{track.holder, QString::fromStdString(track.path)};
            rows.append({source, title, state + "   " + target.path + "   " + reading(target), waiting});
            any = true;
        }
        if (!any) rows.append({source, title, state, waiting});
    };
    const auto cue = currentCue ? tr("Current cue") : assessment.permitted ? tr("Ready for GO") : tr("GO blocked");
    const auto describeAction = [&](const Sequencer::Step &action) {
        const auto verb = action.action == tl::Action::Stop ? tr("Stop") : action.action == tl::Action::Pause ? tr("Pause")
            : action.action == tl::Action::Play ? tr("Play") : tr("Control");
        describe(action, cue, verb, !assessment.permitted);
    };
    if (step.actions.empty()) describeAction(step);
    else for (const auto &action : step.actions) describeAction(action);
    for (int index = 0; index < m_triggers.size(); ++index) {
        const auto &rule = m_triggers[index];
        if (!rule.scene.isEmpty() && rule.scene.toStdString() != step.scene) continue;
        const auto related = [&](const Sequencer::Step &action) {
            if (!action.timeline) return false;
            if (rule.timeline == action.timeline || rule.completed == action.timeline
                || rule.onlyWhile == action.timeline || rule.other == action.timeline) return true;
            const auto *a = animation(action.timeline);
            return a && std::ranges::any_of(a->tracks, [&](const auto &track) {
                return track.enabled && track.holder == rule.source.device && track.path == rule.source.path.toStdString();
            });
        };
        if (rule.scene.isEmpty() && !related(step) && !std::ranges::any_of(step.actions, related)) continue;
        auto input = rule.completed ? tr("Completion #%1").arg(rule.completed) : inputName(rule.source);
        auto condition = !rule.timeline ? tr("Relay") : rule.completed ? tr("On completion")
            : QString("%1 %2").arg(rule.edge == Trigger::Edge::Rising ? "↑" : "↓").arg(rule.threshold);
        const bool active = armed(rule) && (!rule.onlyWhile || state(rule.onlyWhile) == logic::State::Playing);
        const auto last = value(rule.source);
        const bool rearm = rule.timeline && !rule.completed && last
            && ((*last >= rule.threshold) == (rule.edge == Trigger::Edge::Rising));
        const bool queued = m_waiting.contains(size_t(index));
        if (queued) condition += tr(" · queued");
        else if (!active) condition += tr(" · inactive");
        else if (rearm) condition += rule.edge == Trigger::Edge::Rising ? tr(" · reset below threshold") : tr(" · reset above threshold");
        else condition += tr(" · armed");
        if (rule.timeline) describe({.timeline = rule.timeline}, input, condition, !active || queued || rearm);
        else rows.append({input, condition, addressName(rule.target) + "  " + reading(rule.target), !active});
    }
    return rows;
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
    m_fades.clear();
    m_ramps.clear();
    m_owners.clear();
    m_graph.cancelWaiting();
    m_waiting.clear();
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
    m_received.clear();
    m_controls.clear();
    m_values.clear();
    m_graph.reset();
    m_waiting.clear();
    m_variableTargets.clear();
    emit simulationChanged(on);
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
    // Scene bindings live outside the core rules and may change independently.
    m_graph.setRules(std::move(rules));
    m_graph.reset();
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
    if (m_simulation && !m_replaying) note(addressName(source), tr("Input %1").arg(value));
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
        m_received[variable.id] = m_uptime.elapsed();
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
        note(rule.name, tr("Condition no longer met"));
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
    const OutputKey key{address.device, address.path};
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
