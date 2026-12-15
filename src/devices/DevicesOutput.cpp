// Devices: what goes out: the DMX outputs, the sends of values and events.
#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/DmxNet.h>
#include <pxs/Midi.h>
#include <pxs/core/dmx/frame.h>

#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <type_traits>
#include "DevicesInternal.h"

namespace pxs::devices {

pxs::dmx::AppUniverses Devices::dmxUniverses() const
{
    computeDmx();
    return m_dmx;
}

void Devices::setDmxOutputs(const std::vector<pxs::dmx::Output> &given)
{
    // Ids given where missing or taken, the rate of the protocol's, the priority and the port in their ranges
    std::vector<pxs::dmx::Output> outputs = given;
    std::set<quint64> ids;
    quint64 next = std::max(nextDmxOutputId(), quint64(1));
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
    for (const pxs::dmx::Output &o : outputs) m_highestOutput = std::max(m_highestOutput, o.id);
    m_dmxEndpoints.clear();
    for (const pxs::dmx::Output &o : outputs) {
        if (o.id == 0) continue;
        Endpoint e;
        e.id = dmxEndpointOf(o.id);
        e.kind = Kind::Dmx;
        e.manual = false; // saved with the outputs, not as an endpoint of its own
        e.name = utf8(o.name.isEmpty() ? QStringLiteral("DMX output") : o.name);
        m_dmxEndpoints[e.id] = e;
    }
    rebuildDmx();
    emit outputsChanged();
    emit changed();
    emit dmxChanged();
}

void Devices::rebuildDmx()
{
    m_dmxStale = true;
    computeDmx();
    sayDmx();
}

// The values sent in one turn of the event loop make one rebuild and one signal: a rebuild goes through every circuit, so one for each
// value sent made a frame cost the square of the circuits
void Devices::rebuildDmxLater()
{
    m_dmxStale = true;
    if (m_dmxQueued) return;
    m_dmxQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_dmxQueued = false;
            computeDmx();
            sayDmx();
        },
        Qt::QueuedConnection);
}

quint64 Devices::nextDmxOutputId() const
{
    quint64 highest = m_highestOutput;
    for (const pxs::dmx::Output &o : m_outputs) highest = std::max(highest, o.id);
    for (const Device *d : m_registry.devices())
        for (const Patch &p : d->patches) highest = std::max(highest, outputOf(p.endpoint));
    return highest + 1;
}

void Devices::sayDmx()
{
    if (!m_dmxUnsaid) return;
    m_dmxUnsaid = false;
    emit dmxChanged();
}

// What is read is what was sent, whether the signal has gone or not
void Devices::computeDmx() const
{
    if (!m_dmxStale) return;
    m_dmxStale = false;
    // Every universe a fixture is patched in exists (it is sent, at zero); each circuit that has a value is written in each of its
    // patches. Two circuits on one channel: the one written last holds it (the circuits are written in the order
    // they were given), and the editor shows the overlap.
    pxs::dmx::AppUniverses next;
    for (const Device *d : m_registry.devices()) {
        if (d->kind != Kind::Dmx) continue;
        for (const Patch &p : d->patches) {
            if (p.direction != Direction::Out || !m_dmxEndpoints.count(p.endpoint)) continue; // an input writes nothing; no output: offline
            auto &levels = next[{outputOf(p.endpoint), p.universe}];
            if (levels.size() != pxs::core::dmx::kChannelCount) levels = QByteArray(pxs::core::dmx::kChannelCount, '\0');
        }
    }
    std::vector<std::pair<quint64, decltype(m_values)::const_iterator>> order;
    order.reserve(m_values.size());
    for (auto it = m_values.begin(); it != m_values.end(); ++it) {
        const auto at = m_written.find(it->first);
        order.emplace_back(at == m_written.end() ? 0 : at->second, it);
    }
    std::stable_sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &[seq, entry] : order) {
        const auto &[key, value] = *entry;
        const Device *d = m_registry.findDevice(key.first);
        const Address *a = d ? d->address(utf8(key.second)) : nullptr;
        if (!a) continue;
        for (const Patch &p : d->patches) {
            if (p.direction != Direction::Out || !m_dmxEndpoints.count(p.endpoint)) continue;
            auto &levels = next[{outputOf(p.endpoint), p.universe}];
            core::writeDmx(*d, p, *a, value, reinterpret_cast<std::uint8_t *>(levels.data()), std::size_t(levels.size()));
        }
    }
    if (next != m_dmx) {
        m_dmx = std::move(next);
        m_dmxUnsaid = true;
    }
}

