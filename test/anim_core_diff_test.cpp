// The same timelines through pxs-qt's player and through pxs-core's: what each writes must be identical, call for call. The oracle
// of the move of the animation model to pxs-core (the pxs-qt one goes when this holds for every kind of track).
#include "Anim.h"
#include "AnimPlayer.h"

#include <pxs/core/animation/animation.h>

#include <cmath>
#include <cstdio>
#include <sstream>

namespace core = pxs::core;
static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static std::string num(double v)
{
    if (std::isnan(v)) return "nan";
    char text[32];
    std::snprintf(text, sizeof text, "%.9g", v);
    return text;
}

// Both sinks write the same lines
struct Log {
    std::ostringstream out;
    void number(unsigned long long h, const std::string &p, double v) { out << "N " << h << ' ' << p << ' ' << num(v) << '\n'; }
    void color(unsigned long long h, const std::string &p, const std::array<double, 3> &c)
    {
        out << "C " << h << ' ' << p << ' ' << num(c[0]) << ' ' << num(c[1]) << ' ' << num(c[2]) << '\n';
    }
    void point(unsigned long long h, const std::string &p, double x, double y) { out << "P " << h << ' ' << p << ' ' << num(x) << ' ' << num(y) << '\n'; }
    void event(unsigned long long h, const std::string &p, const core::timeline::Key &k)
    {
        out << "E " << h << ' ' << p << ' ' << num(k.t) << ' ' << num(k.v) << ' ' << k.args.size() << '\n';
    }
    void fired(unsigned long long t, unsigned long long h, const std::string &p) { out << "F " << t << ' ' << h << ' ' << p << '\n'; }
};

struct QtSink final : AnimSink {
    Log log;
    bool setNumber(quint64 h, const QString &p, double v) override { log.number(h, p.toStdString(), v); return true; }
    bool setColor(quint64 h, const QString &p, const std::array<double, 3> &c) override { log.color(h, p.toStdString(), c); return true; }
    bool setPoint(quint64 h, const QString &p, double x, double y) override { log.point(h, p.toStdString(), x, y); return true; }
    bool setEvent(quint64 h, const QString &p, const core::timeline::Key &k) override { log.event(h, p.toStdString(), k); return true; }
    bool currentNumber(quint64, const QString &, double *v) const override { *v = 0.25; return true; }
    bool currentColor(quint64, const QString &, std::array<double, 3> *c) const override { *c = {0.1, 0.2, 0.3}; return true; }
    void eventFired(quint64 t, quint64 h, const QString &p) override { log.fired(t, h, p.toStdString()); }
};

struct CoreSink final : core::animation::Sink {
    Log log;
    bool setNumber(std::uint64_t h, const std::string &p, double v) override { log.number(h, p, v); return true; }
    bool setColor(std::uint64_t h, const std::string &p, const std::array<double, 3> &c) override { log.color(h, p, c); return true; }
    bool setPoint(std::uint64_t h, const std::string &p, double x, double y) override { log.point(h, p, x, y); return true; }
    bool setEvent(std::uint64_t h, const std::string &p, const core::timeline::Key &k) override { log.event(h, p, k); return true; }
    bool currentNumber(std::uint64_t, const std::string &, double *v) const override { *v = 0.25; return true; }
    bool currentColor(std::uint64_t, const std::string &, std::array<double, 3> *c) const override { *c = {0.1, 0.2, 0.3}; return true; }
    void eventFired(std::uint64_t t, std::uint64_t h, const std::string &p) override { log.fired(t, h, p); }
};

static core::interaction::Stage stageOf(const pxs::core::interaction::Stage &s)
{
    core::interaction::Stage c;
    c.kind = s.kind;
    c.enabled = s.enabled;
    c.a = s.a; c.b = s.b; c.c = s.c; c.d = s.d;
    c.op = s.op;
    c.curve = s.curve;
    return c;
}

static core::animation::Track trackOf(const AnimTrack &t)
{
    core::animation::Track c;
    c.name = t.name.toStdString();
    c.slug = t.slug;
    c.holder = t.layer;
    c.path = t.param.toStdString();
    c.enabled = t.enabled;
    c.oscillating = t.oscillator;
    c.oscillator = t.oscillatorOf();
    c.unitCurve = t.unitCurve;
    c.color = t.color;
    c.keys = t.keys;
    for (const pxs::core::interaction::Stage &f : t.filters) c.filters.push_back(stageOf(f));
    c.mode = t.interpolate ? core::animation::Mode::Interpolated : t.hold ? core::animation::Mode::Steps : core::animation::Mode::Events;
    for (const AnimTrack &axis : t.axes) c.axes.push_back(trackOf(axis));
    return c;
}

