#include <pxs/TimeText.h>

#include <algorithm>
#include <cmath>

namespace pxs {

QString secondsText(double seconds)
{
    if (!std::isfinite(seconds)) return QStringLiteral("∞");
    // Rounded first: 59.96 is a minute, not "60.0"
    const double t = std::round(std::max(0.0, seconds) * 10) / 10;
    if (t < 60) return QString::number(t, 'f', 1);
    const int minutes = int(t / 60);
    return QStringLiteral("%1:%2").arg(minutes).arg(t - minutes * 60, 4, 'f', 1, QLatin1Char('0'));
}

} // namespace pxs
