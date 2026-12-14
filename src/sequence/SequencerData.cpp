// Sequences: what is kept of them: the steps and the timing profiles as JSON, and the empty state.
#include "pxs/Sequencer.h"

#include <iterator>
#include <limits>

#include <QJsonArray>
#include <QThread>
#include <cmath>
#include <QTimer>

namespace pxs {

namespace {

QJsonObject rulesToJson(const std::map<QString, StepFade::Rule> &rules)
{
    QJsonObject out;
    for (const auto &[key, rule] : rules) {
        if (rule.isEmpty()) continue;
        QJsonObject r;
        if (rule.time >= 0) r["time"] = rule.time;
        if (rule.delay >= 0) r["delay"] = rule.delay;
        if (rule.curve >= 0) r["curve"] = rule.curve;
        if (rule.anchor >= 0) r["anchor"] = rule.anchor;
        if (rule.offset != 0) r["offset"] = rule.offset;
        out[key] = r;
    }
    return out;
}

std::map<QString, StepFade::Rule> rulesFromJson(const QJsonObject &rules)
{
    std::map<QString, StepFade::Rule> out;
    for (auto it = rules.begin(); it != rules.end(); ++it) {
        const QJsonObject r = it.value().toObject();
        StepFade::Rule rule;
        rule.time = r.contains("time") ? std::clamp(r.value("time").toDouble(-1), -1.0, 3600.0) : -1;
        rule.delay = r.contains("delay") ? std::clamp(r.value("delay").toDouble(-1), -1.0, 3600.0) : -1;
        rule.curve = std::clamp(r.value("curve").toInt(-1), -1, 255);
        rule.anchor = std::clamp(r.value("anchor").toInt(-1), -1, 2);
        rule.offset = std::clamp(r.value("offset").toDouble(0), -3600.0, 3600.0);
        if (!rule.isEmpty()) out[it.key()] = rule;
    }
    return out;
}

} // namespace

QJsonObject Sequencer::stepToJson(const Step &st)
{
    QJsonObject o;
    if (st.sequence)
        o["sequence"] = QString::number(st.sequence);
    else if (st.preset)
        o["preset"] = QString::number(st.preset);
    else if (st.timeline) {
        static const char *const actions[] = {"play", "pause", "stop", "rewind", "seek", "loop_mode", "speed"};
        o["timeline"] = QString::number(st.timeline);
        o["action"] = QString::fromLatin1(actions[std::clamp(int(st.action), 0, 6)]);
        if (st.action == pxs::core::timeline::Action::Seek)
            o["time"] = st.seekTime;
        if (st.action == pxs::core::timeline::Action::Speed)
            o["speed"] = st.speed;
        if (st.action == pxs::core::timeline::Action::LoopMode) {
            o["loop"] = pxs::timeline::loopKey(st.loop);
            if (st.repeat > 0)
                o["repeat"] = st.repeat;
        }
    } else {
        o["snapshot"] = QString::number(st.snapshot);
    }
    if (!st.description.isEmpty())
        o["description"] = st.description;
    if (st.fadeOverride >= 0 && (st.snapshot || st.preset)) o["fade_override"] = st.fadeOverride;
    if ((st.fadeMode != StepFade::Mode::Follow || st.fadeModeSet) && (st.snapshot || st.preset))
        o["fade_mode"] = st.fadeMode == StepFade::Mode::Scale ? QStringLiteral("scale") : st.fadeMode == StepFade::Mode::Uniform ? QStringLiteral("uniform") : QStringLiteral("follow");
    if (st.fadeProfile && (st.snapshot || st.preset)) o["profile"] = QString::number(st.fadeProfile);
    if (st.fadeCurve >= 0 && (st.snapshot || st.preset)) o["fade_curve"] = st.fadeCurve;
    if (!st.fadeRules.empty() && (st.snapshot || st.preset)) {
        const QJsonObject rules = rulesToJson(st.fadeRules);
        if (!rules.isEmpty()) o["fade_rules"] = rules;
    }
    if (st.preset && (!st.presetOverrides.isEmpty() || !st.presetOverrides.times.empty() || !st.presetOverrides.delays.empty() || !st.presetOverrides.curves.empty()))
        o["preset_overrides"] = QString::fromStdString(st.presetOverrides.toJson());
    if (st.preWait > 0)
        o["pre_wait"] = st.preWait;
    if (st.postWait > 0)
        o["post_wait"] = st.postWait;
    if (st.quantize > 0)
        o["quantize"] = st.quantize;
    if (st.next != StepContinue::Wait)
        o["continue"] = "auto_follow";
    if (st.at >= 0)
        o["at"] = st.at;
    if (!st.open)
        o["closed"] = true;
    if (st.folder)
        o["folder"] = QString::number(st.folder);
    if (!st.actions.empty()) {
        QJsonArray actions;
        for (auto action : st.actions) {
            action.actions.clear();
            actions.append(stepToJson(action));
        }
        o["actions"] = actions;
    }
    return o;
}

Sequencer::Step Sequencer::stepFromJson(const QJsonObject &so)
{
    Step st;
    st.sequence = so.value("sequence").toString().toULongLong();
    st.preset = st.sequence ? 0 : so.value("preset").toString().toULongLong();
    st.snapshot = so.value("snapshot").toString().toULongLong();
    st.timeline = so.value("timeline").toString().toULongLong();
    if (st.sequence || st.preset)
        st.snapshot = st.timeline = 0;
    if (st.timeline) {
        const QString a = so.value("action").toString();
        st.action = a == "pause"       ? pxs::core::timeline::Action::Pause
                    : a == "stop"      ? pxs::core::timeline::Action::Stop
                    : a == "rewind"    ? pxs::core::timeline::Action::Rewind
                    : a == "seek"      ? pxs::core::timeline::Action::Seek
                    : a == "loop_mode" ? pxs::core::timeline::Action::LoopMode
                    : a == "speed"     ? pxs::core::timeline::Action::Speed
                                       : pxs::core::timeline::Action::Play;
        st.speed = std::clamp(so.value("speed").toDouble(1), 0.0, 10.0);
        st.seekTime = std::max(0.0, so.value("time").toDouble(0));
        st.loop = pxs::timeline::loopFromKey(so.value("loop").toString());
        st.repeat = std::clamp(so.value("repeat").toInt(0), 0, 100000);
        st.snapshot = 0;
    }
    st.description = so.value("description").toString();
    st.fadeOverride = std::clamp(so.value("fade_override").toDouble(-1), -1.0, 3600.0);
    { // a mode it does not know: Follow, as a project written before the modes plays
        const QString mode = so.value("fade_mode").toString();
        st.fadeMode = mode == QLatin1String("scale") ? StepFade::Mode::Scale
                    : mode == QLatin1String("uniform") ? StepFade::Mode::Uniform : StepFade::Mode::Follow;
        st.fadeModeSet = mode == QLatin1String("follow") || st.fadeMode != StepFade::Mode::Follow; // "follow" said: its own, over a profile's
        st.fadeProfile = so.value("profile").toString().toULongLong();
    }
    st.fadeCurve = std::clamp(so.value("fade_curve").toInt(-1), -1, 255);
    st.fadeRules = rulesFromJson(so.value("fade_rules").toObject());
    st.presetOverrides = pxs::core::tree::Preset::fromJson(so.value("preset_overrides").toString().toStdString());
    st.preWait = std::clamp(so.value("pre_wait").toDouble(0), 0.0, 3600.0);
    st.postWait = std::clamp(so.value("post_wait").toDouble(0), 0.0, 3600.0);
    st.quantize = std::clamp(so.value("quantize").toDouble(0), 0.0, 64.0);
    const QString c = so.value("continue").toString();
    st.next = c == "auto_follow" ? StepContinue::AutoFollow : StepContinue::Wait;
    const double at = so.value("at").toDouble(-1);
    st.at = std::isfinite(at) && at >= 0 ? at : -1;
    st.open = !so.value("closed").toBool();
    st.folder = so.value("folder").toString().toULongLong();
    // Only one group level is accepted, bounded before parsing clipboard/project data.
    const auto actions = so.value("actions").toArray();
    for (int i = 0; i < std::min(64, int(actions.size())); ++i) {
        auto item = actions[i].toObject();
        item.remove("actions");
        Step action = stepFromJson(item);
        action.next = StepContinue::Wait;
        action.at = -1;
        st.actions.push_back(std::move(action));
    }
    if (!st.actions.empty())
        st.snapshot = st.timeline = st.preset = st.sequence = 0;
    return st;
}

std::vector<Sequencer::TimingProfile> Sequencer::profiles() const
{
    QMutexLocker lk(&m_mutex);
    return m_profiles;
}

void Sequencer::setProfiles(const std::vector<TimingProfile> &profiles)
{
    {
        QMutexLocker lk(&m_mutex);
        m_profiles = profiles;
        for (const TimingProfile &p : m_profiles) m_nextProfileId = std::max(m_nextProfileId, p.id + 1);
    }
    emit changed();
}

quint64 Sequencer::addProfile(const QString &name, const StepFade &fade)
{
    quint64 id;
    {
        QMutexLocker lk(&m_mutex);
        id = m_nextProfileId++;
        TimingProfile p;
        p.id = id;
        p.name = name;
        p.fade = fade;
        p.fade.profile = 0;
        m_profiles.push_back(p);
    }
    emit changed();
    return id;
}

// A step's fade as the host plays it: the step's own seconds, mode, curve and rules, over its profile's
StepFade Sequencer::resolvedFade(const Step &step) const { return resolvedFade(step.fade()); }

StepFade Sequencer::resolvedFade(const StepFade &own) const
{
    StepFade f = own;
    if (f.profile) {
        QMutexLocker lk(&m_mutex);
        const auto found = std::find_if(m_profiles.begin(), m_profiles.end(), [&](const TimingProfile &p) { return p.id == f.profile; });
        if (found != m_profiles.end()) {
            const StepFade &base = found->fade;
            if (f.seconds < 0) f.seconds = base.seconds;
            if (!f.modeSet) f.mode = base.mode;
            if (f.curve < 0) f.curve = base.curve;
            for (const auto &[key, rule] : base.rules) {
                StepFade::Rule merged = rule;
                const auto own = f.rules.find(key);
                if (own != f.rules.end()) { // what the step says of it wins, field by field
                    const StepFade::Rule &r = own->second;
                    if (r.time >= 0) merged.time = r.time;
                    if (r.delay >= 0) merged.delay = r.delay;
                    if (r.curve >= 0) merged.curve = r.curve;
                    if (r.anchor >= 0) merged.anchor = r.anchor;
                    if (r.offset != 0) merged.offset = r.offset;
                }
                f.rules[key] = merged;
            }
        }
    }
    f.profile = 0;
    f.modeSet = false;
    return f;
}

QJsonArray Sequencer::profilesToJson() const
{
    QMutexLocker lk(&m_mutex);
    QJsonArray out;
    for (const TimingProfile &p : m_profiles) {
        QJsonObject o{{"id", QString::number(p.id)}, {"name", p.name}};
        if (p.fade.seconds >= 0) o["seconds"] = p.fade.seconds;
        if (p.fade.mode != StepFade::Mode::Follow)
            o["mode"] = p.fade.mode == StepFade::Mode::Scale ? QStringLiteral("scale") : QStringLiteral("uniform");
        if (p.fade.curve >= 0) o["curve"] = p.fade.curve;
        const QJsonObject rules = rulesToJson(p.fade.rules);
        if (!rules.isEmpty()) o["rules"] = rules;
        out.append(o);
    }
    return out;
}

void Sequencer::profilesFromJson(const QJsonArray &a)
{
    std::vector<TimingProfile> profiles;
    for (const QJsonValue &v : a) {
        const QJsonObject o = v.toObject();
        TimingProfile p;
        p.id = o.value("id").toString().toULongLong();
        if (!p.id) continue;
        p.name = o.value("name").toString();
        p.fade.seconds = o.contains("seconds") ? std::clamp(o.value("seconds").toDouble(-1), -1.0, 3600.0) : -1;
        const QString mode = o.value("mode").toString();
        p.fade.mode = mode == QLatin1String("scale") ? StepFade::Mode::Scale : mode == QLatin1String("uniform") ? StepFade::Mode::Uniform : StepFade::Mode::Follow;
        p.fade.curve = std::clamp(o.value("curve").toInt(-1), -1, 255);
        p.fade.rules = rulesFromJson(o.value("rules").toObject());
        profiles.push_back(p);
    }
    setProfiles(profiles);
}

QJsonArray Sequencer::toJson() const
{
    QMutexLocker lk(&m_mutex);
    QJsonArray out;
    for (const Sequence &s : m_sequences) {
        QJsonArray steps;
        for (const Step &st : s.steps) {
            const auto o = stepToJson(st);
            steps.append(o);
        }
        QJsonObject so{{"id", QString::number(m_sequenceIds[size_t(out.size())])},
                       {"name", s.name},
                       {"loop", s.loop},
                       {"beats", s.beats},
                       {"tracking", s.tracking},
                       {"edit_mode", s.editMode},
                       {"steps", steps}};
        if (!s.closedFolders.empty()) {
            QJsonArray closed;
            for (quint64 folder : s.closedFolders) closed.append(QString::number(folder));
            so["closed_folders"] = closed;
        }
        if (!s.clockParam.isEmpty()) so["timecode"] = QJsonObject{{"layer", QString::number(s.clockLayer)}, {"param", s.clockParam}};
        out.append(so);
    }
    return out;
}

void Sequencer::fromJson(const QJsonArray &a, int current)
{
    QMutexLocker lk(&m_mutex);
    clear(); // invalidate queued commands before persistent sequence identities can be restored
    // Missing targets remain missing: never give their identity to a newly added sequence.
    for (const auto &value : a) {
        const auto o = value.toObject();
        m_nextSequenceId = std::max(m_nextSequenceId, o.value("id").toString().toULongLong() + 1);
        for (const auto &value : o.value("steps").toArray()) {
            const auto step = stepFromJson(value.toObject());
            m_nextSequenceId = std::max(m_nextSequenceId, step.sequence + 1);
            for (const auto &action : step.actions)
                m_nextSequenceId = std::max(m_nextSequenceId, action.sequence + 1);
        }
    }
    QSet<quint64> seen;
    for (const QJsonValue &v : a) {
        const QJsonObject o = v.toObject();
        quint64 id = o.value("id").toString().toULongLong();
        if (!id || seen.contains(id)) id = m_nextSequenceId++;
        seen.insert(id);
        m_sequenceIds.push_back(id);
        Sequence s;
        s.name = o.value("name").toString();
        s.loop = o.value("loop").toBool(false);
        s.beats = o.value("beats").toBool(false);
        s.tracking = o.value("tracking").toBool(true);
        s.editMode = o.value("edit_mode").toBool(false);
        for (const QJsonValue &closed : o.value("closed_folders").toArray()) s.closedFolders.push_back(closed.toString().toULongLong());
        const QJsonObject clock = o.value("timecode").toObject();
        s.clockLayer = clock.value("layer").toString().toULongLong();
        s.clockParam = clock.value("param").toString();
        for (const QJsonValue &sv : o.value("steps").toArray()) {
            const QJsonObject so = sv.toObject();
            Step st = stepFromJson(so);
            st.runtimeId = m_nextStepId++;
            s.steps.push_back(st);
        }
        m_sequences.push_back(s);
    }
    m_positions.assign(m_sequences.size(), -1);
    m_current = m_sequences.empty() ? -1 : std::clamp(current, 0, int(m_sequences.size()) - 1);
    m_startupSequence = -1; // chosen by the project after sequences are parsed
    m_startupStep = 0;
    m_startupGo = true;
    m_runs.clear();
}

void Sequencer::clear()
{
    m_loadedNext.clear();
    QMutexLocker lk(&m_mutex);
    for (auto &[owner, token] : m_commandTokens) *token = false;
    m_commandTokens.clear();
    m_sequences.clear();
    m_profiles.clear();
    m_nextProfileId = 1;
    m_stepStartedNs.clear();
    m_positions.clear();
    m_sequenceIds.clear();
    m_startupSequence = -1;
    m_startupStep = 0;
    m_startupGo = true;
    m_current = -1;
    m_runs.clear();
    m_pendingSnapshots.clear();
    m_recordedRecalls.clear();
    ++m_generation;
}

} // namespace pxs
