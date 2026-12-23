// Devices: the endpoints and how they are reached: discovery, OSCQuery clients, resolving, status.
#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/core/net/discovery.h>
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
#include "Transports.h"
#include "DmxBoard.h"
#include "Receivers.h"
#include "SendState.h"

namespace pxs::devices {

QString hostPort(const QString &host, int port)
{
    return (host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]:%2") : QStringLiteral("%1:%2")).arg(host).arg(port);
}

std::optional<HostPort> parseHostPort(const QString &typed)
{
    const QString s = typed.trimmed();
    HostPort out;
    QString port;
    if (s.startsWith(QLatin1Char('['))) {
        const auto end = s.indexOf(QLatin1Char(']'));
        const QString rest = s.mid(end + 1);
        if (end < 0 || (!rest.isEmpty() && !rest.startsWith(QLatin1Char(':')))) return std::nullopt;
        out.host = s.mid(1, end - 1).trimmed();
        if (rest.isEmpty()) return out;
        port = rest.mid(1);
    } else if (s.count(QLatin1Char(':')) > 1) { // an IPv6 address without brackets has no port: which colon would it be?
        out.host = s;
        return out;
    } else if (const auto colon = s.indexOf(QLatin1Char(':')); colon >= 0) {
        out.host = s.left(colon).trimmed();
        port = s.mid(colon + 1);
    } else if (bool number = false; s.toInt(&number), number) {
        port = s;
    } else {
        out.host = s;
        return out;
    }
    out.port = port.trimmed().toInt();
    if (out.port < 1 || out.port > 65535) return std::nullopt;
    return out;
}

const Endpoint *Devices::endpointAt(quint64 id) const
{
    if (id >= kDmxEndpointBase) {
        const auto it = m_board->endpoints().find(id);
        return it == m_board->endpoints().end() ? nullptr : &it->second;
    }
    return m_registry.findEndpoint(id);
}

std::vector<const Endpoint *> Devices::endpointList() const
{
    auto out = m_registry.endpoints();
    for (const auto &[id, e] : m_board->endpoints()) out.push_back(&e);
    std::stable_sort(out.begin(), out.end(), [](const Endpoint *a, const Endpoint *b) {
        return std::tie(a->kind, a->name) < std::tie(b->kind, b->name);
    });
    return out;
}

void Devices::startDiscovery()
{
    if (m_discovery) return;
    m_discovery = std::make_unique<pxs::core::net::Discovery>(m_loop);
    m_discovery->found = [this](const pxs::core::mdns::Device &d) { found(d); };
    m_discovery->lost = [this](const pxs::core::mdns::Device &lost) {
        if (!m_announced.erase(text(lost.name))) return;
        for (const Endpoint *e : endpointList())
            if (e->kind == Kind::OscQuery && !e->manual && e->name == lost.name) {
                auto &connection = m_transports->link(e->id);
                if (connection.client) connection.client->close();
                connection.ready = false;
                connection.error = QStringLiteral("Gone from the network");
                emit changed();
                break;
            }
    };
    m_discovery->start();
}

void Devices::found(const pxs::core::mdns::Device &device)
{
    const QString deviceName = text(device.name);
    const QHostAddress address = device.address ? QHostAddress(quint32(device.address)) : QHostAddress(); // host order; none: null
    // Not the application itself: what pxs-core announces for it (under a name that may have become another), or its own port on one of this
    // computer's addresses (a loopback, or one the interfaces hold). The name says nothing: another machine may run the same application
    if (device.own ||
        (m_selfPort && device.port == m_selfPort && (address.isLoopback() || QNetworkInterface::allAddresses().contains(address))))
        return;
    const QString host = address.isNull() ? text(device.host) : address.toString();
    const bool appeared = m_announced.insert(deviceName).second;
    const std::string name = device.name;
    for (const Endpoint *e : endpointList()) {
        if (e->kind != Kind::OscQuery || e->manual || e->name != name) continue;
        const quint64 id = e->id;
        const Link *l = m_transports->linkOf(id);
        if (text(e->host) != host || e->port != device.port || !l || !l->client || !l->ready) {
            Endpoint moved = *e;
            moved.host = utf8(host);
            moved.port = device.port;
            m_registry.put(moved);
            openClient(id);
        }
        if (appeared) emit changed();
        return;
    }
    Endpoint e;
    e.kind = Kind::OscQuery;
    e.manual = false;
    e.name = name;
    e.host = utf8(host);
    e.port = device.port;
    const quint64 id = m_registry.put(e);
    Device d;
    d.kind = Kind::OscQuery;
    d.manual = false;
    d.name = name;
    d.patches = {Patch{id, Direction::Out, 1, 1, 1}};
    m_registry.put(d);
    openClient(id);
    emit changed();
}

void Devices::openClient(quint64 endpoint, bool again)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e || e->kind != Kind::OscQuery) return;
    Link &l = m_transports->link(endpoint);
    if (!e->manual && !announced(text(e->name))) {
        l.error = QStringLiteral("Gone from the network");
        return;
    }
    if (!l.client) {
        l.client = std::make_shared<Client>(m_loop);
        Client *c = l.client.get();
        connect(c, &Client::ready, this, [this, endpoint, c] {
            Link &x = m_transports->link(endpoint);
            x.ready = true;
            x.error.clear();
            m_memory->forgetEndpoint(m_registry, endpoint); // a server that came back has lost what it was told
            // A device made by hand on this server takes the name the server gives itself
            if (!c->name().isEmpty())
                for (const Device *d : m_registry.devices())
                    if (d->kind == Kind::OscQuery && d->manual && patchedOn(*d, endpoint) && text(d->name) != c->name()) {
                        Device named = *d;
                        named.name = utf8(c->name());
                        m_registry.put(named);
                        break;
                    }
            emit changed();
        });
        connect(c, &Client::treeChanged, this, [this, endpoint] {
            m_transports->link(endpoint).parameters.reset();
            emit changed();
        });
        connect(c, &Client::failed, this, [this, endpoint](const QString &reason) {
            Link &x = m_transports->link(endpoint);
            const bool news = x.ready || x.error != reason;
            x.ready = false;
            x.error = reason;
            if (news) emit changed();
        });
    }
    l.ready = false;
    if (!again) l.error = QStringLiteral("Reading its namespace…");
    m_memory->forgetEndpoint(m_registry, endpoint);
    l.parameters.reset();
    l.client->open(text(e->host), e->port);
}

