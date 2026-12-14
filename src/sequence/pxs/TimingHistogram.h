#pragma once
// Durations in milliseconds counted in fixed buckets: pxs-core's pxs::core::sequence::TimingHistogram, with its summary as a Qt JSON object.
#include <pxs/core/sequence/timing_histogram.h>

#include <QJsonObject>

namespace pxs {

struct TimingHistogram : core::sequence::TimingHistogram {
    QJsonObject json() const;
};

} // namespace pxs
