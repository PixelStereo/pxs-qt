// Why a cue waits, and what a cue does: the reasons told to the operator. Reads the show, changes nothing.
#include <pxs/Scenario.h>

#include <algorithm>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace logic = core::scenario;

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
                    return (v.source.device ? v.source.path + "  →  " : QString()) + v.name + "  " + reading(address);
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
        const bool queued = m_graph.waiting(size_t(index));
        if (queued) condition += tr(" · queued");
        else if (!active) condition += tr(" · inactive");
        else if (rearm) condition += rule.edge == Trigger::Edge::Rising ? tr(" · reset below threshold") : tr(" · reset above threshold");
        else condition += tr(" · armed");
        if (rule.timeline) describe({.timeline = rule.timeline}, input, condition, !active || queued || rearm);
        else rows.append({input, condition, addressName(rule.target) + "  " + reading(rule.target), !active});
    }
    return rows;
}

} // namespace pxs::scenario