void Devices::resolve(quint64 endpoint, bool again)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e) return;
    Link &l = m_transports->link(endpoint);
    l.address = QHostAddress();
    l.looking = false;
    const QString host = text(e->host);
    if (host.isEmpty()) {
        l.error = QStringLiteral("No host");
        return;
    }
    QHostAddress direct;
    if (direct.setAddress(host)) {
        bool mapped = false; // "::ffff:192.0.2.1" is an IPv4 address
        const quint32 v4 = direct.toIPv4Address(&mapped);
        l.address = mapped ? QHostAddress(v4) : direct;
        l.error.clear();
        return;
    }
    if (!again) l.error = QStringLiteral("Looking for ") + host + QStringLiteral("…");
    l.looking = true;
    QHostInfo::lookupHost(host, this, [this, endpoint, host](const QHostInfo &info) {
        const Endpoint *x = endpointAt(endpoint);
        if (!x || text(x->host) != host) return;
        Link &lk = m_transports->link(endpoint);
        lk.looking = false;
        const QString before = lk.error;
        for (const QHostAddress &a : info.addresses()) {
            if (lk.address.isNull() || a.protocol() == QAbstractSocket::IPv4Protocol) lk.address = a; // IPv6 when it has no other
            if (a.protocol() == QAbstractSocket::IPv4Protocol) break;
        }
        lk.error = lk.address.isNull() ? QStringLiteral("Cannot find ") + host : QString();
        if (lk.address.isNull() && lk.error == before) return; // still not there
        if (!lk.address.isNull()) m_memory->forgetEndpoint(m_registry, endpoint); // it is there now: what the other destinations were told, it was not
        emit changed();
    });
}

