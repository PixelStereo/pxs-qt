#pragma once
#include <QString>

namespace pxs {

// A duration as the lists of cues show it and as it is told to a remote: 2.5 under a minute, 1:05.0 beyond, ∞ endless
QString secondsText(double seconds);

} // namespace pxs
