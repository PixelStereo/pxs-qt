#include "pxs/BeatClock.h"
#include <pxs/ChangeFeed.h>

#include <pxs/Convert.h>

namespace pxs {

BeatClock::BeatClock() : core::sequence::BeatClock(&changeFeed()) {}

QJsonObject BeatClock::toJson() const
{
    return convert::jsonObjectFromText(core::sequence::BeatClock::toJson());
}

void BeatClock::fromJson(const QJsonObject &o)
{
    core::sequence::BeatClock::fromJson(convert::toJsonText(o));
}

} // namespace pxs
