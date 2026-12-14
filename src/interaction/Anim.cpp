// The JSON of a timeline in Qt's types: pxs-core writes and reads it (animation_json.cpp), this only changes the container.
#include "Anim.h"

#include <QJsonDocument>

namespace pxs::timeline {

namespace {

std::string text(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString(); }

QJsonObject object(const std::string &json)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
}

} // namespace

QJsonObject definitionToJson(const core::animation::Animation &animation) { return object(core::animation::toJson(animation)); }

std::optional<core::animation::Animation> definitionFromJson(const QJsonObject &definition)
{
    return core::animation::animationFromJson(text(definition));
}

QJsonObject snapshotToJson(const core::animation::Animation &animation) { return object(core::animation::snapshotToJson(animation)); }

std::optional<core::animation::Animation> snapshotFromJson(const QJsonObject &snapshot)
{
    return core::animation::animationSnapshotFromJson(text(snapshot));
}

QJsonObject trackToJson(const core::animation::Track &track) { return object(core::animation::toJson(track)); }

std::optional<core::animation::Track> trackFromJson(const QJsonObject &track, double duration)
{
    return core::animation::trackFromJson(text(track), duration);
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
