// Timelines in Qt: the JSON of pxs-core's model in a QJsonObject (what NyxMap's projects keep), and the playback they get from pxs-core
#include "Anim.h"

#include <QJsonArray>
#include <QJsonDocument>
#include "Interactions.h"

#include <cmath>
#include <cstdio>

using namespace pxs;
using namespace pxs::interaction;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

static QJsonObject saved(const pxs::core::animation::Track &t) { return pxs::timeline::trackToJson(t); }

static pxs::core::animation::Track loadedTrack(const QJsonObject &o, double duration)
{
    return pxs::timeline::trackFromJson(o, duration).value_or(pxs::core::animation::Track{});
}

int main()
{
    // A curve and an oscillator: the values pxs-core gives
    pxs::core::animation::Track curve;
    curve.keys = {pxs::core::timeline::Key{0, 0, 0}, pxs::core::timeline::Key{2, 10, 0}};
    CHECK(near(curve.valueAt(1, 0), 5));
    pxs::core::animation::Track osc;
    osc.oscillating = true;
    osc.oscillator.wave = pxs::core::timeline::Wave::Sine;
    osc.oscillator.center = 0;
    osc.oscillator.amplitude = 1;
    osc.oscillator.period = 2;
    CHECK(near(osc.valueAt(0, 0.5), 1));
    // The transport is pxs-core's
    pxs::core::animation::Animation a;
    a.duration = 2;
    a.loop = pxs::core::timeline::Loop::PingPong;
    a.clock = 3;
    CHECK(near(a.position(), 1));
    CHECK(a.backwardsAt(3));

    // Saved and read back: keys with every curve, handles, a current value; an oscillator; filters
    pxs::core::animation::Track t;
    t.keys = {pxs::core::timeline::Key{0, 1, 2}, pxs::core::timeline::Key{1, 2, pxs::core::timeline::kBezier}, pxs::core::timeline::Key{2, 3, pxs::core::timeline::kHold}, pxs::core::timeline::Key{3, 4, 3}};
    t.keys[0].isCurrentValue = true;
    t.keys[1].outDt = 0.2;
    t.keys[1].outDv = 0.5;
    t.keys[2].inDt = -0.3;
    t.keys[2].inDv = 1.5;
    t.filters = {pxs::core::interaction::Stage::made(InteractionFilter::Damper), pxs::core::interaction::Stage::remap(0, 1, 0, 255)};
    pxs::core::animation::Track back;
    back = loadedTrack(saved(t), 10);
    CHECK(back.keys.size() == 4);
    for (size_t k = 0; k < 4 && k < back.keys.size(); ++k) {
        CHECK(near(back.keys[k].t, t.keys[k].t) && near(back.keys[k].v, t.keys[k].v) && back.keys[k].curve == t.keys[k].curve);
        CHECK(near(back.keys[k].outDt, t.keys[k].outDt) && near(back.keys[k].inDv, t.keys[k].inDv));
    }
    CHECK(back.keys[0].isCurrentValue);
    CHECK(back.filters == t.filters); // the same stack as an interaction's, saved under "filters"
    CHECK(saved(t).value("filters").toArray().size() == 2);
    CHECK(saved(back) == saved(t));

    pxs::core::animation::Track w;
    w.oscillating = true;
    w.oscillator.wave = pxs::core::timeline::Wave::SmoothRandom;
    w.oscillator.period = 3;
    w.oscillator.center = 0.2;
    w.oscillator.amplitude = 0.7;
    w.oscillator.phase = 0.25;
    w.oscillator.seed = 12345;
    pxs::core::animation::Track wb;
    wb = loadedTrack(saved(w), 4);
    CHECK(wb.oscillating && wb.oscillator.wave == pxs::core::timeline::Wave::SmoothRandom && near(wb.oscillator.period, 3) && near(wb.oscillator.center, 0.2) && near(wb.oscillator.amplitude, 0.7));
    CHECK(near(wb.oscillator.phase, 0.25) && wb.oscillator.seed == 12345u);
    CHECK(saved(wb) == saved(w));
    // The keys of NyxMap's projects
    CHECK(saved(w).value("oscillator").toObject().value("wave").toString() == "smooth_random");

    // A track drives one destination, through its filters; nothing else is read from a file (no other targets, no other filters)
    pxs::core::animation::Track old;
    old = loadedTrack(QJsonObject{{"keys", QJsonArray{QJsonArray{0, 2}}}, {"data_filters", QJsonArray{QJsonObject{{"type", "math"}}}},
                                       {"target_filters", QJsonArray{QJsonObject{{"type", "math"}}}},
                                       {"targets", QJsonArray{QJsonObject{{"holder", "12"}, {"path", "gain"}}}}}, 4);
    CHECK(old.filters.empty());
    CHECK(!saved(old).contains("targets") && !saved(old).contains("data_filters") && !saved(old).contains("filters"));

    // The player runs the track's filters (pxs-core's chain) and writes the result to its destination, and gives it for its own address;
    // a track with no destination is computed all the same
    struct Sink : pxs::core::animation::Sink {
        std::vector<std::pair<std::string, double>> written;
        bool setNumber(std::uint64_t, const std::string &path, double value) override { written.push_back({path, value}); return true; }
        bool setColor(std::uint64_t, const std::string &, const std::array<double, 3> &) override { return true; }
        bool setPoint(std::uint64_t, const std::string &, double, double) override { return true; }
        bool setEvent(std::uint64_t, const std::string &, const pxs::core::timeline::Key &) override { return true; }
    } sink;
    pxs::core::animation::Animation timeline;
    timeline.id = 3;
    pxs::core::animation::Track driven;
    driven.holder = 7;
    driven.path = "level";
    driven.keys = {{0, 0.5, 0}};
    auto times = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    times.op = MathOp::Multiply;
    times.a = 4;
    driven.filters = {times};
    pxs::core::animation::Track alone = driven;
    alone.holder = 0;
    alone.path.clear();
    timeline.tracks = {driven, alone};
    pxs::core::animation::Player player;
    std::vector<double> values;
    player.apply(timeline, 0.01, sink, &values);
    CHECK(sink.written.size() == 1 && sink.written[0].first == "level" && near(sink.written[0].second, 2));
    CHECK(values.size() == 2 && near(values[0], 2) && near(values[1], 2));
    double input = 0;
    std::vector<double> stages;
    CHECK(player.signal(pxs::core::animation::Player::filterKey(7, 3, 0), &input, &stages) && near(input, 0.5) && stages.size() == 1 && near(stages[0], 2));

    // A colour track, an event track, a point: each its own form
    pxs::core::animation::Track c;
    c.color = true;
    pxs::core::timeline::Key k0{0, 0, 0}, k1{1, 0, 0};
    k0.rgb = {0, 0.5, 1};
    k1.rgb = {1, 0, 0};
    c.keys = {k0, k1};
    pxs::core::animation::Track cb;
    cb = loadedTrack(saved(c), 2);
    CHECK(cb.color && cb.keys.size() == 2 && near(cb.keys[0].rgb[1], 0.5) && near(cb.keys[1].rgb[0], 1));
    pxs::core::animation::Track e;
    e.mode = pxs::core::animation::Mode::Events;
    e.keys = {pxs::core::timeline::Key{0.5, 1, 0}, pxs::core::timeline::Key{1.5, 0, 0}};
    pxs::core::animation::Track eb;
    eb = loadedTrack(saved(e), 2);
    CHECK(eb.isEvents() && eb.keys.size() == 2 && near(eb.keys[1].t, 1.5) && near(eb.keys[0].v, 1));
    // Steps: the value of the last key reached, numbers and colours alike, and saved as such
    pxs::core::animation::Track st;
    st.mode = pxs::core::animation::Mode::Steps;
    st.keys = {pxs::core::timeline::Key{0, 0, 0}, pxs::core::timeline::Key{1, 10, 0}};
    CHECK(!st.isEvents() && near(st.valueAt(0.5, 0), 0) && near(st.valueAt(1, 0), 10) && near(st.valueAt(1.5, 0), 10));
    pxs::core::animation::Track sc = c;
    sc.mode = pxs::core::animation::Mode::Steps;
    CHECK(near(sc.colorAt(0.9)[2], 1) && near(sc.colorAt(1)[0], 1));
    pxs::core::animation::Track scb;
    scb = loadedTrack(saved(sc), 2);
    CHECK(scb.color && scb.mode == pxs::core::animation::Mode::Steps);
    pxs::core::animation::Track xy;
    xy.path = "position";
    xy.axes.resize(2);
    xy.axes[1].mode = pxs::core::animation::Mode::Events;
    pxs::core::animation::Track xyb;
    xyb.path = "position";
    xyb = loadedTrack(saved(xy), 2);
    CHECK(xyb.isPoint() && !xyb.axes[0].isEvents() && xyb.axes[1].isEvents());
    pxs::core::animation::Track p;
    p.path = "position";
    p.axes.resize(2);
    p.axes[0].keys = {pxs::core::timeline::Key{0, 0.1, 0}};
    p.axes[1].oscillating = true;
    pxs::core::animation::Track pb;
    pb.path = "position";
    pb = loadedTrack(saved(p), 2);
    CHECK(pb.isPoint() && pb.axes[0].path == "position/x" && pb.axes[1].oscillating);

    // Keys are kept within the duration, and in time order
    pxs::core::animation::Track late;
    late.keys = {pxs::core::timeline::Key{5, 1, 0}, pxs::core::timeline::Key{1, 0, 0}};
    pxs::core::animation::Track lb;
    lb = loadedTrack(saved(late), 2);
    CHECK(lb.keys.size() == 2 && near(lb.keys[0].t, 1) && near(lb.keys[1].t, 2));

    // The transport's settings, in a timeline's definition
    pxs::core::animation::Animation tr;
    tr.id = 1;
    tr.duration = 3;
    tr.loop = pxs::core::timeline::Loop::PingPong;
    tr.repeat = 4;
    tr.speed = 2;
    const QJsonObject o = pxs::timeline::definitionToJson(tr);
    CHECK(o.value("loop").toString() == "pingpong" && pxs::timeline::loopKey(pxs::core::timeline::Loop::Once) == "once");
    const auto trb = pxs::timeline::definitionFromJson(o);
    CHECK(trb && near(trb->duration, 3) && trb->loop == pxs::core::timeline::Loop::PingPong && trb->repeat == 4 && near(trb->speed, 2));
    const auto fallback = pxs::timeline::definitionFromJson(QJsonObject{{"id", 1}, {"tracks", QJsonArray{}}});
    CHECK(fallback && near(fallback->duration, 4) && fallback->loop == pxs::core::timeline::Loop::Loop && fallback->repeat == 0 && near(fallback->speed, 1));
    CHECK(pxs::timeline::waveKeys().size() == pxs::core::timeline::kWaveCount && pxs::timeline::waveKeys().at(5) == "smooth_random");

    // The playback, shared by the applications: the sink records what a timeline writes and fires
    {
        struct Recorder : pxs::core::animation::Sink {
            struct Event { std::uint64_t holder; std::string path; double value; std::vector<pxs::core::Value> args; };
            std::vector<Event> events;
            std::vector<std::pair<std::string, double>> numbers;
            std::vector<std::array<double, 3>> colors;
            std::vector<std::array<double, 2>> points;
            bool setNumber(std::uint64_t, const std::string &path, double value) override { numbers.push_back({path, value}); return true; }
            bool setColor(std::uint64_t, const std::string &, const std::array<double, 3> &rgb) override { colors.push_back(rgb); return true; }
            bool setPoint(std::uint64_t, const std::string &, double x, double y) override { points.push_back({x, y}); return true; }
            bool setEvent(std::uint64_t holder, const std::string &path, const pxs::core::timeline::Key &key) override { events.push_back({holder, path, key.v, key.args}); return true; }
        };
        auto eventTrack = [](std::vector<pxs::core::timeline::Key> keys, const std::string &path) {
            pxs::core::animation::Track t;
            t.mode = pxs::core::animation::Mode::Events;
            t.holder = 3;
            t.path = path;
            t.keys = std::move(keys);
            return t;
        };
        // Colour and point flags are sent once, where they go; seeking past them sends nothing, steps follow the playhead
        {
            pxs::core::animation::Animation a;
            a.duration = 4;
            a.loop = pxs::core::timeline::Loop::Once;
            pxs::core::animation::Track color = eventTrack({pxs::core::timeline::Key{1, 0, 0}}, "tint");
            color.color = true;
            color.keys[0].rgb = {1, 0.5, 0};
            pxs::core::animation::Track point;
            point.path = "position";
            point.axes.resize(2);
            point.axes[0].mode = pxs::core::animation::Mode::Events;
            point.axes[0].keys = {pxs::core::timeline::Key{1, 7, 0}};
            point.axes[1].mode = pxs::core::animation::Mode::Events;
            pxs::core::animation::Track steps = eventTrack({pxs::core::timeline::Key{0, 3, 0}, pxs::core::timeline::Key{1, 5, 0}}, "level");
            steps.mode = pxs::core::animation::Mode::Steps;
            a.tracks = {color, point, steps};
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Seek, 2, pxs::core::timeline::Loop::Once, 0, sink);
            CHECK(sink.colors.empty() && sink.points.empty() && sink.events.empty());
            CHECK(!sink.numbers.empty() && near(sink.numbers.back().second, 5));
            player.control(a, pxs::core::timeline::Action::Stop, 0, pxs::core::timeline::Loop::Once, 0, sink);
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Once, 0, sink);
            for (int i = 0; i < 30; ++i) player.advance(a, 0.1, sink);
            CHECK(sink.colors.size() == 1 && near(sink.colors[0][1], 0.5));
            CHECK(sink.points.size() == 1 && near(sink.points[0][0], 7) && std::isnan(sink.points[0][1]));
            CHECK(sink.events.empty());
        }
        // Loop: the key at 0 starts the play (its start event), the one at 1 fires as the clock reaches it, then the next pass
        {
            pxs::core::animation::Animation a;
            a.id = 9;
            a.duration = 2;
            a.loop = pxs::core::timeline::Loop::Loop;
            a.tracks.push_back(eventTrack({pxs::core::timeline::Key{0, 1, 0}, pxs::core::timeline::Key{1, 0, 0}}, "flag"));
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Loop, 0, sink);
            CHECK(sink.events.size() == 1 && near(sink.events[0].value, 1));
            CHECK(player.advance(a, 1.5, sink) && sink.events.size() == 2 && near(sink.events[1].value, 0));
            CHECK(player.advance(a, 1.0, sink) && sink.events.size() == 3 && near(sink.events[2].value, 1)); // the pass turns at 2
        }
        // No target yet: the events still fire, and the sink decides where they go
        {
            pxs::core::animation::Animation a;
            a.id = 11;
            a.duration = 2;
            a.loop = pxs::core::timeline::Loop::Loop;
            pxs::core::animation::Track t = eventTrack({pxs::core::timeline::Key{0, 1, 0}}, std::string());
            t.holder = 0;
            a.tracks.push_back(t);
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Loop, 0, sink);
            CHECK(sink.events.size() == 1 && sink.events[0].path.empty() && near(sink.events[0].value, 1));
        }
        // PingPong: an event reached once on the way out and once on the way back, never twice at a turn
        {
            pxs::core::animation::Animation a;
            a.id = 10;
            a.duration = 1;
            a.loop = pxs::core::timeline::Loop::PingPong;
            a.tracks.push_back(eventTrack({pxs::core::timeline::Key{0.5, 1, 0}}, "flag"));
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::PingPong, 0, sink);
            for (int step = 0; step < 12; ++step) player.advance(a, 0.5, sink); // 6 seconds
            CHECK(sink.events.size() == 6); // 0.5, 1.5, 2.5, 3.5, 4.5, 5.5
        }
        // Once: the events of a single pass, and nothing after it
        {
            pxs::core::animation::Animation a;
            a.id = 11;
            a.duration = 1;
            a.loop = pxs::core::timeline::Loop::Once;
            a.tracks.push_back(eventTrack({pxs::core::timeline::Key{0.5, 1, 0}}, "flag"));
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Once, 0, sink);
            for (int step = 0; step < 8; ++step) player.advance(a, 0.5, sink);
            CHECK(sink.events.size() == 1);
            CHECK(a.state == pxs::core::timeline::State::Stopped && a.clock == 0); // over: stopped at its start, its values held
        }
        // Typed event arguments: each flag hands its own arguments to the sink, and two flags with the same value both fire
        {
            pxs::core::animation::Animation a;
            a.id = 13;
            a.duration = 1;
            a.loop = pxs::core::timeline::Loop::Once;
            pxs::core::timeline::Key text{0.2, 0, 0};
            text.args = {pxs::core::Value(std::string("hello")), pxs::core::Value(pxs::core::Vec3{1, 2, 3})};
            pxs::core::timeline::Key integer{0.4, 0, 0};
            integer.args = {pxs::core::Value(std::int32_t(7))};
            pxs::core::timeline::Key same{0.6, 0, 0};
            same.args = {pxs::core::Value(std::int32_t(7))};
            a.tracks.push_back(eventTrack({text, integer, same}, "flag"));
            Recorder sink;
            pxs::core::animation::Player player;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Once, 0, sink);
            for (int step = 0; step < 4; ++step) player.advance(a, 0.5, sink);
            CHECK(sink.events.size() == 3);
            CHECK(sink.events.size() == 3 && sink.events[0].args.size() == 2 && sink.events[0].args[0] == pxs::core::Value(std::string("hello")));
            CHECK(sink.events.size() == 3 && sink.events[1].args.size() == 1 && sink.events[1].args[0] == pxs::core::Value(std::int32_t(7)));
            CHECK(sink.events.size() == 3 && sink.events[2].args.size() == 1 && sink.events[2].args[0] == pxs::core::Value(std::int32_t(7)));
            // Saved and read back: the typed arguments are the same
            // (A vector is saved as its floats, so the round trip uses the types that come back as they went)
            pxs::core::timeline::Key mixed{0.3, 0, 0};
            mixed.args = {pxs::core::Value(std::string("hi")), pxs::core::Value(pxs::core::Blob{1, 2, 3}),
                          pxs::core::Value(std::int64_t(1) << 40), pxs::core::Value(true)};
            pxs::core::animation::Track savedTrack = eventTrack({mixed, integer}, "flag");
            const pxs::core::animation::Track loaded = loadedTrack(saved(savedTrack), 1);
            CHECK(loaded.keys.size() == 2 && loaded.keys[0].args == mixed.args && loaded.keys[1].args == integer.args);
        }
        // A curve: the values where the timeline is, through the sink's numbers (a holder's and its path)
        {
            pxs::core::animation::Animation a;
            a.id = 12;
            a.duration = 2;
            a.loop = pxs::core::timeline::Loop::Loop;
            pxs::core::animation::Track curve;
            curve.holder = 7;
            curve.path = "level";
            curve.keys = {pxs::core::timeline::Key{0, 0, 0}, pxs::core::timeline::Key{2, 10, 0}};
            a.tracks.push_back(curve);
            Recorder sink;
            pxs::core::animation::Player player;
            std::vector<double> values;
            player.control(a, pxs::core::timeline::Action::Play, 0, pxs::core::timeline::Loop::Loop, 0, sink);
            player.advance(a, 1, sink, &values);
            CHECK(sink.numbers.size() >= 1 && sink.numbers.back().first == "level" && near(sink.numbers.back().second, 5));
            CHECK(values.size() == 1 && near(values[0], 5));
        }
        // A colour and a point: the sink gets each whole
        {
            pxs::core::animation::Animation a;
            a.id = 13;
            a.duration = 1;
            pxs::core::animation::Track colour;
            colour.color = true;
            colour.holder = 2;
            colour.path = "tint";
            colour.keys = {pxs::core::timeline::Key{0, 0, 0}, pxs::core::timeline::Key{1, 0, 0}};
            colour.keys[0].rgb = {1, 0, 0};
            colour.keys[1].rgb = {1, 0, 0};
            pxs::core::animation::Track point;
            point.holder = 2;
            point.path = "position";
            point.axes.resize(2);
            point.axes[0].path = "position/x";
            point.axes[0].keys = {pxs::core::timeline::Key{0, 0.25, 0}};
            point.axes[1].path = "position/y";
            point.axes[1].keys = {pxs::core::timeline::Key{0, 0.75, 0}};
            point.axes[0].enabled = point.axes[1].enabled = true;
            a.tracks = {colour, point};
            Recorder sink;
            pxs::core::animation::Player player;
            player.apply(a, 0, sink);
            CHECK(sink.colors.size() == 1 && near(sink.colors[0][0], 1));
            CHECK(sink.points.size() == 1 && near(sink.points[0][0], 0.25) && near(sink.points[0][1], 0.75));
        }
    }

    if (failures) std::fprintf(stderr, "anim: %d check(s) failed\n", failures);
    else std::printf("anim: ok\n");
    return failures ? 1 : 0;
}