bool Devices::send(quint64 id, const QString &path, double value, bool always)
{
    const Device *d = m_registry.findDevice(id);
    if (!d || !std::isfinite(value)) return false;
    const std::string p = utf8(path);
    const Address *address = d->address(p);
    if (d->kind == Kind::Dmx) {
        if (!address || d->patches.empty()) return false;
        m_values[{id, path}] = value;
        m_written[{id, path}] = ++m_writes;
        rebuildDmxLater();
        return true;
    }
    // Every endpoint it is patched on that is there and not muted; the ones that are online get it
    const core::Plan plan = core::route(*m_store, m_mute, id);
    if (!plan.ok()) return false;
    std::vector<quint64> online;
    for (const core::Target &t : plan.targets)
        if (endpointOnline(t.patch.endpoint, Direction::Out)) online.push_back(t.patch.endpoint);
    if (online.empty()) return false;
    // The same as the last one sent: not again (after the route, so that a device that is muted or offline says so)
    if (const auto last = m_registry.last(id, p); !always && d->kind != Kind::Midi && last && std::abs(*last - value) < 1e-9) return true;
    bool done = false;
    if (d->kind == Kind::Midi) {
        if (!address) return false;
        const auto message = core::midiBytes(*address, value);
        auto &last = m_midiSent[{id, p}];
        if (!always && message == last) return true;
        for (const quint64 endpoint : online) {
            const Endpoint *e = endpointAt(endpoint);
            if (!e) continue;
            const auto &port = m_midi.at(midiKey(*e));
            if (message.size() == 6) {
                port->send({message.begin(), message.begin() + 3});
                port->send({message.begin() + 3, message.end()});
            } else if (!message.empty()) {
                port->send(message);
            }
            done = true;
        }
        last = message;
    } else {
        for (const quint64 endpoint : online) {
            const Endpoint *e = endpointAt(endpoint);
            if (d->kind == Kind::OscQuery) {
                const Link *l = linkOf(endpoint);
                const RemoteNode *n = l && l->client ? l->client->tree().find(utf8(path)) : nullptr;
                if (!n) continue;
                const pxs::core::Value arg = n->type == "T" || n->type == "F" ? pxs::core::Value(value >= 0.5) : pxs::core::Value(value);
                done = l->client->write(path, {arg}) || done;
            } else if (d->kind == Kind::Osc) {
                if (!address || !e) return false;
                done = udpFor(linkOf(endpoint)->address)
                               .writeDatagram(bytes(pxs::core::osc::encode(core::oscMessage(*address, value))), linkOf(endpoint)->address,
                                              e->port) > 0 ||
                       done;
            }
        }
    }
    if (done) {
        m_registry.changed(id, p, value);
        ++m_sent;
    }
    return done;
}
bool Devices::sendTo(quint64 endpoint, const QString &path, char type, double value)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e || e->kind != Kind::Osc || m_mute.muted(Kind::Osc) || !endpointOnline(endpoint, Direction::Out) || !std::isfinite(value)) return false;
    if (udpFor(linkOf(endpoint)->address)
            .writeDatagram(bytes(pxs::core::osc::encode(core::oscMessage(utf8(path), type, value))), linkOf(endpoint)->address, e->port) <=
        0)
        return false;
    ++m_sent;
    return true;
}

namespace {

// One typed value as OSC arguments: a vector is its floats, one each
pxs::core::osc::Message eventMessage(const std::string &address, const std::vector<pxs::core::Value> &args)
{
    pxs::core::osc::Message m;
    m.address = address;
    const auto add = [&m](char tag, pxs::core::osc::Value v) { m.types += tag; m.args.push_back(std::move(v)); };
    const auto floats = [&add](const auto &vec) { for (const float f : vec) add('f', f); };
    for (const pxs::core::Value &a : args) {
        if (a.isNil()) add('N', std::monostate{});
        else if (const auto *b = a.get<bool>()) add(*b ? 'T' : 'F', *b);
        else if (const auto *i = a.get<std::int32_t>()) add('i', *i);
        else if (const auto *h = a.get<std::int64_t>()) add('h', *h);
        else if (const auto *f = a.get<float>()) add('f', *f);
        else if (const auto *d = a.get<double>()) add('d', *d);
        else if (const auto *s = a.get<std::string>()) add('s', *s);
        else if (const auto *blob = a.get<pxs::core::Blob>()) add('b', *blob);
        else if (const auto *v2 = a.get<pxs::core::Vec2>()) floats(*v2);
        else if (const auto *v3 = a.get<pxs::core::Vec3>()) floats(*v3);
        else if (const auto *v4 = a.get<pxs::core::Vec4>()) floats(*v4);
    }
    return m;
}

} // namespace

bool Devices::sendEvent(quint64 id, const QString &path, const std::vector<pxs::core::Value> &args)
{
    const Device *d = m_registry.findDevice(id);
    if (!d || args.empty()) return false;
    if (d->kind != Kind::OscQuery && d->kind != Kind::Osc) return false; // DMX and MIDI take numbers only (the sink sends their switch, choice or number)
    const core::Plan plan = core::route(*m_store, m_mute, id);
    if (!plan.ok()) return false;
    bool done = false;
    for (const core::Target &t : plan.targets) {
        const quint64 endpoint = t.patch.endpoint;
        if (!endpointOnline(endpoint, Direction::Out)) continue;
        if (d->kind == Kind::OscQuery) {
            const Link *l = linkOf(endpoint);
            if (!l || !l->client) continue;
            done = l->client->write(path, args) || done;
        } else {
            const Endpoint *e = endpointAt(endpoint);
            if (!e) continue;
            done = udpFor(linkOf(endpoint)->address)
                           .writeDatagram(bytes(pxs::core::osc::encode(eventMessage(utf8(path), args))), linkOf(endpoint)->address,
                                          e->port) > 0 ||
                   done;
        }
    }
    if (done) ++m_sent;
    return done;
}


} // namespace pxs::devices
