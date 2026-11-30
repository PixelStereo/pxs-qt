#include "AnimPlayer.h"

#include <algorithm>
#include <limits>

namespace {
constexpr double kNoValueD = std::numeric_limits<double>::quiet_NaN();
}

bool AnimPlayer::advance(Animation &a, double dt, AnimSink &sink, std::vector<double> *values)
{
    if (a.state != AnimState::Playing) return false; // a stopped or paused timeline holds where it is
    const double from = a.clock;
    const bool going = a.advance(dt);
    apply(a, dt, sink, values);
    fireEvents(a, from, a.clock, false, sink);
    if (!going) { // over: its last values stay, it is back at its start
        a.state = AnimState::Stopped;
        a.clock = 0;
        a.oscillatorOffset = 0;
        a.reversed = false;
    }
    return going;
}

void AnimPlayer::control(Animation &a, AnimAction action, double time, AnimLoop loop, int repeat, AnimSink &sink, std::vector<double> *values)
{
    if (action == AnimAction::Rewind || action == AnimAction::Stop || action == AnimAction::Seek ||
        (action == AnimAction::Play && a.state == AnimState::Stopped))
        clearHistory(0, a.id);
    // What the action does to the transport is pxs-core's; around it, what the apps share: the capture, the values set at once, the
    // events at the start
    const bool fresh = a.control(action, time, loop, repeat);
    switch (action) {
    case AnimAction::Play:
        if (fresh) {
            capture(a, sink);
            fireEvents(a, 0, 0, true, sink); // the events at the start
        }
        apply(a, 0, sink, values); // its first values now, not a frame later
        break;
    case AnimAction::Rewind:
        capture(a, sink);
        apply(a, 0, sink, values);
        if (a.state == AnimState::Playing) fireEvents(a, 0, 0, true, sink); // played again from the start
        break;
    case AnimAction::Seek:
        if (fresh) capture(a, sink);
        apply(a, 0, sink, values);
        break;
    default:
        break;
    }
}

void AnimPlayer::capture(Animation &a, AnimSink &sink)
{
    for (AnimTrack &t : a.tracks) {
        double v = 0;
        const bool cur = !t.oscillator && !t.keys.empty() && t.keys.front().isCurrentValue;
        t.captured = cur && !t.color && sink.currentNumber(t.layer, t.param, &v) ? v : kNoValueD;
        t.capturedRgb = AnimTrack().capturedRgb;
        if (cur && t.color) sink.currentColor(t.layer, t.param, &t.capturedRgb);
        if (t.isPoint()) for (auto &axis : t.axes) {
            const bool current = !axis.oscillator && !axis.keys.empty() && axis.keys.front().isCurrentValue;
            axis.captured = current && sink.currentNumber(t.layer, axis.param, &v) ? v : kNoValueD;
        }
    }
}

void AnimPlayer::apply(const Animation &a, double dt, AnimSink &sink, std::vector<double> *values)
{
    const double pos = a.position(), played = a.played();
    if (values) values->assign(a.tracks.size(), kNoValueD);
    for (size_t index = 0; index < a.tracks.size(); ++index) {
        const AnimTrack &t = a.tracks[index];
        if (!t.enabled || t.param.isEmpty() || t.event) continue;
        if (t.isPoint()) {
            std::array<double, 2> v{kNoValueD, kNoValueD};
            for (int c = 0; c < 2; ++c) {
                const AnimTrack &axis = t.axes[size_t(c)];
                if (axis.enabled)
                    v[size_t(c)] = filter(t.layer, a.id, t.param + (c ? "/y" : "/x"), axis.dataFilters, axis.valueAt(pos, played), dt, played);
            }
            sink.setPoint(t.layer, t.param, v[0], v[1]);
            continue;
        }
        if (t.color) {
            auto rgb = t.colorAt(pos);
            for (int c = 0; c < 3; ++c)
                rgb[size_t(c)] = filter(t.layer, a.id, t.param + QString("/rgb%1").arg(c), t.dataFilters, rgb[size_t(c)], dt, played);
            sink.setColor(t.layer, t.param, rgb);
            continue;
        }
        // One curve, filtered once (the track's own filters), then each destination through its own (pxs-qt's sampler)
        double common = std::numeric_limits<double>::quiet_NaN();
        sampleAnimTargets(t, pos, played,
                          [&](const QString &path, const QJsonArray &filters, double value) {
                              return filter(t.layer, a.id, t.filterStatePath(path, index), filters, value, dt, played);
                          },
                          [&](quint64 holder, const QString &path, double value) { sink.setNumber(holder, path, value); }, &common);
        if (values) (*values)[index] = common;
    }
}

