// Devices: what goes out: the DMX outputs, the sends of values and events.
#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/Discovery.h>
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

pxs::dmx::AppUniverses Devices::dmxUniverses() const { return m_dmx; }

void Devices::setDmxOutputs(const std::vector<pxs::dmx::Output> &given)
{
    // Ids given where missing or taken, the rate of the protocol's, the priority and the port in their ranges
    std::vector<pxs::dmx::Output> outputs = given;
    std::set<quint64> ids;
    quint64 next = 1;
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
    // Every universe a fixture is patched in exists (it is sent, at zero); each circuit that has a value is written in each of its
    // patches. Two circuits on one channel: the one written last holds it, and the editor shows the overlap.
    pxs::dmx::AppUniverses next;
    for (const Device *d : m_registry.devices()) {
        if (d->kind != Kind::Dmx) continue;
        for (const Patch &p : d->patches) {
            if (p.direction != Direction::Out || !m_dmxEndpoints.count(p.endpoint)) continue; // an input writes nothing; no output: offline
            auto &levels = next[{outputOf(p.endpoint), p.universe}];
            if (levels.size() != pxs::core::dmx::kChannelCount) levels = QByteArray(pxs::core::dmx::kChannelCount, '\0');
        }
    }
    for (const auto &[key, value] : m_values) {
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
        emit dmxChanged();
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
        rebuildDmx();
        return true;
    }
    if (const auto last = m_registry.last(id, p); !always && d->kind != Kind::Midi && last && std::abs(*last - value) < 1e-9) return true; // the same: not again
    // Every endpoint it is patched on that is there and not muted; the ones that are online get it
    const core::Plan plan = core::route(*m_store, m_mute, id);
    if (!plan.ok()) return false;
    std::vector<quint64> online;
    for (const core::Target &t : plan.targets)
        if (endpointOnline(t.patch.endpoint, Direction::Out)) online.push_back(t.patch.endpoint);
    if (online.empty()) return false;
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
                const RemoteNode *n = l && l->client ? l->client->tree().find(path) : nullptr;
                if (!n) continue;
                const QJsonValue arg = n->type == QLatin1String("T") || n->type == QLatin1String("F") ? QJsonValue(value >= 0.5) : QJsonValue(value);
                done = l->client->write(path, QJsonArray{arg}) || done;
            } else if (d->kind == Kind::Osc) {
                if (!address || !e) return false;
                done = m_udp.writeDatagram(bytes(pxs::core::osc::encode(core::oscMessage(*address, value))), linkOf(endpoint)->address, e->port) > 0 || done;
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
    if (m_udp.writeDatagram(bytes(pxs::core::osc::encode(core::oscMessage(utf8(path), type, value))), linkOf(endpoint)->address, e->port) <= 0) return false;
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

// The same arguments for an OSCQuery server: one JSON value each (a blob as base64)
QJsonArray eventJson(const std::vector<pxs::core::Value> &args)
{
    QJsonArray out;
    const auto floats = [&out](const auto &vec) { for (const float f : vec) out.append(double(f)); };
    for (const pxs::core::Value &a : args) {
        if (a.isNil()) out.append(QJsonValue::Null);
        else if (const auto *b = a.get<bool>()) out.append(*b);
        else if (const auto *i = a.get<std::int32_t>()) out.append(double(*i));
        else if (const auto *h = a.get<std::int64_t>()) out.append(double(*h));
        else if (const auto *f = a.get<float>()) out.append(double(*f));
        else if (const auto *d = a.get<double>()) out.append(*d);
        else if (const auto *s = a.get<std::string>()) out.append(QString::fromStdString(*s));
        else if (const auto *blob = a.get<pxs::core::Blob>()) out.append(QString::fromLatin1(bytes(*blob).toBase64()));
        else if (const auto *v2 = a.get<pxs::core::Vec2>()) floats(*v2);
        else if (const auto *v3 = a.get<pxs::core::Vec3>()) floats(*v3);
        else if (const auto *v4 = a.get<pxs::core::Vec4>()) floats(*v4);
    }
    return out;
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
            done = l->client->write(path, eventJson(args)) || done;
        } else {
            const Endpoint *e = endpointAt(endpoint);
            if (!e) continue;
            done = m_udp.writeDatagram(bytes(pxs::core::osc::encode(eventMessage(utf8(path), args))), linkOf(endpoint)->address, e->port) > 0 || done;
        }
    }
    if (done) ++m_sent;
    return done;
}


} // namespace pxs::devices