static core::animation::Animation animationOf(const Animation &a)
{
    core::animation::Animation c;
    static_cast<core::timeline::Transport &>(c) = a;
    c.id = a.id;
    c.name = a.name.toStdString();
    for (const AnimTrack &t : a.tracks) c.tracks.push_back(trackOf(t));
    return c;
}

// Plays both from the start for `seconds` in steps of `dt` and compares what they wrote
static void same(const char *what, Animation a, double seconds, double dt = 0.1)
{
    a.id = 5;
    core::animation::Animation b = animationOf(a);
    QtSink qs;
    CoreSink cs;
    AnimPlayer qp;
    core::animation::Player cp;
    qp.control(a, AnimAction::Play, 0, a.loop, a.repeat, qs);
    cp.control(b, AnimAction::Play, 0, b.loop, b.repeat, cs);
    for (double t = 0; t < seconds; t += dt) {
        qp.advance(a, dt, qs);
        cp.advance(b, dt, cs);
    }
    const std::string x = qs.log.out.str(), y = cs.log.out.str();
    if (x != y) {
        std::fprintf(stderr, "DIFFERENT: %s\n--- pxs-qt (%zu bytes)\n%.600s\n--- pxs-core (%zu bytes)\n%.600s\n", what, x.size(), x.c_str(), y.size(), y.c_str());
        ++failures;
    }
    CHECK(!x.empty());
}

static AnimKey key(double t, double v, int curve = 0)
{
    AnimKey k;
    k.t = t;
    k.v = v;
    k.curve = curve;
    return k;
}

static Animation make(AnimTrack t, double duration = 2, AnimLoop loop = AnimLoop::Loop)
{
    Animation a;
    a.duration = duration;
    a.loop = loop;
    t.layer = 3;
    if (t.param.isEmpty()) t.param = "x";
    a.tracks.push_back(std::move(t));
    return a;
}

int main()
{
    AnimTrack curve;
    curve.keys = {key(0, 0), key(1, 10, 2), key(2, 4, 3)};
    same("curve", make(curve), 5);
    same("curve, once", make(curve, 2, AnimLoop::Once), 3);
    same("curve, ping-pong", make(curve, 2, AnimLoop::PingPong), 7);

    AnimTrack steps = curve;
    steps.interpolate = false;
    same("steps", make(steps), 5);

    AnimTrack events;
    events.keys = {key(0.5, 1), key(1.2, 0), key(1.9, 1)};
    events.keys[1].args = {core::Value(std::string("cue"))};
    events.interpolate = false;
    events.hold = false;
    same("events", make(events), 5);
    same("events, ping-pong", make(events, 2, AnimLoop::PingPong), 9);

    AnimTrack osc;
    osc.oscillator = true;
    osc.wave = AnimWave::Triangle;
    osc.period = 1.5;
    osc.center = 0.4;
    osc.amplitude = 0.3;
    same("oscillator", make(osc), 5);
    AnimTrack oscFlags = osc;
    oscFlags.keys = {key(1, 1)};
    oscFlags.interpolate = false;
    oscFlags.hold = false;
    same("oscillator with flags left on", make(oscFlags), 5);

    AnimTrack first = curve;
    first.keys[0].isCurrentValue = true;
    same("first key is the current value", make(first), 3);

    AnimTrack color;
    color.color = true;
    color.param = "tint";
    AnimKey red = key(0, 0), blue = key(1.5, 0);
    red.rgb = {1, 0, 0};
    blue.rgb = {0, 0, 1};
    color.keys = {red, blue};
    same("colour", make(color), 5);
    AnimTrack colorSteps = color;
    colorSteps.interpolate = false;
    same("colour steps", make(colorSteps), 5);
    AnimTrack colorEvents = colorSteps;
    colorEvents.hold = false;
    same("colour events", make(colorEvents), 5);

    AnimTrack point;
    point.param = "pos";
    point.axes.resize(2);
    point.axes[0].keys = {key(0, 0), key(2, 1)};
    point.axes[1].keys = {key(0, 1), key(2, 0)};
    same("point", make(point), 5);
    AnimTrack pointMixed = point;
    pointMixed.axes[0].interpolate = false;
    pointMixed.axes[0].hold = false;
    pointMixed.axes[0].keys = {key(0.4, 0.2), key(1.3, 0.8)};
    same("point, events on x", make(pointMixed), 5);
    AnimTrack pointSteps = point;
    pointSteps.axes[1].interpolate = false;
    same("point, steps on y", make(pointSteps), 5);

    AnimTrack filtered = curve;
    pxs::core::interaction::Stage gain = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    gain.op = MathOp::Multiply;
    gain.a = 0.5;
    filtered.filters.push_back(gain);
    same("filtered", make(filtered), 5);

    return failures ? 1 : 0;
}