void Devices::connectEndpoint(quint64 endpoint)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e) return;
    Link &l = m_transports->link(endpoint);
    l.error = text(e->validate());
    m_memory->forgetEndpoint(m_registry, endpoint); // connected (again): it has been told nothing
    switch (e->kind) {
    case Kind::OscQuery: openClient(endpoint); break;
    case Kind::Osc:
        if (l.error.isEmpty()) resolve(endpoint);
        break;
    case Kind::Dmx: break;
    case Kind::Audio: break; // opened by the timecode that is sent on it
    case Kind::Timecode: break; // a device, not an endpoint
    case Kind::Midi: {
        if (!l.error.isEmpty()) break;
        if (!pxs::midi::available()) {
            l.error = QStringLiteral("Built without MIDI");
            break;
        }
        if (!e->isVirtual()) {
            openMidi(endpoint);
            break;
        }
        // Both made: others see the input and the output whatever is patched on them
        const QString key = midiKey(*e);
        std::string err;
        auto &out = m_transports->midi[key];
        if (!out) out = pxs::midi::virtualOutput(core::virtualPortName(*e, Direction::Out), &err);
        auto &in = m_transports->virtualIn[key];
        if (!in && out) in = pxs::midi::virtualInput(core::virtualPortName(*e, Direction::In), &err);
        if (!out || !in) l.error = err.empty() ? QStringLiteral("Cannot make the virtual MIDI ports") : text(err);
        break;
    }
    }
}

bool Devices::openMidi(quint64 endpoint)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e) return false;
    const QString key = midiKey(*e);
    auto port = m_transports->midi[key];
    std::string why;
    if (!port) {
        port = std::make_shared<pxs::midi::Output>();
        if (!port->open(key.toStdString(), &why)) port.reset();
        if (!endpointAt(endpoint)) return false; // removed while it opened
        m_transports->midi[key] = port;
    }
    m_transports->link(endpoint).error = port ? QString() : why.empty() ? QStringLiteral("Cannot open the MIDI port") : text(why);
    return bool(port);
}

void Devices::lookAgain()
{
    bool news = m_receivers->lookAgain();
    std::vector<quint64> ids;
    for (const Endpoint *e : endpointList()) ids.push_back(e->id);
    for (const quint64 id : ids) {
        const Endpoint *e = endpointAt(id);
        const Link *l = m_transports->linkOf(id);
        if (!e || !l) continue;
        if (e->kind == Kind::OscQuery) {
            if (l->client && l->client->state() == Client::State::Failed) openClient(id, true);
        } else if (e->kind == Kind::Osc) {
            if (l->address.isNull() && !l->looking && e->validate().empty()) resolve(id, true);
        } else if (e->kind == Kind::Midi && !e->isVirtual() && pxs::midi::available()) {
            auto &port = m_transports->midi[midiKey(*e)];
            const bool had = bool(port);
            if (had && port->connected()) continue;
            port.reset(); // closed before it is opened again
            const bool opened = openMidi(id);
            if (opened) m_memory->forgetEndpoint(m_registry, id); // it has been told nothing
            news = news || had || opened;
        }
    }
    if (news) emit changed();
    m_lookAgain.start();
}

bool Devices::announced(const QString &name) const { return m_announced.count(name) != 0; }

void Devices::setReferencedDevices(std::set<quint64> ids)
{
    if (ids == m_referenced) return;
    bool changedReferences = false;
    for (const Device *device : m_registry.devices())
        if (device->kind == Kind::OscQuery && !device->manual && ids.count(device->id) != m_referenced.count(device->id)) {
            changedReferences = true;
            break;
        }
    m_referenced = std::move(ids);
    if (changedReferences) emit changed();
}

// ---- endpoints

std::vector<const Endpoint *> Devices::endpoints() const { return endpointList(); }

const Endpoint *Devices::endpoint(quint64 id) const { return endpointAt(id); }

bool Devices::endpointOnline(quint64 id) const
{
    return endpointOnline(id, Direction::In) || endpointOnline(id, Direction::Out);
}

bool Devices::endpointOnline(quint64 id, Direction direction) const
{
    const Endpoint *e = endpointAt(id);
    if (!e) return false;
    if (direction == Direction::In) {
        if (e->kind == Kind::Midi) return m_receivers->hasMidi(id);
        if (e->kind == Kind::Osc) return m_receivers->hasOsc(e->port);
        if (e->kind == Kind::Dmx) {
            return m_receivers->hasDmx(id);
        }
        return false;
    }
    const Link *l = m_transports->linkOf(id);
    switch (e->kind) {
    case Kind::OscQuery: return l && l->ready;
    case Kind::Osc: return l && !l->address.isNull() && l->error.isEmpty();
    case Kind::Midi: {
        const auto port = m_transports->midi.find(midiKey(*e));
        return l && l->error.isEmpty() && port != m_transports->midi.end() && port->second;
    }
    case Kind::Dmx: return e->validate().empty();
    case Kind::Audio: return false; // not opened yet
    case Kind::Timecode: return false;
    }
    return false;
}

