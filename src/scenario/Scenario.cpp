#include <pxs/Scenario.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QScopedValueRollback>
#include <algorithm>
#include <cmath>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace anim = core::animation;
namespace logic = core::scenario;

namespace {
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
        if ((!m_simulation || m_recording) && !m_replaying && !m_ticking && !m_writing)
            input({device, path}, value);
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
    m_player.clearHistory(0, id);
    m_positions.erase(id);
    endSpan(id);
    if (m_current == id)
        setCurrentTimeline(m_animations.empty() ? 0 : m_animations.begin()->first);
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
    m_triggers = std::move(triggers);
    syncGraph();
    emit changed();
}

void Scenario::setPresets(QList<Preset> presets)
{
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
    stopReplay();
    for (const auto &[id, a] : m_animations)
        if (a.state != tl::State::Stopped) transport(id, tl::Action::Stop);
}

bool Scenario::recall(int index)
{
    if (index < 0 || index >= m_presets.size()) return false;
    const auto &preset = m_presets[index];
    const bool sent = output(preset.target, preset.value, true);
    note(preset.name, sent ? tr("Preset recalled") : tr("Target unavailable"));
    return sent;
}

QString Scenario::snapshotName(quint64 id) const
{
    return hasSnapshot(id) ? m_presets[int(id - 1)].name : tr("Missing preset");
}

bool Scenario::hasSnapshot(std::uint64_t id) const { return id > 0 && id <= std::uint64_t(m_presets.size()); }

bool Scenario::recallSnapshot(std::uint64_t id, const Sequencer::StepFade &)
{
    return hasSnapshot(id) && recall(int(id - 1));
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
    for (const auto id : m_testBaseline) transport(id, tl::Action::Play);
    input(m_lastTest->first, m_lastTest->second);
}

