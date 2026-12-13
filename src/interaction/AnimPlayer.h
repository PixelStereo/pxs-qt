#pragma once
// The playback of a timeline, one implementation for every application (NyxMap's engine and OSCQlock's timelines): each step of its
// clock writes the values its tracks give where the timeline is (numbers, colours, points, through their filters) and fires the events
// its keys reach. The application gives the sink, where the values go and what a holder's numbers are now; the application's own
// rules (a locked layer, a fade running on a number, the sending of a device) are its sink's.
#include "Anim.h"
#include "Interactions.h"

#include <QHash>
#include <QJsonArray>
#include <QString>

#include <array>
#include <cmath>
#include <limits>
#include <vector>

class AnimSink
{
public:
    virtual ~AnimSink() = default;
    // Each write returns false when nothing was written (a locked layer, no such number). A NaN component of a point: that axis is not
    // driven (a disabled axis) and is left alone
    virtual bool setNumber(quint64 holder, const QString &path, double value) = 0;
    virtual bool setColor(quint64 holder, const QString &path, const std::array<double, 3> &rgb) = 0; // path/r, path/g, path/b
    virtual bool setPoint(quint64 holder, const QString &path, double x, double y) = 0;               // path/x, path/y
    // A discrete event, fired by a flag: sent once, at the flag's time, never as a continuous value. Its key carries the typed
    // arguments (`args`: a string, a blob, three floats, an integer…); without them, the key's number `v` (a switch, a choice, a number)
    virtual bool setEvent(quint64 holder, const QString &path, const pxs::core::timeline::Key &key) = 0;
    // The current value of an address: the "current value" keys of a track start from it when the timeline starts
    virtual bool currentNumber(quint64 holder, const QString &path, double *value) const { Q_UNUSED(holder) Q_UNUSED(path) Q_UNUSED(value) return false; }
    virtual bool currentColor(quint64 holder, const QString &path, std::array<double, 3> *rgb) const { Q_UNUSED(holder) Q_UNUSED(path) Q_UNUSED(rgb) return false; }
    // An event was fired by a timeline (the application's journal, its log)
    virtual void eventFired(quint64 timeline, quint64 holder, const QString &path) { Q_UNUSED(timeline) Q_UNUSED(holder) Q_UNUSED(path) }
};

class AnimPlayer
{
public:
    // One step of the timeline's clock by dt seconds: its values are written where it is now, the events its clock crossed fire, and when
    // it is over (Once, or its passes done) it is stopped at its start, its last values held. `values`, when given, gets each track's
    // value after its own filters (NaN for a track that gives none: an event, a colour, a point, or disabled)
    bool advance(Animation &a, double dt, AnimSink &sink, std::vector<double> *values = nullptr);
    // The transport's action, with what it does around it: a Play or Rewind starts the events at the start, the "current value" keys
    // capture the values the timeline starts from, and the values are set at once (Play, Rewind, Seek)
    void control(Animation &a, AnimAction action, double time, AnimLoop loop, int repeat, AnimSink &sink,
                 std::vector<double> *values = nullptr); // `values` as in advance, for the values set at once
    // The values the "current value" keys start from are read now (the start of a timeline)
    void capture(Animation &a, AnimSink &sink);
    // The values where the timeline is now, without moving it
    void apply(const Animation &a, double dt, AnimSink &sink, std::vector<double> *values = nullptr);
    // The event keys the clock goes through in (from, to], and those at `from` too when fromIncluded
    void fireEvents(const Animation &a, double from, double to, bool fromIncluded, AnimSink &sink);
    // A track's filters through their own history, keyed by the holder, the timeline and the track (filterKey). Not a number: as is
    double filter(quint64 layer, quint64 animation, const QString &key, const std::vector<pxs::core::interaction::Stage> &filters, double raw, double dt,
                  double played);
    // The key of a track's filter history: its index in the timeline, and a component ("x", "y", "rgb0"…) for a point or a colour
    static QString filterKey(size_t track, const QString &component = {});
    // Forgets the filters' history of a layer (animation 0), or of a timeline (layer 0); all of them
    void clearHistory(quint64 layer, quint64 animation);
    void clear() { m_filters.clear(); }
    // The signal of a filtered value as last computed: what came in, then the value after each filter. false: not computed yet
    bool signal(quint64 layer, quint64 animation, const QString &key, double *input, std::vector<double> *stages) const;

private:
    // A chain of filters as pxs-core runs it (filter.h): the same filters as an interaction's
    struct Runtime {
        std::vector<pxs::core::interaction::Stage> definition;
        std::vector<pxs::core::filter::StageView> views;
        pxs::core::filter::Chain chain;
        double played = -1;
    };
    QHash<QString, Runtime> m_filters;
};
