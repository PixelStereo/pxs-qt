// The JSON of a timeline in Qt's types: pxs-core writes and reads it (animation_json.cpp), this only changes the container.
#include "Anim.h"

#include <pxs/Convert.h>

namespace pxs::timeline {

QJsonObject definitionToJson(const core::animation::Animation &animation) { return convert::jsonObjectFromText(core::animation::toJson(animation)); }

std::optional<core::animation::Animation> definitionFromJson(const QJsonObject &definition)
{
    return core::animation::animationFromJson(convert::toJsonText(definition));
}

QJsonObject snapshotToJson(const core::animation::Animation &animation) { return convert::jsonObjectFromText(core::animation::snapshotToJson(animation)); }

std::optional<core::animation::Animation> snapshotFromJson(const QJsonObject &snapshot)
{
    return core::animation::animationSnapshotFromJson(convert::toJsonText(snapshot));
}

QJsonObject trackToJson(const core::animation::Track &track) { return convert::jsonObjectFromText(core::animation::toJson(track)); }

std::optional<core::animation::Track> trackFromJson(const QJsonObject &track, double duration)
{
    return core::animation::trackFromJson(convert::toJsonText(track), duration);
}

QStringList waveKeys()
{
    QStringList keys;
    for (int w = 0; w < core::timeline::kWaveCount; ++w) keys << QString::fromLatin1(core::animation::waveKey(core::timeline::Wave(w)));
    return keys;
}

QString loopKey(core::timeline::Loop loop) { return QString::fromLatin1(core::animation::loopKey(loop)); }

core::timeline::Loop loopFromKey(const QString &key)
{
    return core::animation::loopFromKey(key.toStdString()).value_or(core::timeline::Loop::Loop);
}

} // namespace pxs::timeline
