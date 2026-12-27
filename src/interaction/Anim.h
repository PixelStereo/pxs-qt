#pragma once
// Timelines in Qt are pxs-core's: the model (pxs/core/animation/animation.h: Animation, Track, Mode, Player, Sink) and the clock and curves
// (pxs/core/timeline/timeline.h). Nothing of them is copied here. This is their JSON in Qt's own type, for the applications that keep a
// project as a QJsonObject: the same text pxs-core writes, which projects saved before read back the same.

#include <pxs/core/animation/animation.h>

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <array>
#include <optional>
#include <vector>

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

// Where a timeline is, for the editor (what it shows while it plays; its tracks and keys are the editor's own copy)
struct AnimationPlayback {
    quint64 id = 0;
    QString name;
    core::timeline::State state = core::timeline::State::Stopped;
    core::timeline::Loop loop = core::timeline::Loop::Once;
    double position = 0, duration = 0, clock = 0, played = 0, speed = 1, length = 0;
    bool backwards = false;
    int tracks = 0, pass = 1;
    std::vector<double> captured;
    std::vector<std::array<double, 3>> capturedRgb;
    std::vector<std::array<double, 2>> capturedXy;
};

} // namespace pxs::timeline
