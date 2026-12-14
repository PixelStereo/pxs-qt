#pragma once
// The show's musical clock (pxs-core's pxs::core::sequence::BeatClock) as the application has it: it tells the application's
// ChangeFeed (the OSC feedback) when it changes, and reads and writes its settings as Qt JSON. Everything else (tempo, bar, tap,
// external sync, quantize) is pxs-core's.
#include <pxs/core/sequence/beat_clock.h>

#include <QJsonObject>

namespace pxs {

class BeatClock : public core::sequence::BeatClock
{
public:
    BeatClock();

    QJsonObject toJson() const; // bpm, beats per bar (not the running state: a project opens stopped)
    void fromJson(const QJsonObject &o);
};

} // namespace pxs
