#include "pxs/BeatClock.h"
#include <pxs/ChangeFeed.h>

#include <QJsonDocument>

namespace pxs {

BeatClock::BeatClock() : core::sequence::BeatClock(&changeFeed()) {}

QJsonObject BeatClock::toJson() const
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(core::sequence::BeatClock::toJson())).object();
}

void BeatClock::fromJson(const QJsonObject &o)
{
    core::sequence::BeatClock::fromJson(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString());
}

} // namespace pxs