void AnimPlayer::fireEvents(const Animation &a, double from, double to, bool fromIncluded, AnimSink &sink)
{
    const double d = a.passDuration(), end = std::min(to, a.length());
    if (!(end >= from)) return;
    // The passes the clock goes through (the last one of a finite count ends at length(): no pass after it)
    const double passes = a.loop == AnimLoop::Once ? 1 : a.repeat > 0 ? a.repeat : std::numeric_limits<double>::infinity();
    const double first = std::min(std::floor(from / d), passes - 1), last = std::min(std::floor(end / d), passes - 1);
    for (const AnimTrack &t : a.tracks) {
        if (!t.event || !t.enabled || t.param.isEmpty() || t.keys.empty()) continue;
        // A flag sets what a flag can (not a number a curve drives)
        if (!sink.isEventTarget(t.layer, t.param)) continue;
        std::vector<double> fired(t.keys.size(), -1); // a ping-pong's turn: the same key ends one pass and starts the next
        std::vector<std::pair<double, size_t>> due;   // the flags reached in this step, in the order of the clock
        for (double pass = first; pass <= last && pass - first < 1000; ++pass) {
            const bool back = a.backwardsAt(pass * d + d / 2);
            for (size_t k = 0; k < t.keys.size(); ++k) {
                const double c = pass * d + (back ? d - t.keys[k].t : t.keys[k].t);
                if ((c > from || (fromIncluded && c >= from)) && c <= end && std::abs(c - fired[k]) > 1e-9) {
                    fired[k] = c;
                    due.push_back({c, k});
                }
            }
        }
        std::stable_sort(due.begin(), due.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
        for (const auto &[c, k] : due) {
            sink.setEvent(t.layer, t.param, t.keys[k].v);
            sink.eventFired(a.id, t.layer, t.param);
        }
    }
}

double AnimPlayer::filter(quint64 layer, quint64 animation, const QString &path, const QJsonArray &filters, double raw, double dt, double played)
{
    if (filters.isEmpty() || !std::isfinite(raw)) return raw;
    const QString key = QString::number(layer) + ":" + QString::number(animation) + ":" + path;
    auto &state = m_filters[key];
    if (played < state.played) state.processor.reset(); // it went back: the filters from scratch
    state.played = played;
    if (state.definition != filters) {
        state.config.filters = Interaction::filtersFromJson(QJsonObject{{"filters", filters}});
        state.definition = filters;
    }
    return state.processor.sample(state.config, raw, dt).value_or(raw);
}

void AnimPlayer::clearHistory(quint64 layer, quint64 animation)
{
    const QString prefix = QString::number(layer) + ":" + QString::number(animation) + ":";
    for (auto it = m_filters.begin(); it != m_filters.end();) {
        if (animation ? it.key().section(':', 1, 1).toULongLong() == animation : it.key().startsWith(prefix))
            it = m_filters.erase(it);
        else
            ++it;
    }
}

bool AnimPlayer::signal(quint64 layer, quint64 animation, const QString &path, double *input, std::vector<double> *stages) const
{
    const auto it = m_filters.constFind(QString::number(layer) + ":" + QString::number(animation) + ":" + path);
    if (it == m_filters.constEnd() || !it->processor.level()) return false;
    if (input) *input = *it->processor.level();
    if (stages) *stages = it->processor.stageOutputs();
    return true;
}
