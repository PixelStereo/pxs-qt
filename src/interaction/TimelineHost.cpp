#include <pxs/TimelineHost.h>

namespace pxs::timeline {

void TimelineHost::waveAround(quint64 holder, const QString &path, double *center, double *amplitude) const
{
    double lo = 0, hi = 1;
    for (const ParamInfo &p : animatableParams(holder))
        if (p.path == path) lo = p.min, hi = p.max;
    *center = (lo + hi) / 2;
    *amplitude = (hi - lo) / 2;
}

bool TimelineHost::parameterInfo(quint64 holder, const QString &path, ParamInfo *info) const
{
    for (const ParamInfo &p : animatableParams(holder))
        if (p.path == path) {
            *info = p;
            return true;
        }
    return false;
}

TrackModes TimelineHost::trackModes(quint64 holder, const QString &path) const
{
    ParamInfo info;
    if (path.isEmpty() || !parameterInfo(holder, path, &info)) return {};
    if (info.type == ParamInfo::Type::Trigger) return {false, false};
    return {info.type != ParamInfo::Type::Bool && info.type != ParamInfo::Type::Choice, true};
}

} // namespace pxs::timeline
