// Timelines, the Qt face: the values come from pxs-core, and what is saved reads back the same
#include "Anim.h"
#include "AnimPlayer.h"

#include <QJsonDocument>

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

static QJsonObject saved(const AnimTrack &t)
{
    QJsonObject o;
    animTrackToJson(t, o);
    return o;
}

int main()
{
    // A curve and an oscillator: the values pxs-core gives
    AnimTrack curve;
    curve.keys = {AnimKey{0, 0, 0}, AnimKey{2, 10, 0}};
    CHECK(near(curve.valueAt(1, 0), 5));
    AnimTrack osc;
    osc.oscillator = true;
    osc.wave = AnimWave::Sine;
    osc.center = 0;
    osc.amplitude = 1;
    osc.period = 2;
    CHECK(near(osc.valueAt(0, 0.5), 1));
    // The transport is pxs-core's
    Animation a;
    a.duration = 2;
    a.loop = AnimLoop::PingPong;
    a.clock = 3;
    CHECK(near(a.position(), 1));
    CHECK(a.backwardsAt(3));

    // Saved and read back: keys with every curve, handles, a current value; an oscillator; filters
    AnimTrack t;
    t.keys = {AnimKey{0, 1, 2}, AnimKey{1, 2, kAnimBezier}, AnimKey{2, 3, kAnimHold}, AnimKey{3, 4, 3}};
    t.keys[0].isCurrentValue = true;
    t.keys[1].outDt = 0.2;
    t.keys[1].outDv = 0.5;
    t.keys[2].inDt = -0.3;
    t.keys[2].inDv = 1.5;
    t.filters = {pxs::core::interaction::Stage::made(InteractionFilter::Damper), pxs::core::interaction::Stage::remap(0, 1, 0, 255)};
    AnimTrack back;
    animTrackFromJson(back, saved(t), 10);
    CHECK(back.keys.size() == 4);
    for (size_t k = 0; k < 4 && k < back.keys.size(); ++k) {
        CHECK(near(back.keys[k].t, t.keys[k].t) && near(back.keys[k].v, t.keys[k].v) && back.keys[k].curve == t.keys[k].curve);
        CHECK(near(back.keys[k].outDt, t.keys[k].outDt) && near(back.keys[k].inDv, t.keys[k].inDv));
    }
    CHECK(back.keys[0].isCurrentValue);
    CHECK(back.filters == t.filters); // the same stack as an interaction's, saved under "filters"
    CHECK(saved(t).value("filters").toArray().size() == 2);
    CHECK(saved(back) == saved(t));

    AnimTrack w;
    w.oscillator = true;
    w.wave = AnimWave::SmoothRandom;
    w.period = 3;
    w.center = 0.2;
    w.amplitude = 0.7;
    w.phase = 0.25;
    w.seed = 12345;
    AnimTrack wb;
    animTrackFromJson(wb, saved(w), 4);
    CHECK(wb.oscillator && wb.wave == AnimWave::SmoothRandom && near(wb.period, 3) && near(wb.center, 0.2) && near(wb.amplitude, 0.7));
    CHECK(near(wb.phase, 0.25) && wb.seed == 12345u);
    CHECK(saved(wb) == saved(w));
    // The keys of NyxMap's projects
    CHECK(saved(w).value("oscillator").toObject().value("wave").toString() == "smooth_random");

    // A track drives one destination, through its filters; nothing else is read from a file (no other targets, no other filters)
    AnimTrack old;
    animTrackFromJson(old, QJsonObject{{"keys", QJsonArray{QJsonArray{0, 2}}}, {"data_filters", QJsonArray{QJsonObject{{"type", "math"}}}},
                                       {"target_filters", QJsonArray{QJsonObject{{"type", "math"}}}},
                                       {"targets", QJsonArray{QJsonObject{{"holder", "12"}, {"path", "gain"}}}}}, 4);
    CHECK(old.filters.empty());
    CHECK(!saved(old).contains("targets") && !saved(old).contains("data_filters") && !saved(old).contains("filters"));

    // The player runs the track's filters (pxs-core's chain) and writes the result to its destination, and gives it for its own address;
    // a track with no destination is computed all the same
    struct Sink : AnimSink {
        std::vector<std::pair<QString, double>> written;
        bool setNumber(quint64, const QString &path, double value) override { written.push_back({path, value}); return true; }
        bool setColor(quint64, const QString &, const std::array<double, 3> &) override { return true; }
        bool setPoint(quint64, const QString &, double, double) override { return true; }
        bool setEvent(quint64, const QString &, const pxs::core::timeline::Key &) override { return true; }
    } sink;
    Animation timeline;
    timeline.id = 3;
    AnimTrack driven;
    driven.layer = 7;
    driven.param = "level";
    driven.keys = {{0, 0.5, 0}};
    auto times = pxs::core::interaction::Stage::made(InteractionFilter::Math);
    times.op = MathOp::Multiply;
    times.a = 4;
    driven.filters = {times};
    AnimTrack alone = driven;
    alone.layer = 0;
    alone.param.clear();
    timeline.tracks = {driven, alone};
    AnimPlayer player;
    std::vector<double> values;
    player.apply(timeline, 0.01, sink, &values);
    CHECK(sink.written.size() == 1 && sink.written[0].first == "level" && near(sink.written[0].second, 2));
    CHECK(values.size() == 2 && near(values[0], 2) && near(values[1], 2));
    double input = 0;
    std::vector<double> stages;
    CHECK(player.signal(7, 3, AnimPlayer::filterKey(0), &input, &stages) && near(input, 0.5) && stages.size() == 1 && near(stages[0], 2));

    // A colour track, an event track, a point: each its own form
    AnimTrack c;
    c.color = true;
    AnimKey k0{0, 0, 0}, k1{1, 0, 0};
    k0.rgb = {0, 0.5, 1};
    k1.rgb = {1, 0, 0};
    c.keys = {k0, k1};
    AnimTrack cb;
    animTrackFromJson(cb, saved(c), 2);
    CHECK(cb.color && cb.keys.size() == 2 && near(cb.keys[0].rgb[1], 0.5) && near(cb.keys[1].rgb[0], 1));
    AnimTrack e;
    e.interpolate = e.hold = false;
    e.keys = {AnimKey{0.5, 1, 0}, AnimKey{1.5, 0, 0}};
    AnimTrack eb;
    animTrackFromJson(eb, saved(e), 2);
    CHECK(eb.flags() && eb.keys.size() == 2 && near(eb.keys[1].t, 1.5) && near(eb.keys[0].v, 1));
    // Steps: the value of the last key reached, numbers and colours alike, and saved as such
    AnimTrack st;
    st.interpolate = false;
    st.keys = {AnimKey{0, 0, 0}, AnimKey{1, 10, 0}};
    CHECK(!st.flags() && near(st.valueAt(0.5, 0), 0) && near(st.valueAt(1, 0), 10) && near(st.valueAt(1.5, 0), 10));
    AnimTrack sc = c;
    sc.interpolate = false;
    CHECK(near(sc.colorAt(0.9)[2], 1) && near(sc.colorAt(1)[0], 1));
    AnimTrack scb;
    animTrackFromJson(scb, saved(sc), 2);
    CHECK(scb.color && !scb.interpolate && scb.hold);
    AnimTrack xy;
    xy.param = "position";
    xy.axes.resize(2);
    xy.axes[1].interpolate = xy.axes[1].hold = false;
    AnimTrack xyb;
    xyb.param = "position";
    animTrackFromJson(xyb, saved(xy), 2);
    CHECK(xyb.isPoint() && !xyb.axes[0].flags() && xyb.axes[1].flags());
    AnimTrack p;
    p.param = "position";
    p.axes.resize(2);
    p.axes[0].keys = {AnimKey{0, 0.1, 0}};
    p.axes[1].oscillator = true;
    AnimTrack pb;
    pb.param = "position";
    animTrackFromJson(pb, saved(p), 2);
    CHECK(pb.isPoint() && pb.axes[0].param == "position/x" && pb.axes[1].oscillator);

    // Keys are kept within the duration, and in time order
    AnimTrack late;
    late.keys = {AnimKey{5, 1, 0}, AnimKey{1, 0, 0}};
    AnimTrack lb;
    animTrackFromJson(lb, saved(late), 2);
    CHECK(lb.keys.size() == 2 && near(lb.keys[0].t, 1) && near(lb.keys[1].t, 2));

    // The transport's settings
    Animation tr;
    tr.duration = 3;
    tr.loop = AnimLoop::PingPong;
    tr.repeat = 4;
    tr.speed = 2;
    QJsonObject o;
    animTransportToJson(tr, o);
    CHECK(o.value("loop").toString() == "pingpong");
    Animation trb;
    animTransportFromJson(trb, o);
    CHECK(near(trb.duration, 3) && trb.loop == AnimLoop::PingPong && trb.repeat == 4 && near(trb.speed, 2));
    Animation fallback;
    animTransportFromJson(fallback, QJsonObject{});
    CHECK(near(fallback.duration, 4) && fallback.loop == AnimLoop::Loop && fallback.repeat == 0 && near(fallback.speed, 1));


    // The playback, shared by the applications: the sink records what a timeline writes and fires
    {
        struct Recorder : AnimSink {
            struct Event { quint64 holder; QString path; double value; std::vector<pxs::core::Value> args; };
            std::vector<Event> events;
            std::vector<std::pair<QString, double>> numbers;
            std::vector<std::array<double, 3>> colors;
            std::vector<std::array<double, 2>> points;
            bool setNumber(quint64, const QString &path, double value) override { numbers.push_back({path, value}); return true; }
            bool setColor(quint64, const QString &, const std::array<double, 3> &rgb) override { colors.push_back(rgb); return true; }
            bool setPoint(quint64, const QString &, double x, double y) override { points.push_back({x, y}); return true; }
            bool setEvent(quint64 holder, const QString &path, const pxs::core::timeline::Key &key) override { events.push_back({holder, path, key.v, key.args}); return true; }
        };
        auto eventTrack = [](std::vector<AnimKey> keys, const QString &param) {
            AnimTrack t;
            t.interpolate = t.hold = false;
            t.layer = 3;
            t.param = param;
            t.keys = std::move(keys);
            return t;
        };
        // Colour and point flags are sent once, where they go; seeking past them sends nothing, steps follow the playhead
        {
            Animation a;
            a.duration = 4;
            a.loop = AnimLoop::Once;
            AnimTrack color = eventTrack({AnimKey{1, 0, 0}}, "tint");
            color.color = true;
            color.keys[0].rgb = {1, 0.5, 0};
            AnimTrack point;
            point.param = "position";
            point.axes.resize(2);
            point.axes[0].interpolate = point.axes[0].hold = false;
            point.axes[0].keys = {AnimKey{1, 7, 0}};
            point.axes[1].interpolate = point.axes[1].hold = false;
            AnimTrack steps = eventTrack({AnimKey{0, 3, 0}, AnimKey{1, 5, 0}}, "level");
            steps.hold = true;
            a.tracks = {color, point, steps};
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Seek, 2, AnimLoop::Once, 0, sink);
            CHECK(sink.colors.empty() && sink.points.empty() && sink.events.empty());
            CHECK(!sink.numbers.empty() && near(sink.numbers.back().second, 5));
            player.control(a, AnimAction::Stop, 0, AnimLoop::Once, 0, sink);
            player.control(a, AnimAction::Play, 0, AnimLoop::Once, 0, sink);
            for (int i = 0; i < 30; ++i) player.advance(a, 0.1, sink);
            CHECK(sink.colors.size() == 1 && near(sink.colors[0][1], 0.5));
            CHECK(sink.points.size() == 1 && near(sink.points[0][0], 7) && std::isnan(sink.points[0][1]));
            CHECK(sink.events.empty());
        }
        // Loop: the key at 0 starts the play (its start event), the one at 1 fires as the clock reaches it, then the next pass
        {
            Animation a;
            a.id = 9;
            a.duration = 2;
            a.loop = AnimLoop::Loop;
            a.tracks.push_back(eventTrack({AnimKey{0, 1, 0}, AnimKey{1, 0, 0}}, "flag"));
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Play, 0, AnimLoop::Loop, 0, sink);
            CHECK(sink.events.size() == 1 && near(sink.events[0].value, 1));
            CHECK(player.advance(a, 1.5, sink) && sink.events.size() == 2 && near(sink.events[1].value, 0));
            CHECK(player.advance(a, 1.0, sink) && sink.events.size() == 3 && near(sink.events[2].value, 1)); // the pass turns at 2
        }
        // No target yet: the events still fire, and the sink decides where they go
        {
            Animation a;
            a.id = 11;
            a.duration = 2;
            a.loop = AnimLoop::Loop;
            AnimTrack t = eventTrack({AnimKey{0, 1, 0}}, QString());
            t.layer = 0;
            a.tracks.push_back(t);
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Play, 0, AnimLoop::Loop, 0, sink);
            CHECK(sink.events.size() == 1 && sink.events[0].path.isEmpty() && near(sink.events[0].value, 1));
        }
        // PingPong: an event reached once on the way out and once on the way back, never twice at a turn
        {
            Animation a;
            a.id = 10;
            a.duration = 1;
            a.loop = AnimLoop::PingPong;
            a.tracks.push_back(eventTrack({AnimKey{0.5, 1, 0}}, "flag"));
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Play, 0, AnimLoop::PingPong, 0, sink);
            for (int step = 0; step < 12; ++step) player.advance(a, 0.5, sink); // 6 seconds
            CHECK(sink.events.size() == 6); // 0.5, 1.5, 2.5, 3.5, 4.5, 5.5
        }
        // Once: the events of a single pass, and nothing after it
        {
            Animation a;
            a.id = 11;
            a.duration = 1;
            a.loop = AnimLoop::Once;
            a.tracks.push_back(eventTrack({AnimKey{0.5, 1, 0}}, "flag"));
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Play, 0, AnimLoop::Once, 0, sink);
            for (int step = 0; step < 8; ++step) player.advance(a, 0.5, sink);
            CHECK(sink.events.size() == 1);
            CHECK(a.state == AnimState::Stopped && a.clock == 0); // over: stopped at its start, its values held
        }
        // Typed event arguments: each flag hands its own arguments to the sink, and two flags with the same value both fire
        {
            Animation a;
            a.id = 13;
            a.duration = 1;
            a.loop = AnimLoop::Once;
            AnimKey text{0.2, 0, 0};
            text.args = {pxs::core::Value(std::string("hello")), pxs::core::Value(pxs::core::Vec3{1, 2, 3})};
            AnimKey integer{0.4, 0, 0};
            integer.args = {pxs::core::Value(std::int32_t(7))};
            AnimKey same{0.6, 0, 0};
            same.args = {pxs::core::Value(std::int32_t(7))};
            a.tracks.push_back(eventTrack({text, integer, same}, "flag"));
            Recorder sink;
            AnimPlayer player;
            player.control(a, AnimAction::Play, 0, AnimLoop::Once, 0, sink);
            for (int step = 0; step < 4; ++step) player.advance(a, 0.5, sink);
            CHECK(sink.events.size() == 3);
            CHECK(sink.events.size() == 3 && sink.events[0].args.size() == 2 && sink.events[0].args[0] == pxs::core::Value(std::string("hello")));
            CHECK(sink.events.size() == 3 && sink.events[1].args.size() == 1 && sink.events[1].args[0] == pxs::core::Value(std::int32_t(7)));
            CHECK(sink.events.size() == 3 && sink.events[2].args.size() == 1 && sink.events[2].args[0] == pxs::core::Value(std::int32_t(7)));
            // Saved and read back: the typed arguments are the same
            // (A vector is saved as its floats, so the round trip uses the types that come back as they went)
            AnimKey mixed{0.3, 0, 0};
            mixed.args = {pxs::core::Value(std::string("hi")), pxs::core::Value(pxs::core::Blob{1, 2, 3}),
                          pxs::core::Value(std::int64_t(1) << 40), pxs::core::Value(true)};
            AnimTrack saved = eventTrack({mixed, integer}, "flag");
            QJsonObject json;
            animTrackToJson(saved, json);
            AnimTrack loaded;
            animTrackFromJson(loaded, json, 1);
            CHECK(loaded.keys.size() == 2 && loaded.keys[0].args == mixed.args && loaded.keys[1].args == integer.args);
        }
        // A curve: the values where the timeline is, through the sink's numbers (a holder's and its path)
        {
            Animation a;
            a.id = 12;
            a.duration = 2;
            a.loop = AnimLoop::Loop;
            AnimTrack curve;
            curve.layer = 7;
            curve.param = "level";
            curve.keys = {AnimKey{0, 0, 0}, AnimKey{2, 10, 0}};
            a.tracks.push_back(curve);
            Recorder sink;
            AnimPlayer player;
            std::vector<double> values;
            player.control(a, AnimAction::Play, 0, AnimLoop::Loop, 0, sink);
            player.advance(a, 1, sink, &values);
            CHECK(sink.numbers.size() >= 1 && sink.numbers.back().first == "level" && near(sink.numbers.back().second, 5));
            CHECK(values.size() == 1 && near(values[0], 5));
        }
        // A colour and a point: the sink gets each whole
        {
            Animation a;
            a.id = 13;
            a.duration = 1;
            AnimTrack colour;
            colour.color = true;
            colour.layer = 2;
            colour.param = "tint";
            colour.keys = {AnimKey{0, 0, 0}, AnimKey{1, 0, 0}};
            colour.keys[0].rgb = {1, 0, 0};
            colour.keys[1].rgb = {1, 0, 0};
            AnimTrack point;
            point.layer = 2;
            point.param = "position";
            point.axes.resize(2);
            point.axes[0].param = "position/x";
            point.axes[0].keys = {AnimKey{0, 0.25, 0}};
            point.axes[1].param = "position/y";
            point.axes[1].keys = {AnimKey{0, 0.75, 0}};
            point.axes[0].enabled = point.axes[1].enabled = true;
            a.tracks = {colour, point};
            Recorder sink;
            AnimPlayer player;
            player.apply(a, 0, sink);
            CHECK(sink.colors.size() == 1 && near(sink.colors[0][0], 1));
            CHECK(sink.points.size() == 1 && near(sink.points[0][0], 0.25) && near(sink.points[0][1], 0.75));
        }
    }

    if (failures) std::fprintf(stderr, "anim: %d check(s) failed\n", failures);
    else std::printf("anim: ok\n");
    return failures ? 1 : 0;
}