void Scenario::setSimulation(bool on)
{
    if (m_simulation == on) return;
    if (m_recording) stopRecording();
    stopAll(m_seq);
    m_simulation = on;
    m_values.clear();
    m_graph.reset();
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

void Scenario::input(Address source, double value, logic::Time logicalTime)
{
    if (!std::isfinite(value) || (m_replaying && logicalTime < 0)) return;
    const auto address = coreAddress(source);
    if (m_recording && !m_session.append({m_sessionClock.elapsed(), address, value})) {
        stopRecording();
        note(tr("Session"), tr("Capture limit reached"));
    }
    const QScopedValueRollback cause(m_cause, m_nextCause++);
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
    m_graph.input(address, value, logicalTime < 0 ? m_uptime.elapsed() : logicalTime, m_cause,
                  [this](auto id) { return state(id); },
                  [this](const auto &decision) { dispatch(decision); });
}

void Scenario::dispatch(const logic::Decision &decision)
{
    using Kind = logic::Decision::Kind;
    const auto &rule = m_triggers[qsizetype(decision.rule)];
    const QScopedValueRollback cause(m_cause, quint64(decision.cause));
    switch (decision.kind) {
    case Kind::Crossed:
        note(addressName(rule.source), tr("Threshold crossed · %1").arg(decision.value));
        break;
    case Kind::Relay: output(rule.target, decision.value); break;
    case Kind::Start: transport(decision.timeline, tl::Action::Play); break;
    case Kind::Stop: transport(decision.timeline, tl::Action::Stop); break;
    case Kind::Missing: note(rule.name, tr("Missing timeline or invalid dependency")); break;
    case Kind::Blocked: note(rule.name, tr("Required timeline is not playing")); break;
    case Kind::Cooldown: note(rule.name, tr("Ignored · debounce")); break;
    case Kind::Busy: note(rule.name, tr("Ignored · already running")); break;
    case Kind::Waiting: note(rule.name, tr("Waiting for completion")); break;
    }
}

void Scenario::tick()
{
    if (m_ticking) return;
    const QScopedValueRollback ticking(m_ticking, true);
    const double dt = double(m_clock.nsecsElapsed()) / 1e9;
    m_clock.restart();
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
    const auto status = [this](auto id) { return state(id); };
    const auto send = [this](const auto &decision) { dispatch(decision); };
    for (const auto id : completed)
        m_graph.completed(id, m_uptime.elapsed(), m_nextCause++, status, send);
    m_graph.advance(status, send);
    if (m_replaying) {
        for (const auto &sample : m_session.due(m_sessionClock.elapsed()))
            input({sample.source.device, QString::fromStdString(sample.source.path)}, sample.value, m_replayOrigin + sample.offset);
        if (m_session.finished()) {
            stopReplay();
            note(tr("Session"), tr("All recorded inputs replayed"));
        }
    }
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
    return m_context.devices.nameOf(a.device) + "  " + a.path;
}

bool Scenario::output(Address address, double value, bool event)
{
    if (!address.device || address.path.isEmpty() || !std::isfinite(value)) return false;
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
    if (key.args.empty()) return output({id, address}, key.v, true);
    return id && !address.isEmpty() && (m_simulation || m_context.devices.sendEvent(id, address, key.args));
}

bool Scenario::currentNumber(std::uint64_t id, const std::string &path, double *value) const
{
    const auto name = QString::fromStdString(path);
    if (!m_simulation) return m_context.devices.value(id, name, value);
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
    return m_context.devices.params(id);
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
    QJsonArray timelines, rules, presets, positions, samples, baseline, initialValues;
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
    for (const auto &p : m_presets)
        presets.append(QJsonObject{{"name", p.name}, {"target", saveAddress(p.target)}, {"value", p.value}});
    return {{"timelines", timelines}, {"sequences", QJsonDocument::fromJson(QByteArray::fromStdString(m_seq.toJson())).object()},
            {"triggers", rules}, {"presets", presets}, {"current", idText(m_current)}, {"nextId", idText(m_next)},
            {"positions", positions}, {"session", QJsonObject{{"samples", samples}, {"baseline", baseline}, {"initialValues", initialValues}}}};
}

bool Scenario::fromJson(const QJsonObject &object)
{
    using core::sequence::documentFromJson;
    if (!object["timelines"].isArray() || !object["sequences"].isObject()
        || !object["triggers"].isArray() || !object["presets"].isArray()) return false;
    const auto sequence = documentFromJson(QJsonDocument(object["sequences"].toObject()).toJson().toStdString());
    if (!sequence) return false;

    std::map<quint64, Animation> loaded;
    quint64 next = std::max<quint64>(readId(object["nextId"]), 1);
    for (const auto &entry : object["timelines"].toArray()) {
        auto animation = anim::animationFromJson(QJsonDocument(entry.toObject()).toJson().toStdString());
        if (!animation || !animation->id || animation->id >= std::numeric_limits<quint64>::max() - 1
            || loaded.contains(animation->id)) return false;
        next = std::max(next, quint64(animation->id) + 1);
        loaded.emplace(animation->id, std::move(*animation));
    }
    if (next >= std::numeric_limits<quint64>::max() - 1) return false;
    QList<Trigger> triggers;
    for (const auto &entry : object["triggers"].toArray()) {
        const auto t = entry.toObject();
        const int mode = t["mode"].toInt(-1), retrigger = t["retrigger"].toInt(-1);
        const int edge = t["edge"].toInt(-1);
        if (mode < 0 || mode > 2 || retrigger < 0 || retrigger > 2 || edge < 0 || edge > 1) return false;
        const auto position = t["position"].toArray();
        triggers.append({t["name"].toString(), readAddress(t["source"]), readAddress(t["target"]),
            readId(t["timeline"]), readId(t["other"]), t["threshold"].toDouble(0.65),
            qBound(0, t["debounce"].toInt(300), 60000), Trigger::Mode(mode), Trigger::Retrigger(retrigger),
            readId(t["onlyWhile"]), Trigger::Edge(edge), readId(t["completed"]),
            position.size() == 2 ? std::optional(QPointF(position[0].toDouble(), position[1].toDouble())) : std::nullopt});
    }
    QList<Preset> presets;
    for (const auto &entry : object["presets"].toArray()) {
        const auto p = entry.toObject();
        presets.append({p["name"].toString(), readAddress(p["target"]), p["value"].toDouble()});
    }
    logic::Session session;
    const auto stored = object["session"].toObject();
    for (const auto &entry : stored["samples"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() != 4 || !session.append({row[0].toInteger(-1),
                {readId(row[1]), row[2].toString().toStdString()}, row[3].toDouble(NAN)})) return false;
    }
    stopRecording();
    stopAll(m_seq);
    m_session = std::move(session);
    m_sessionBaseline.clear();
    m_sessionInitialValues.clear();
    m_positions.clear();
    for (const auto &entry : stored["baseline"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() == 2) m_sessionBaseline.emplace(readId(row[0]), row[1].toDouble());
    }
    for (const auto &entry : stored["initialValues"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() == 3) m_sessionInitialValues.emplace(std::pair{readId(row[0]), row[1].toString()}, row[2].toDouble());
    }
    for (const auto &entry : object["positions"].toArray()) {
        const auto row = entry.toArray();
        if (row.size() == 3) m_positions.emplace(readId(row[0]), QPointF(row[1].toDouble(), row[2].toDouble()));
    }
    m_animations = std::move(loaded);
    m_player.clear();
    m_next = next;
    m_current = readId(object["current"]);
    if (!animation(m_current)) m_current = m_animations.empty() ? 0 : m_animations.begin()->first;
    m_triggers = std::move(triggers);
    syncGraph();
    m_presets = std::move(presets);
    m_values.clear();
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
