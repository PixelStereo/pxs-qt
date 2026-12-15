#pragma once
// What the files of the timeline editor share and nobody else sees: the colours, the helpers of numbers and times, the way a track is
// compared. Not an interface: the editor is pxs/TimelineEditor.h.
#include <pxs/Theme.h>
#include <pxs/TimelineEditor.h>
#include <pxs/FlowLayout.h>
#include <ColorPicker.h>
#include <Fields.h>
#include <Interactions.h>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QStatusTipEvent>
#include <QVBoxLayout>
#include <memory>
#include <QWheelEvent>
#include <pxs/ResetLabel.h>
#include <algorithm>
#include <cmath>

namespace pxs::timelineview {
using namespace pxs;
using namespace pxs::interaction;
using namespace pxs::timeline;
using pxs::ResetLabel;

inline QColor kCurve() { return pxs::current().link; }
inline QColor kWave() { return pxs::current().secondaryAccent; }
inline QColor kHandle() { return pxs::current().text; }
inline QColor kPlayhead() { return pxs::current().ok; }
inline QColor kCurrentStart() { return pxs::current().warn; }
inline int s_gestures = 0; // numbers the drags of the colour and event lanes
constexpr int kLaneHeight = 100; // pt: a curve, colour or event lane, whatever the number of tracks
constexpr int kMeterHeight = 36; // pt: the output meter under a curve lane, counted in its height
inline constexpr int kPlaybackSteps = 1000000;

inline QString playbackTime(double seconds)
{
    if (!std::isfinite(seconds)) return QStringLiteral("—");
    const qint64 ticks = std::llround(std::clamp(seconds, 0.0, 1e9) * 100);
    return QStringLiteral("%1:%2.%3").arg(ticks / 6000, 2, 10, QLatin1Char('0'))
        .arg((ticks / 100) % 60, 2, 10, QLatin1Char('0')).arg(ticks % 100, 2, 10, QLatin1Char('0'));
}

inline double playbackClockAt(const pxs::core::animation::Animation &a, double position)
{
    const bool backwards = a.state != pxs::core::timeline::State::Stopped && a.backwardsAt(a.clock);
    double clock = a.state == pxs::core::timeline::State::Stopped ? position : a.clockAt(position);
    // An exact loop boundary belongs to the next pass in the engine. Leave the
    // handle at the end of this pass rather than wrapping/flipping it on release.
    if (a.loop != pxs::core::timeline::Loop::Once && position == (backwards ? 0.0 : a.duration) && clock > 0)
        clock = std::nextafter(clock, 0.0);
    return clock;
}


inline QString num(double v)
{
    return std::abs(v) >= 100 ? QString::number(v, 'f', 0) : QString::number(v, 'f', std::abs(v) >= 10 ? 1 : 2);
}

// A step between the ticks of the seconds, at least `px` pixels apart
inline double tickStep(double duration, double width, double px)
{
    const double minimum = std::max(0.0, duration) * px / std::max(1.0, width);
    for (double s : {0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0,
                     1200.0, 1800.0, 3600.0, 7200.0, 14400.0, 21600.0, 43200.0, 86400.0})
        if (s >= minimum) return s;
    double step = 86400;
    while (step < minimum && std::isfinite(step * 2)) step *= 2;
    return step;
}

inline bool sameKeys(const std::vector<pxs::core::timeline::Key> &a, const std::vector<pxs::core::timeline::Key> &b)
{
    if (a.size() != b.size()) return false;
    for (size_t k = 0; k < a.size(); ++k) {
        const pxs::core::timeline::Key &x = a[k], &y = b[k];
        if (x.t != y.t || x.v != y.v || x.curve != y.curve || x.isCurrentValue != y.isCurrentValue || x.inDt != y.inDt ||
            x.inDv != y.inDv || x.outDt != y.outDt || x.outDv != y.outDv || x.rgb != y.rgb || x.args != y.args)
            return false;
    }
    return true;
}

// A track's path as Qt's text
inline QString qpath(const pxs::core::animation::Track &t) { return QString::fromStdString(t.path); }

inline bool sameTrack(const pxs::core::animation::Track &a, const pxs::core::animation::Track &b)
{
    if (a.name != b.name || a.slug != b.slug || a.holder != b.holder || a.path != b.path || a.enabled != b.enabled || a.oscillating != b.oscillating || a.unitCurve != b.unitCurve ||
        a.color != b.color || a.mode != b.mode || a.oscillator.wave != b.oscillator.wave || a.oscillator.period != b.oscillator.period ||
        a.oscillator.center != b.oscillator.center || a.oscillator.amplitude != b.oscillator.amplitude || a.oscillator.phase != b.oscillator.phase ||
        a.oscillator.seed != b.oscillator.seed || !sameKeys(a.keys, b.keys) ||
        a.axes.size() != b.axes.size() || a.filters != b.filters)
        return false;
    for (size_t i = 0; i < a.axes.size(); ++i) if (!sameTrack(a.axes[i], b.axes[i])) return false;
    return true;
}

inline bool sameAnimation(const pxs::core::animation::Animation &a, const pxs::core::animation::Animation &b)
{
    if (a.duration != b.duration || a.loop != b.loop || a.repeat != b.repeat || a.speed != b.speed ||
        a.tracks.size() != b.tracks.size()) return false;
    for (size_t i = 0; i < a.tracks.size(); ++i) if (!sameTrack(a.tracks[i], b.tracks[i])) return false;
    return true;
}

inline QColor rgbColor(const std::array<double, 3> &rgb)
{
    return QColor::fromRgbF(float(std::clamp(rgb[0], 0.0, 1.0)), float(std::clamp(rgb[1], 0.0, 1.0)), float(std::clamp(rgb[2], 0.0, 1.0)));
}

inline QColor kEventFlag() { return pxs::current().secondaryAccent; }

inline QString argumentText(const pxs::core::Value &a)
{
    if (a.isNil()) return QStringLiteral("nil");
    if (const auto *blob = a.get<pxs::core::Blob>()) return QStringLiteral("blob %1 B").arg(blob->size());
    if (a.get<pxs::core::Vec2>() || a.get<pxs::core::Vec3>() || a.get<pxs::core::Vec4>()) return QStringLiteral("floats");
    return QString::fromStdString(a.text());
}

inline NumberBox *numberBox(double lo, double hi, int decimals, double step, const QString &suffix = {})
{
    auto *b = new NumberBox;
    b->setKeyboardTracking(false); // a value typed is taken once it is complete
    b->setRange(lo, hi);
    b->setDecimals(decimals);
    b->setSingleStep(step);
    b->setSuffix(suffix);
    return b;
}

inline bool canOverlay(const pxs::core::animation::Track &track)
{
    return !track.color && !track.isEvents() && !track.isPoint();
}

inline bool startsFromCurrent(const pxs::core::animation::Track &t) { return !t.oscillating && !t.keys.empty() && t.keys.front().isCurrentValue; }

} // namespace pxs::timelineview
