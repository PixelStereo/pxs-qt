#pragma once
// Timelines in Qt are pxs-core's: the model (pxs/core/animation/animation.h: Animation, Track, Mode, Player, Sink) and the clock and curves
// (pxs/core/timeline/timeline.h). Nothing of them is copied here. This is their JSON in Qt's own type, for the applications that keep a
// project as a QJsonObject: the same text pxs-core writes, which projects saved before read back the same.

#include <pxs/core/animation/animation.h>

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace pxs::timeline {

// A timeline's definition (its transport and tracks), and its snapshot (the definition and where the transport is)
QJsonObject definitionToJson(const core::animation::Animation &animation);
std::optional<core::animation::Animation> definitionFromJson(const QJsonObject &definition);
QJsonObject snapshotToJson(const core::animation::Animation &animation);
std::optional<core::animation::Animation> snapshotFromJson(const QJsonObject &snapshot);
// One track, with what it drives (its holder and its path), keys kept within `duration`
QJsonObject trackToJson(const core::animation::Track &track);
std::optional<core::animation::Track> trackFromJson(const QJsonObject &track, double duration);

// What the files call the waves and the loop modes
QStringList waveKeys();
QString loopKey(core::timeline::Loop loop);
core::timeline::Loop loopFromKey(const QString &key); // an unknown one: Loop

} // namespace pxs::timeline
