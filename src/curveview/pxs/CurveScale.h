#pragma once
// What the lanes of a timeline write along their curve: the ticks of the time, the values
#include <pxs/core/animation/animation.h>

#include <QString>
#include <algorithm>
#include <cmath>

namespace pxs::curveview {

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

inline QString num(double v)
{
    return std::abs(v) >= 100 ? QString::number(v, 'f', 0) : QString::number(v, 'f', std::abs(v) >= 10 ? 1 : 2);
}

// The first key is the value the parameter has when the animation starts
inline bool startsFromCurrent(const pxs::core::animation::Track &t) { return !t.oscillating && !t.keys.empty() && t.keys.front().isCurrentValue; }

} // namespace pxs::curveview
