#include "DmxBoard.h"
#include "DevicesInternal.h"

#include <cmath>

namespace pxs::devices {

void DmxBoard::install(const std::vector<pxs::dmx::Output> &given, quint64 firstFreeId)
{
    // Ids given where missing or taken, the rate of the protocol's, the priority and the port in their ranges
    std::vector<pxs::dmx::Output> outputs = given;
    std::set<quint64> ids;
    quint64 next = std::max(firstFreeId, quint64(1));
    for (const pxs::dmx::Output &o : outputs) next = std::max(next, o.id + 1);
    for (pxs::dmx::Output &o : outputs) {
        if (!o.id || !ids.insert(o.id).second) {
            o.id = next++;
            ids.insert(o.id);
        }
        o.rate = std::clamp(std::isfinite(o.rate) ? o.rate : 40.0, 1.0, o.maxRate());
        o.priority = std::clamp(o.priority, 0, 200);
        o.port = std::clamp(o.port, 0, 65535);
    }
    m_outputs = outputs;
    for (const pxs::dmx::Output &o : outputs) m_highest = std::max(m_highest, o.id);
    m_endpoints.clear();
    for (const pxs::dmx::Output &o : outputs) {
        if (o.id == 0) continue;
        Endpoint e;
        e.id = Devices::dmxEndpointOf(o.id);
        e.kind = Kind::Dmx;
        e.manual = false; // saved with the outputs, not as an endpoint of its own
        e.name = utf8(o.name.isEmpty() ? QStringLiteral("DMX output") : o.name);
        m_endpoints[e.id] = e;
    }
}

quint64 DmxBoard::highestId() const
{
    quint64 highest = m_highest;
    for (const pxs::dmx::Output &o : m_outputs) highest = std::max(highest, o.id);
    return highest;
}

void DmxBoard::configure(const pxs::core::device::Registry &registry)
{
    std::set<std::uint64_t> outputs;
    for (const auto &entry : m_endpoints) outputs.insert(entry.first);
    levels.configure(registry, outputs);
    m_stale = true;
}

// What is read is what was sent, whether the signal has gone or not
void DmxBoard::compute()
{
    if (!m_stale) return;
    m_stale = false;
    pxs::dmx::AppUniverses next;
    for (const auto &[key, frame] : levels.render())
        next.emplace(std::make_pair(Devices::outputOf(key.first), key.second),
                     QByteArray(reinterpret_cast<const char *>(frame.data()), qsizetype(frame.size())));
    if (next != m_universes) {
        m_universes = std::move(next);
        m_changed = true;
    }
}

bool DmxBoard::takeChanged() { return std::exchange(m_changed, false); }

} // namespace pxs::devices
