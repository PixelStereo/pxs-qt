#pragma once
// The peak of an audio level, held long enough to be read: the highest of the last second, and whether it clipped in that second.
#include <cstdint>

namespace pxs::devicemanager {

struct PeakHold {
    static constexpr std::int64_t kHoldMs = 1000;
    double top = 0; // 0..1
    bool clipped = false;

    void hear(double sample, std::int64_t nowMs)
    {
        if (sample >= top || nowMs - m_since > kHoldMs) {
            top = sample;
            m_since = nowMs;
        }
        if (sample >= 0.999) m_clip = nowMs;
        clipped = m_clip >= 0 && nowMs - m_clip <= kHoldMs;
    }

private:
    std::int64_t m_since = 0, m_clip = -1;
};

} // namespace pxs::devicemanager
