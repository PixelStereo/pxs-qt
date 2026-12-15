#pragma once
// The DMX side of Devices: the application's outputs, their endpoints, the circuits' levels and the universes computed from them.
// It says nothing itself: Devices emits, from what changed() tells it
#include "pxs/Devices.h"

namespace pxs::devices {

class DmxBoard
{
public:
    void install(const std::vector<pxs::dmx::Output> &outputs, quint64 firstFreeId); // ids, rates and ports made to hold
    const std::vector<pxs::dmx::Output> &outputs() const { return m_outputs; }
    const std::map<quint64, Endpoint> &endpoints() const { return m_endpoints; }
    quint64 highestId() const; // of the outputs there, and of every one there has been

    void configure(const pxs::core::device::Registry &registry); // the fixtures or the outputs changed
    void markStale() { m_stale = true; }
    void compute();                 // the universes brought up to date, if they are not
    bool takeChanged();             // they changed since this was last asked
    const pxs::dmx::AppUniverses &universes() const { return m_universes; }

    pxs::core::device::DmxState levels; // the value of every circuit

private:
    std::vector<pxs::dmx::Output> m_outputs;
    std::map<quint64, Endpoint> m_endpoints; // by Devices::dmxEndpointOf
    quint64 m_highest = 0;                   // ids of outputs are not reused
    pxs::dmx::AppUniverses m_universes;      // (output, universe) → levels
    bool m_stale = false, m_changed = false;
};

} // namespace pxs::devices