bool Devices::patchOnline(const Patch &patch) const
{
    const auto *e = endpointAt(patch.endpoint);
    if (e && e->kind == Kind::Dmx && patch.direction == Direction::In) return m_receivers->dmxOnline(patch);
    return endpointOnline(patch.endpoint, patch.direction);
}

QString Devices::endpointStatus(quint64 id) const
{
    const Endpoint *e = endpointAt(id);
    if (!e) return {};
    if (endpointOnline(id)) {
        if (e->kind == Kind::Dmx) return QStringLiteral("Sends its universes");
        if (e->kind == Kind::Midi && e->isVirtual())
            return QStringLiteral("Ports %1 and %2").arg(text(core::virtualPortName(*e, Direction::In)), text(core::virtualPortName(*e, Direction::Out)));
        if (e->kind == Kind::Midi) return QStringLiteral("Port open");
        return QStringLiteral("Connected");
    }
    if (const Link *l = m_transports->linkOf(id); l && !l->error.isEmpty()) return l->error;
    if (e->kind == Kind::Audio) return QStringLiteral("Not opened yet");
    return text(e->validate());
}

quint64 Devices::addEndpoint(Endpoint endpoint)
{
    endpoint.id = 0;
    endpoint.manual = true;
    // The same point of the transport is the same endpoint: its key is its identity
    for (const Endpoint *e : endpointList())
        if (e->key() == endpoint.key()) return e->id;
    // From its server: addOscQuery; DMX: the outputs; timecode: a device
    if (endpoint.kind == Kind::OscQuery || endpoint.kind == Kind::Dmx || endpoint.kind == Kind::Timecode) return 0;
    if (endpoint.name.empty()) endpoint.name = core::name(endpoint.kind);
    const quint64 id = m_registry.put(endpoint);
    connectEndpoint(id);
    emit changed();
    return id;
}

bool Devices::setEndpoint(const Endpoint &endpoint)
{
    const Endpoint *was = endpointAt(endpoint.id);
    if (!was || !was->manual || was->kind != endpoint.kind) return false;
    Endpoint e = endpoint;
    e.manual = true;
    const bool moved = e.host != was->host || e.port != was->port || e.midiPort != was->midiPort || e.audioDevice != was->audioDevice
        || e.name != was->name;
    m_registry.put(e);
    m_memory->forgetEndpoint(m_registry, e.id); // a new destination has been told nothing yet
    if (moved) {
        for (const auto *device : m_registry.devices())
            if (patchedIn(*device, e.id)) m_receivers->forget(device->id);
        connectEndpoint(e.id);
        pruneMidi(); // the port it had, if nothing else uses it
    }
    emit changed();
    return true;
}

void Devices::removeEndpoint(quint64 id)
{
    const Endpoint *e = endpointAt(id);
    if (!e || !e->manual) return;
    // The devices patched on it lose that patch
    for (const Device *d : m_registry.devices()) {
        if (!patchedOn(*d, id)) continue;
        if (patchedIn(*d, id)) m_receivers->forget(d->id);
        Device without = *d;
        without.patches.erase(std::remove_if(without.patches.begin(), without.patches.end(), [id](const Patch &p) { return p.endpoint == id; }),
                              without.patches.end());
        m_registry.put(without);
    }
    m_transports->drop(id);
    m_registry.remove(id);
    pruneMidi();
    rebuildDmx();
    emit changed();
}

void Devices::refreshEndpoint(quint64 id)
{
    if (const Endpoint *e = endpointAt(id); e && e->kind == Kind::Midi) { // opened again
        m_receivers->closeMidi(id);
        m_transports->closeMidi(midiKey(*e));
    }
    connectEndpoint(id);
    emit changed();
}

// ---- devices


} // namespace pxs::devices
