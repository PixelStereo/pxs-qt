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

namespace pxs::devices {

namespace core = pxs::core::device;
using pxs::oscquery::Client;
using pxs::oscquery::RemoteNode;

namespace {

std::string utf8(const QString &s) { return s.toUtf8().toStdString(); }
QString text(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

QByteArray bytes(const std::vector<std::uint8_t> &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }

QJsonObject parsed(const std::string &json) { return QJsonDocument::fromJson(QByteArray::fromStdString(json)).object(); }

// The writable numeric nodes, as an editor names them ("Mixer › Fader 1"), by their path in the device
void collect(const RemoteNode &node, const QString &category, std::vector<ParamInfo> &out)
{
    for (const auto &[name, child] : node.children) {
        pxs::core::tree::ParamInfo core;
        if ((child.access & 2) && child.kind != QLatin1String("signal") && child.toParamInfo(&core) &&
            (core.type == pxs::core::tree::ParamInfo::Type::Float || core.type == pxs::core::tree::ParamInfo::Type::Int ||
             core.type == pxs::core::tree::ParamInfo::Type::Bool)) {
            ParamInfo p = ParamInfo::fromCore(core);
            p.path = child.path;
            p.label = category.isEmpty() ? child.name : category + QStringLiteral(" › ") + child.name;
            p.animatable = true;
            if (p.type == ParamInfo::Type::Bool) { // driven as 0..1: on from the middle
                p.type = ParamInfo::Type::Float;
                p.min = p.lo = 0;
                p.max = p.hi = 1;
            }
            out.push_back(p);
        }
        collect(child, category.isEmpty() ? child.name : category + QStringLiteral(" › ") + child.name, out);
    }
}

// The port an endpoint opens: a port of the machine by its name, or a virtual one by its endpoint's name
QString midiKey(const Endpoint &e) { return e.isVirtual() ? QStringLiteral("@virtual:") + text(e.name) : text(e.midiPort); }

bool patchedOn(const Device &device, std::uint64_t endpoint)
{
    return std::any_of(device.patches.begin(), device.patches.end(), [endpoint](const Patch &p) { return p.endpoint == endpoint; });
}

bool patchedIn(const Device &device, quint64 endpoint)
{
    return std::any_of(device.patches.begin(), device.patches.end(), [endpoint](const Patch &p) {
        return p.endpoint == endpoint && p.direction == Direction::In;
    });
}

QNetworkInterface dmxInterface(const QString &address)
{
    const QHostAddress ip(address);
    QNetworkInterface fallback;
    for (const auto &network : QNetworkInterface::allInterfaces()) {
        if (!network.flags().testFlag(QNetworkInterface::IsUp)) continue;
        for (const auto &entry : network.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            if (!address.isEmpty()) {
                if (entry.ip() == ip) return network;
            } else {
                if (!network.flags().testFlag(QNetworkInterface::IsLoopBack) &&
                    network.flags().testFlag(QNetworkInterface::CanMulticast)) return network;
                fallback = network;
            }
        }
    }
    return fallback;
}

} // namespace

// What an endpoint is connected through, as it is now
struct Devices::Link {
    std::unique_ptr<Client> client; // OSCQuery
    QHostAddress address;           // OSC: resolved
    bool ready = false;             // OSCQuery: its namespace is read
    QString error;                  // why it cannot carry values
};

struct Devices::MidiReceiver {
    QString key;
    std::shared_ptr<pxs::midi::SharedInput> port;
    int subscription = 0;
    std::shared_ptr<int> lifetime = std::make_shared<int>();
    std::array<std::array<int, 64>, 16> controls{};

    ~MidiReceiver()
    {
        lifetime.reset();
        if (port) port->stop(subscription);
    }
};

namespace {
// pxs-core's patching and routing over these devices: what they change goes through the same calls as a change of the user's
class DevicesStore : public core::Store
{
public:
    explicit DevicesStore(Devices &devices) : m_devices(devices) {}
    const core::Device *device(std::uint64_t id) const override { return m_devices.find(id); }
    const core::Endpoint *endpoint(std::uint64_t id) const override { return m_devices.endpoint(id); }
    std::vector<const core::Device *> devices() const override { return m_devices.all(); }
    std::vector<const core::Endpoint *> endpoints() const override { return m_devices.endpoints(); }
    std::uint64_t addEndpoint(core::Endpoint endpoint) override { return m_devices.addEndpoint(std::move(endpoint)); }
    bool setEndpoint(const core::Endpoint &endpoint) override { return m_devices.setEndpoint(endpoint); }
    void removeEndpoint(std::uint64_t id) override { m_devices.removeEndpoint(id); }
    bool setDevice(const core::Device &device) override { return m_devices.set(device); }
    void removeDevice(std::uint64_t id) override { m_devices.remove(id); }

private:
    Devices &m_devices;
};
} // namespace

void Devices::setMuted(Kind kind, bool muted)
{
    if (m_mute.set(kind, muted)) emit muteChanged();
}

Devices::Devices(const QString &selfName, quint16 selfPort, QObject *parent)
    : QObject(parent), m_selfName(selfName), m_selfPort(selfPort), m_store(std::make_unique<DevicesStore>(*this))
{
    m_udp.bind(QHostAddress::AnyIPv4, 0);
    connect(this, &Devices::changed, this, &Devices::syncReceivers, Qt::DirectConnection);
}

Devices::~Devices() { m_midiReceivers.clear(); }

void Devices::setOwnOscPort(quint16 port)
{
    m_selfOscPort = port;
    emit changed();
}

void Devices::syncReceivers()
{
    std::map<quint64, QString> midi;
    std::set<quint16> osc;
    for (const Device *d : m_registry.devices()) {
        for (const Patch &p : d->patches) {
            const Endpoint *e = endpointAt(p.endpoint);
            if (p.direction != Direction::In || !e || e->kind != d->kind) continue;
            if (e->kind == Kind::Midi) midi.emplace(e->id, midiKey(*e));
            if (e->kind == Kind::Osc && e->port && e->port != m_selfOscPort) osc.insert(e->port);
        }
    }

    for (auto it = m_oscReceivers.begin(); it != m_oscReceivers.end();)
        it = osc.count(it->first) ? std::next(it) : m_oscReceivers.erase(it);
    for (const auto port : osc) {
        if (m_oscReceivers.count(port)) continue;
        auto socket = std::make_unique<QUdpSocket>();
        if (!socket->bind(QHostAddress::Any, port, QUdpSocket::DontShareAddress)) continue;
        connect(socket.get(), &QUdpSocket::readyRead, this, [this, port] {
            if (const auto it = m_oscReceivers.find(port); it != m_oscReceivers.end()) receiveOsc(*it->second);
        });
        m_oscReceivers.emplace(port, std::move(socket));
    }

    for (auto it = m_midiReceivers.begin(); it != m_midiReceivers.end();) {
        const auto desired = midi.find(it->first);
        it = desired != midi.end() && desired->second == it->second->key ? std::next(it) : m_midiReceivers.erase(it);
    }
    for (const auto &[id, key] : midi) {
        if (m_midiReceivers.count(id)) continue;
        auto receiver = std::make_unique<MidiReceiver>();
        receiver->key = key;
        const auto callback = [this, id = id, lifetime = std::weak_ptr<int>(receiver->lifetime)](const uint8_t *data, size_t size) {
            pxs::core::midi::Message message;
            if (!pxs::core::midi::parse(data, size, message)) return;
            QMetaObject::invokeMethod(this, [this, id, message, lifetime] {
                if (!lifetime.expired()) receiveMidi(id, message);
            }, Qt::QueuedConnection);
        };
        const Endpoint *e = endpointAt(id);
        if (e->isVirtual()) {
            const auto port = m_virtualIn.find(key);
            if (port == m_virtualIn.end() || !port->second) continue;
            receiver->port = port->second;
        } else {
            receiver->port = pxs::midi::openInput(key, nullptr);
        }
        if (!receiver->port) continue;
        receiver->subscription = receiver->port->listen(callback);
        m_midiReceivers.emplace(id, std::move(receiver));
    }
    syncDmxReceivers();
}

void Devices::syncDmxReceivers()
{
    std::map<DmxReceiverKey, QSet<int>> desired;
    m_dmxReceiverOf.clear();
    m_dmxMulticastInputs.clear();
    for (const auto &output : m_outputs) {
        const quint64 endpoint = dmxEndpointOf(output.id);
        const bool sacn = output.protocol == pxs::dmx::Protocol::Sacn;
        QSet<int> universes;
        for (const Device *d : m_registry.devices())
            if (d->kind == Kind::Dmx)
                for (const Patch &p : d->patches)
                    if (p.endpoint == endpoint && p.direction == Direction::In && p.universe >= 1 &&
                        output.wireUniverse(p.universe) <= output.highestUniverse())
                        universes.insert(output.wireUniverse(p.universe));
        if (universes.isEmpty()) continue;
        const auto network = dmxInterface(output.interfaceAddress);
        if (!network.isValid()) continue;
        const DmxReceiverKey key{sacn, quint16(output.effectivePort()), network.index()};
        auto &groups = desired[key];
        if (sacn && output.delivery == pxs::dmx::Delivery::Group) {
            groups.unite(universes);
            m_dmxMulticastInputs.insert(endpoint);
        }
        m_dmxReceiverOf.emplace(endpoint, key);
    }
    for (auto it = m_dmxReceivers.begin(); it != m_dmxReceivers.end();)
        it = desired.count(it->first) ? std::next(it) : m_dmxReceivers.erase(it);
    for (const auto &[key, universes] : desired) {
        const auto [sacn, port, index] = key;
        if (!m_dmxReceivers.count(key)) {
            auto monitor = std::make_unique<pxs::dmx::Monitor>();
            monitor->setPorts(port, port);
            if (!monitor->start(QNetworkInterface::interfaceFromIndex(index), nullptr, !sacn, sacn)) continue;
            monitor->setOwnSource([this](const pxs::dmx::Frame &frame, const QHostAddress &from, quint16 sourcePort) {
                return m_dmxSender && m_dmxSender->ownsFrame(frame, from, sourcePort);
            });
            connect(monitor.get(), &pxs::dmx::Monitor::frameReceived, this, [this, key = key](bool, int universe) {
                receiveDmx(key, universe);
            }, Qt::QueuedConnection);
            m_dmxReceivers.emplace(key, std::move(monitor));
        }
        auto &monitor = *m_dmxReceivers.at(key);
        if (sacn) monitor.listenToUniverses(universes, nullptr);
        monitor.prune();
    }
}

bool Devices::dmxPatchOnline(const Patch &patch) const
{
    const auto source = m_dmxReceiverOf.find(patch.endpoint);
    if (source == m_dmxReceiverOf.end()) return false;
    const auto monitor = m_dmxReceivers.find(source->second);
    if (monitor == m_dmxReceivers.end() || !monitor->second->listening() || patch.universe < 1) return false;
    if (!std::get<0>(source->second)) return patch.universe <= 32768;
    return patch.universe <= 63999 && (!m_dmxMulticastInputs.count(patch.endpoint) || monitor->second->listensToUniverse(patch.universe));
}

void Devices::receiveDmx(const DmxReceiverKey &key, int universe)
{
    const auto monitor = m_dmxReceivers.find(key);
    if (monitor == m_dmxReceivers.end()) return;
    const bool sacn = std::get<0>(key);
    monitor->second->prune();
    const auto levels = monitor->second->merged(sacn, universe, pxs::dmx::MergeMode::HTP, true);
    if (levels.isEmpty()) return;
    std::map<std::pair<quint64, QString>, double> updates;
    for (const Device *d : m_registry.devices()) {
        if (d->kind != Kind::Dmx) continue;
        for (const Patch &p : d->patches) {
            if (p.direction != Direction::In || p.universe != universe + (sacn ? 0 : 1)) continue;
            const auto source = m_dmxReceiverOf.find(p.endpoint);
            if (source == m_dmxReceiverOf.end() || source->second != key || !dmxPatchOnline(p)) continue;
            for (const Address &a : d->addresses) {
                const auto [first, width] = core::dmxChannels(*d, p, a);
                if (!first || first - 1 + width > levels.size()) continue;
                const int coarse = quint8(levels[first - 1]);
                const int level = width == 2 ? (coarse << 8) | quint8(levels[first]) : coarse;
                updates[{d->id, text(a.path)}] = level;
            }
        }
    }
    for (const auto &[target, value] : updates) {
        const auto &[id, path] = target;
        if (!m_registry.findDevice(id)) continue;
        const auto before = m_received.find(target);
        if (before == m_received.end() || before->second != value) storeReceived(id, path, value);
    }
}

void Devices::storeReceived(quint64 id, const QString &path, double value)
{
    m_received[{id, path}] = value;
    emit received(id, path, value);
}

void Devices::forgetReceived(quint64 id)
{
    auto it = m_received.lower_bound({id, {}});
    while (it != m_received.end() && it->first.first == id) it = m_received.erase(it);
}

void Devices::receiveMidi(quint64 endpoint, const pxs::core::midi::Message &message)
{
    using MidiKind = pxs::core::midi::Kind;
    const auto receiver = m_midiReceivers.find(endpoint);
    if (receiver == m_midiReceivers.end()) return;
    const int rawCc = int(std::round(message.value * 127));
    auto &controls = receiver->second->controls[size_t(message.channel - 1)];
    if (message.kind == MidiKind::ControlChange && message.number < 64)
        controls[size_t(message.number)] = rawCc;
    std::vector<std::tuple<quint64, QString, double>> updates;
    for (const Device *d : m_registry.devices()) {
        if (d->kind != Kind::Midi || !patchedIn(*d, endpoint)) continue;
        for (const Address &a : d->addresses) {
            if (a.midiChannel != message.channel || a.message != message.kind) continue;
            double value;
            if (a.message == MidiKind::ControlChange && a.fine && a.number >= 0 && a.number < 32) {
                if (message.number != a.number && message.number != a.number + 32) continue;
                value = (controls[size_t(a.number)] << 7) | controls[size_t(a.number + 32)];
            } else {
                if (a.message != MidiKind::PitchBend && a.number != message.number) continue;
                value = std::round(message.value * core::nativeMaximum(Kind::Midi, a));
            }
            updates.emplace_back(d->id, text(a.path), value);
        }
    }
    for (const auto &[id, path, value] : updates)
        if (const Device *d = m_registry.findDevice(id); d && patchedIn(*d, endpoint)) storeReceived(id, path, value);
}

void Devices::receiveOsc(QUdpSocket &socket)
{
    const auto port = socket.localPort();
    std::vector<pxs::core::osc::Message> messages;
    int budget = 32;
    while (socket.hasPendingDatagrams() && budget--) {
        const auto datagram = socket.receiveDatagram();
        const QByteArray data = datagram.data();
        if (datagram.senderPort() == m_udp.localPort() &&
            (datagram.senderAddress().isLoopback() || QNetworkInterface::allAddresses().contains(datagram.senderAddress()))) continue;
        pxs::core::osc::decode(reinterpret_cast<const uint8_t *>(data.constData()), size_t(data.size()), messages);
    }
    if (socket.hasPendingDatagrams()) {
        QTimer::singleShot(0, this, [this, pending = QPointer<QUdpSocket>(&socket)] {
            if (pending) receiveOsc(*pending);
        });
    }
    for (const auto &message : messages) {
        if (message.args.empty() || message.types.empty() || std::string_view("TFihfd").find(message.types.front()) == std::string_view::npos) continue;
        const auto value = std::visit([](const auto &arg) -> double {
            if constexpr (std::is_arithmetic_v<std::decay_t<decltype(arg)>>) return double(arg);
            return 0.0;
        }, message.args.front());
        if (!std::isfinite(value)) continue;
        std::vector<quint64> targets;
        for (const Device *d : m_registry.devices()) {
            if (d->kind != Kind::Osc || (!d->addresses.empty() && !d->address(message.address))) continue;
            if (std::any_of(d->patches.begin(), d->patches.end(), [this, port](const Patch &p) {
                const Endpoint *e = endpointAt(p.endpoint);
                return p.direction == Direction::In && e && e->kind == Kind::Osc && e->port == port;
            })) targets.push_back(d->id);
        }
        const auto path = text(message.address);
        for (const auto id : targets) {
            const auto *device = m_registry.findDevice(id);
            if (!device) continue;
            if (device->addresses.empty() && !m_received.count({id, path})) {
                constexpr int maxOpenAddresses = 1024;
                auto it = m_received.lower_bound({id, {}});
                int count = 0;
                while (it != m_received.end() && it->first.first == id && count < maxOpenAddresses) { ++it; ++count; }
                if (count == maxOpenAddresses) continue;
            }
            storeReceived(id, path, value);
        }
    }
}

Devices::Link &Devices::link(quint64 endpoint)
{
    auto &l = m_links[endpoint];
    if (!l) l = std::make_unique<Link>();
    return *l;
}

const Devices::Link *Devices::linkOf(quint64 endpoint) const
{
    const auto it = m_links.find(endpoint);
    return it == m_links.end() ? nullptr : it->second.get();
}

const Endpoint *Devices::endpointAt(quint64 id) const
{
    if (id >= kDmxEndpointBase) {
        const auto it = m_dmxEndpoints.find(id);
        return it == m_dmxEndpoints.end() ? nullptr : &it->second;
    }
    return m_registry.findEndpoint(id);
}

std::vector<const Endpoint *> Devices::endpointList() const
{
    auto out = m_registry.endpoints();
    for (const auto &[id, e] : m_dmxEndpoints) out.push_back(&e);
    std::stable_sort(out.begin(), out.end(), [](const Endpoint *a, const Endpoint *b) {
        return std::tie(a->kind, a->name) < std::tie(b->kind, b->name);
    });
    return out;
}

void Devices::startDiscovery()
{
    if (m_discovery) return;
    m_discovery = new pxs::oscquery::Discovery(this);
    connect(m_discovery, &pxs::oscquery::Discovery::deviceFound, this, [this](const pxs::oscquery::Device &d) { found(d); });
    connect(m_discovery, &pxs::oscquery::Discovery::deviceLost, this, [this](const pxs::oscquery::Device &lost) {
        if (!m_announced.erase(lost.name)) return;
        for (const Endpoint *e : endpointList())
            if (e->kind == Kind::OscQuery && !e->manual && e->name == utf8(lost.name)) {
                auto &connection = link(e->id);
                if (connection.client) connection.client->close();
                connection.ready = false;
                connection.error = QStringLiteral("Gone from the network");
                emit changed();
                break;
            }
    });
    m_discovery->start();
}

void Devices::found(const pxs::oscquery::Device &device)
{
    // Not the application itself: its own name, or its own port on one of this computer's addresses (a loopback, or one the
    // interfaces hold). A host name that starts like this one's is not enough: "studio" also starts "studio-rehearsal".
    if (device.name == m_selfName ||
        (m_selfPort && device.port == m_selfPort && (device.address.isLoopback() || QNetworkInterface::allAddresses().contains(device.address))))
        return;
    const QString host = device.address.isNull() ? device.host : device.address.toString();
    const bool appeared = m_announced.insert(device.name).second;
    const std::string name = utf8(device.name);
    for (const Endpoint *e : endpointList()) {
        if (e->kind != Kind::OscQuery || e->manual || e->name != name) continue;
        const quint64 id = e->id;
        const Link *l = linkOf(id);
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

void Devices::openClient(quint64 endpoint)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e || e->kind != Kind::OscQuery) return;
    Link &l = link(endpoint);
    if (!e->manual && !announced(text(e->name))) {
        l.error = QStringLiteral("Gone from the network");
        return;
    }
    if (!l.client) {
        l.client = std::make_unique<Client>();
        Client *c = l.client.get();
        connect(c, &Client::ready, this, [this, endpoint, c] {
            Link &x = link(endpoint);
            x.ready = true;
            x.error.clear();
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
        connect(c, &Client::treeChanged, this, &Devices::changed);
        connect(c, &Client::failed, this, [this, endpoint](const QString &reason) {
            Link &x = link(endpoint);
            x.ready = false;
            x.error = reason;
            emit changed();
        });
    }
    l.ready = false;
    l.error = QStringLiteral("Reading its namespace…");
    m_registry.forgetSent(endpoint);
    l.client->open(text(e->host), e->port);
}

void Devices::resolve(quint64 endpoint)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e) return;
    Link &l = link(endpoint);
    l.address = QHostAddress();
    const QString host = text(e->host);
    if (host.isEmpty()) {
        l.error = QStringLiteral("No host");
        return;
    }
    QHostAddress direct;
    if (direct.setAddress(host)) {
        l.address = direct;
        l.error.clear();
        return;
    }
    l.error = QStringLiteral("Looking for ") + host + QStringLiteral("…");
    QHostInfo::lookupHost(host, this, [this, endpoint, host](const QHostInfo &info) {
        const Endpoint *x = endpointAt(endpoint);
        if (!x || text(x->host) != host) return;
        Link &l = link(endpoint);
        for (const QHostAddress &a : info.addresses())
            if (a.protocol() == QAbstractSocket::IPv4Protocol) {
                l.address = a;
                break;
            }
        l.error = l.address.isNull() ? QStringLiteral("Cannot find ") + host : QString();
        emit changed();
    });
}

void Devices::connectEndpoint(quint64 endpoint)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e) return;
    Link &l = link(endpoint);
    l.error = text(e->validate());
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
        const QString key = midiKey(*e);
        auto &out = m_midi[key];
        if (e->isVirtual()) {
            // Both made: others see the input and the output whatever is patched on them
            QString err;
            if (!out) out = pxs::midi::virtualOutput(text(core::virtualPortName(*e, Direction::Out)), &err);
            auto &in = m_virtualIn[key];
            if (!in && out) in = pxs::midi::virtualInput(text(core::virtualPortName(*e, Direction::In)), &err);
            if (!out || !in) l.error = err.isEmpty() ? QStringLiteral("Cannot make the virtual MIDI ports") : err;
            break;
        }
        if (!out) {
            auto port = std::make_shared<pxs::midi::Output>();
            QString err;
            if (port->open(key, &err)) out = std::move(port);
            else l.error = err.isEmpty() ? QStringLiteral("Cannot open the MIDI port") : err;
        }
        break;
    }
    }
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
        if (e->kind == Kind::Midi) return m_midiReceivers.count(id) != 0;
        if (e->kind == Kind::Osc) return m_oscReceivers.count(e->port) != 0;
        if (e->kind == Kind::Dmx) {
            const auto source = m_dmxReceiverOf.find(id);
            return source != m_dmxReceiverOf.end() && m_dmxReceivers.count(source->second) != 0;
        }
        return false;
    }
    const Link *l = linkOf(id);
    switch (e->kind) {
    case Kind::OscQuery: return l && l->ready;
    case Kind::Osc: return l && !l->address.isNull() && l->error.isEmpty();
    case Kind::Midi: {
        const auto port = m_midi.find(midiKey(*e));
        return l && l->error.isEmpty() && port != m_midi.end() && port->second;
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
    if (e && e->kind == Kind::Dmx && patch.direction == Direction::In) return dmxPatchOnline(patch);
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
    if (const Link *l = linkOf(id); l && !l->error.isEmpty()) return l->error;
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
    if (moved) {
        for (const auto *device : m_registry.devices())
            if (patchedIn(*device, e.id)) forgetReceived(device->id);
        connectEndpoint(e.id);
        pruneMidi(); // the port it had, if nothing else uses it
    } else m_registry.forgetSent(e.id);
    emit changed();
    emit dmxChanged();
    return true;
}

void Devices::removeEndpoint(quint64 id)
{
    const Endpoint *e = endpointAt(id);
    if (!e || !e->manual) return;
    const bool dmx = e->kind == Kind::Dmx;
    // The devices patched on it lose that patch
    for (const Device *d : m_registry.devices()) {
        if (!patchedOn(*d, id)) continue;
        if (patchedIn(*d, id)) forgetReceived(d->id);
        Device without = *d;
        without.patches.erase(std::remove_if(without.patches.begin(), without.patches.end(), [id](const Patch &p) { return p.endpoint == id; }),
                              without.patches.end());
        m_registry.put(without);
    }
    m_links.erase(id);
    m_registry.remove(id);
    pruneMidi();
    rebuildDmx();
    emit changed();
    if (dmx) emit dmxChanged();
}

void Devices::refreshEndpoint(quint64 id)
{
    if (const Endpoint *e = endpointAt(id); e && e->kind == Kind::Midi) { // opened again
        m_midiReceivers.erase(id);
        m_midi.erase(midiKey(*e));
        m_virtualIn.erase(midiKey(*e));
    }
    connectEndpoint(id);
    emit changed();
}

// ---- devices

std::vector<const Device *> Devices::all() const
{
    auto devices = m_registry.devices();
    devices.erase(std::remove_if(devices.begin(), devices.end(), [this](const Device *device) {
        return device->kind == Kind::OscQuery && !device->manual && !announced(text(device->name)) && !m_referenced.count(device->id);
    }), devices.end());
    return devices;
}

const Device *Devices::find(quint64 id) const { return m_registry.findDevice(id); }

QString Devices::nameOf(quint64 id) const
{
    if (id == 0) return m_selfName;
    const Device *d = m_registry.findDevice(id);
    return d ? text(d->name) : QString();
}

const Patch *Devices::firstOut(const Device &d) const
{
    for (const Patch &p : d.patches) {
        const Endpoint *e = endpointAt(p.endpoint);
        if (e && p.direction == Direction::Out) return &p;
    }
    return nullptr;
}

QString Devices::patchProblem(const Device &d) const
{
    // The one table (pxs-core's allowed): a patch on an endpoint that is not there yet is not wrong, the device is offline until it is
    for (const Patch &p : d.patches) {
        const Endpoint *e = endpointAt(p.endpoint);
        if (e && p.direction == Direction::In && e->kind == Kind::Osc && m_selfOscPort && e->port == m_selfOscPort)
            return QStringLiteral("UDP port %1 is used by this application's OSC server").arg(e->port);
        if (!e || core::allowed(d.kind, e->kind, p.direction)) continue;
        return QStringLiteral("%1 cannot be patched on %2 %3").arg(QString::fromLatin1(core::name(d.kind)), QString::fromLatin1(core::name(e->kind)),
                                                                   p.direction == Direction::In ? QStringLiteral("IN") : QStringLiteral("OUT"));
    }
    return {};
}

bool Devices::online(quint64 id) const
{
    const Device *d = m_registry.findDevice(id);
    if (!d) return false;
    if (d->kind == Kind::Dmx) {
        if (d->patches.empty()) return false;
        if (!d->validate().empty()) return false;
        return std::all_of(d->patches.begin(), d->patches.end(), [this](const Patch &p) {
            const Endpoint *e = endpointAt(p.endpoint);
            return e && e->kind == Kind::Dmx && patchOnline(p);
        });
    }
    const Patch *out = firstOut(*d);
    if (out && endpointOnline(out->endpoint, Direction::Out)) return true;
    return std::any_of(d->patches.begin(), d->patches.end(), [this](const Patch &p) {
        return p.direction == Direction::In && endpointOnline(p.endpoint, Direction::In);
    });
}

QString Devices::status(quint64 id) const
{
    const Device *d = m_registry.findDevice(id);
    if (!d) return {};
    const Patch *out = firstOut(*d);
    if (!out) {
        if (d->kind == Kind::OscQuery) return QStringLiteral("Not read yet");
        if (d->patches.empty()) return QStringLiteral("Not patched on an output");
        return online(id) ? QStringLiteral("Receiving") : QStringLiteral("Input unavailable");
    }
    if (!online(id)) {
        const Link *l = linkOf(out->endpoint);
        if (l && !l->error.isEmpty()) return l->error;
        return text(d->validate()).isEmpty() ? endpointStatus(out->endpoint) : text(d->validate());
    }
    if (d->kind == Kind::Timecode) return QStringLiteral("Sends timecode");
    if (d->kind == Kind::Dmx) {
        const Patch &p = *out;
        const int footprint = std::max(1, d->footprint());
        return QStringLiteral("Universe %1, channels %2–%3").arg(p.universe).arg(p.start).arg(p.start + footprint - 1);
    }
    const auto n = d->kind == Kind::OscQuery ? params(id).size() : d->addresses.size();
    if (d->kind == Kind::Osc && n == 0) return QStringLiteral("Any address");
    return QStringLiteral("%1 address%2").arg(n).arg(n == 1 ? "" : "es");
}

QString Devices::uniqueName(const Device &device) const
{
    const QString base = text(device.name).trimmed().isEmpty() ? QString::fromLatin1(core::name(device.kind)) : text(device.name).trimmed();
    auto taken = [&](const QString &name) {
        for (const Device *d : m_registry.devices())
            if (d->id != device.id && d->kind == device.kind && text(d->name) == name) return true;
        return false;
    };
    QString name = base;
    for (int n = 2; taken(name); ++n) name = QStringLiteral("%1 %2").arg(base).arg(n);
    return name;
}

quint64 Devices::add(Kind kind)
{
    auto device = core::defaultDevice(kind);
    return device ? add(std::move(*device)) : 0;
}

quint64 Devices::add(Device device)
{
    device.id = 0;
    device.manual = true;
    if (device.kind == Kind::OscQuery || !patchProblem(device).isEmpty()) return 0; // from its server: addOscQuery
    device.name = utf8(uniqueName(device));
    const quint64 id = m_registry.put(device);
    if (device.kind == Kind::Dmx) rebuildDmx();
    emit changed();
    return id;
}

quint64 Devices::addOscQuery(const QString &host, quint16 httpPort)
{
    Endpoint e;
    e.kind = Kind::OscQuery;
    e.manual = true;
    e.host = utf8(host.trimmed());
    e.port = httpPort;
    e.name = utf8(QStringLiteral("%1:%2").arg(host.trimmed()).arg(httpPort));
    // The same server: its device, if it has one
    for (const Device *d : m_registry.devices())
        if (d->kind == Kind::OscQuery && d->manual && !d->patches.empty() && endpointAt(d->patches.front().endpoint)
            && endpointAt(d->patches.front().endpoint)->key() == e.key())
            return d->id;
    const quint64 endpoint = m_registry.put(e);
    Device d;
    d.kind = Kind::OscQuery;
    d.manual = true;
    d.name = e.name;
    d.patches = {Patch{endpoint, Direction::Out, 1, 1, 1}};
    const quint64 id = m_registry.put(d);
    connectEndpoint(endpoint);
    emit changed();
    return id;
}

bool Devices::set(const Device &device)
{
    const Device *was = m_registry.findDevice(device.id);
    if (!was || !was->manual || was->kind != device.kind || !patchProblem(device).isEmpty()) return false;
    Device d = device;
    d.manual = true;
    if (d.kind != Kind::OscQuery) d.name = utf8(uniqueName(d));
    const bool patchesChanged = d.patches != was->patches || d.addresses != was->addresses;
    m_registry.put(d);
    if (patchesChanged) forgetReceived(d.id);
    if (d.kind == Kind::Dmx) rebuildDmx(); // what it took of its universes is let go and taken again
    else if (patchesChanged) m_registry.forgetSent(d.id);
    emit changed();
    return true;
}

bool Devices::addAddress(quint64 id, const Address &address, QString *why)
{
    const auto refuse = [why](const QString &reason) {
        if (why) *why = reason;
        return false;
    };
    const Device *d = m_registry.findDevice(id);
    if (!d || !d->manual) return refuse(QStringLiteral("No such device, or it was not made by hand."));
    if (d->kind == Kind::OscQuery || d->kind == Kind::Timecode || d->kind == Kind::Audio)
        return refuse(QStringLiteral("The addresses of this kind of device are not kept with it."));
    if (d->address(address.path)) return refuse(QStringLiteral("The device already has this address."));
    Device edited = *d;
    edited.addresses.push_back(address);
    if (const std::string problem = edited.validate(); !problem.empty()) return refuse(text(problem));
    if (!set(edited)) return refuse(QStringLiteral("The device cannot take this address."));
    return true;
}

void Devices::remove(quint64 id)
{
    const Device *d = m_registry.findDevice(id);
    if (!d || !d->manual) return;
    const bool dmx = d->kind == Kind::Dmx;
    for (auto it = m_values.begin(); it != m_values.end();) it = it->first.first == id ? m_values.erase(it) : std::next(it);
    forgetReceived(id);
    for (auto it = m_midiSent.begin(); it != m_midiSent.end();) it = it->first.first == id ? m_midiSent.erase(it) : std::next(it);
    m_registry.remove(id);
    if (dmx) rebuildDmx();
    emit changed();
    if (dmx) emit dmxChanged();
}

void Devices::refresh(quint64 id)
{
    if (const Device *d = m_registry.findDevice(id))
        for (const Patch &p : d->patches) refreshEndpoint(p.endpoint);
    emit changed();
}

std::vector<ParamInfo> Devices::params(quint64 id) const
{
    std::vector<ParamInfo> out;
    const Device *d = m_registry.findDevice(id);
    if (!d) return out;
    if (d->kind == Kind::OscQuery) {
        const Patch *outPatch = firstOut(*d);
        const Link *l = outPatch ? linkOf(outPatch->endpoint) : nullptr;
        if (l && l->client && l->client->tree().loaded()) collect(l->client->tree().root(), QString(), out);
        return out;
    }
    for (const Address &a : d->addresses) {
        ParamInfo p;
        p.path = text(a.path);
        p.label = p.path;
        const bool onOff = d->kind == Kind::Osc && a.type == 'T';
        const bool whole = (d->kind == Kind::Osc && (a.type == 'i' || a.type == 'h')) || (d->kind == Kind::Midi && a.message == pxs::core::midi::Kind::ProgramChange);
        p.type = whole ? ParamInfo::Type::Int : ParamInfo::Type::Float;
        const bool protocolUnits = d->kind == Kind::Dmx || d->kind == Kind::Midi;
        p.min = p.lo = protocolUnits ? 0 : a.min;
        p.max = p.hi = protocolUnits ? core::nativeMaximum(d->kind, a) : a.max;
        p.step = whole || onOff ? 1 : 0.01;
        p.animatable = true;
        out.push_back(p);
    }
    return out;
}

bool Devices::value(quint64 id, const QString &path, double *v) const
{
    const Device *d = m_registry.findDevice(id);
    if (!d || !v) return false;
    if (const auto it = m_received.find({id, path}); it != m_received.end()) {
        *v = it->second;
        return true;
    }
    if (d->kind == Kind::OscQuery) {
        const Patch *outPatch = firstOut(*d);
        const Link *l = outPatch ? linkOf(outPatch->endpoint) : nullptr;
        if (l && l->client) {
            if (const RemoteNode *n = l->client->tree().find(path); n && !n->value.isEmpty()) {
                const QJsonValue x = n->value.first();
                *v = x.isBool() ? (x.toBool() ? 1 : 0) : x.toDouble();
                return true;
            }
        }
    }
    if (d->kind == Kind::Dmx) {
        const auto it = m_values.find({id, path});
        if (it != m_values.end()) {
            *v = it->second;
            return true;
        }
    } else if (const auto last = m_registry.last(id, utf8(path))) {
        *v = *last;
        return true;
    }
    if (const Address *a = d->address(utf8(path))) {
        *v = d->kind == Kind::Osc ? a->min : 0;
        return true;
    }
    return false;
}

std::optional<int> Devices::dmxLevel(quint64 id, const QString &path) const
{
    const Device *device = m_registry.findDevice(id);
    const Patch *out = device ? firstOut(*device) : nullptr;
    if (!out || device->kind != Kind::Dmx) return std::nullopt;
    const Address *address = device->address(utf8(path));
    if (!address) return std::nullopt;
    const Patch &patch = *out;
    const auto [channel, width] = core::dmxChannels(*device, patch, *address);
    const auto universe = m_dmx.find({outputOf(patch.endpoint), patch.universe});
    if (!channel || universe == m_dmx.end() || int(universe->second.size()) < channel - 1 + width) return std::nullopt;
    const auto coarse = static_cast<unsigned char>(universe->second.at(channel - 1));
    return width == 2 ? (int(coarse) << 8) | static_cast<unsigned char>(universe->second.at(channel)) : int(coarse);
}

pxs::core::midi::Bytes Devices::midiOutput(quint64 id, const QString &path) const
{
    const auto message = m_midiSent.find({id, utf8(path)});
    return message == m_midiSent.end() ? pxs::core::midi::Bytes{} : message->second;
}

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

// ---- saved

QJsonObject Devices::toJson() const
{
    auto json = parsed(m_registry.toJson());
    QJsonArray devices, endpoints;
    std::set<quint64> seen;
    for (const Device *d : m_registry.devices()) {
        if (d->manual || d->kind != Kind::OscQuery || !m_referenced.count(d->id)) continue;
        devices.append(parsed(core::toJson(*d)));
        for (const Patch &p : d->patches)
            if (const Endpoint *e = endpointAt(p.endpoint); e && !e->manual && seen.insert(e->id).second)
                endpoints.append(parsed(core::toJson(*e)));
    }
    json["remembered_devices"] = devices;
    json["remembered_endpoints"] = endpoints;
    QJsonArray outputs;
    for (const pxs::dmx::Output &o : m_outputs) outputs.append(o.toJson());
    json["dmx_outputs"] = outputs;
    if (m_appMidiMade) json["application_midi"] = true; // made once: kept as the show left them
    return json;
}

bool Devices::fromJson(const QJsonObject &json)
{
    if (!m_registry.fromJson(QJsonDocument(json).toJson(QJsonDocument::Compact).toStdString())) return false;
    // The links follow the things: the ids of the ones found on the network may have changed
    m_links.clear();
    m_midiReceivers.clear();
    m_oscReceivers.clear();
    m_dmxReceivers.clear();
    m_dmxReceiverOf.clear();
    m_dmxMulticastInputs.clear();
    m_received.clear();
    m_midi.clear();
    m_virtualIn.clear();
    m_values.clear();
    m_midiSent.clear();
    for (const auto &entry : json.value("remembered_endpoints").toArray()) {
        auto endpoint = core::endpointFromJson(QJsonDocument(entry.toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!endpoint || endpoint->kind != Kind::OscQuery || endpoint->name.empty()) continue;
        endpoint->manual = false;
        endpoint->id = 0; // the registry restores its id by the discovery name
        m_registry.put(std::move(*endpoint));
    }
    for (const auto &entry : json.value("remembered_devices").toArray()) {
        auto device = core::fromJson(QJsonDocument(entry.toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!device || device->kind != Kind::OscQuery || device->name.empty() || announced(text(device->name))) continue;
        device->manual = false;
        device->id = 0;
        m_registry.put(std::move(*device));
    }
    std::vector<pxs::dmx::Output> outputs;
    for (const auto &entry : json.value("dmx_outputs").toArray()) outputs.push_back(pxs::dmx::Output::fromJson(entry.toObject()));
    setDmxOutputs(outputs);
    m_appMidiMade = json.value("application_midi").toBool();
    ensureApplicationMidi(); // a show that never had them gets them
    for (const Endpoint *e : endpointList()) connectEndpoint(e->id);
    rebuildDmx();
    emit changed();
    emit dmxChanged();
    return true;
}

// ---- undo

Devices::State Devices::state() const
{
    State s;
    for (const Device *d : m_registry.devices())
        if (d->manual) s.devices[d->id] = *d;
    for (const Endpoint *e : m_registry.endpoints())
        if (e->manual) s.endpoints[e->id] = *e;
    return s;
}

void Devices::restore(const State &state)
{
    const State now = this->state();
    if (now == state) return;
    // The endpoints first: the devices' patches name them
    for (const auto &[id, e] : now.endpoints)
        if (!state.endpoints.count(id)) {
            m_links.erase(id);
            m_registry.remove(id);
        }
    for (const auto &[id, e] : state.endpoints) {
        const auto was = now.endpoints.find(id);
        if (was != now.endpoints.end() && was->second == e) continue;
        const bool moved = was == now.endpoints.end() || e.host != was->second.host || e.port != was->second.port ||
                           e.midiPort != was->second.midiPort || e.audioDevice != was->second.audioDevice || e.name != was->second.name;
        m_registry.put(e);
        if (moved) connectEndpoint(id);
    }
    for (const auto &[id, d] : now.devices)
        if (!state.devices.count(id)) {
            m_registry.remove(id);
            forgetReceived(id);
            for (auto it = m_values.begin(); it != m_values.end();) it = it->first.first == id ? m_values.erase(it) : std::next(it);
            for (auto it = m_midiSent.begin(); it != m_midiSent.end();) it = it->first.first == id ? m_midiSent.erase(it) : std::next(it);
        }
    for (const auto &[id, d] : state.devices) {
        const auto was = now.devices.find(id);
        if (was != now.devices.end() && was->second == d) continue;
        if (was == now.devices.end() || was->second.patches != d.patches || was->second.addresses != d.addresses)
            forgetReceived(id);
        m_registry.put(d);
        m_registry.forgetSent(id);
    }
    pruneMidi();
    rebuildDmx();
    emit changed();
    emit dmxChanged();
}

// ---- the application's own MIDI

quint64 Devices::setApplicationMidi(const QString &name)
{
    m_appMidi = name.trimmed();
    ensureApplicationMidi();
    emit changed();
    return applicationMidiDevice();
}

void Devices::ensureApplicationMidi()
{
    if (m_appMidi.isEmpty() || m_appMidiMade) return;
    m_appMidiMade = true;
    Endpoint port;
    port.kind = Kind::Midi;
    port.name = utf8(m_appMidi + QStringLiteral(" Midi"));
    port.midiPort = core::kVirtualMidiPort;
    quint64 endpoint = 0;
    for (const Endpoint *e : endpointList())
        if (e->key() == port.key()) endpoint = e->id;
    if (!endpoint) {
        endpoint = m_registry.put(port);
        connectEndpoint(endpoint);
    }
    Device device = *core::defaultDevice(Kind::Midi);
    device.name = utf8(m_appMidi);
    device.patches = {Patch{endpoint, Direction::In}, Patch{endpoint, Direction::Out}};
    for (const Device *d : m_registry.devices())
        if (d->key() == device.key()) return; // already there
    m_registry.put(device);
}

quint64 Devices::applicationMidiDevice() const
{
    if (m_appMidi.isEmpty()) return 0;
    Device probe;
    probe.kind = Kind::Midi;
    probe.name = utf8(m_appMidi);
    for (const Device *d : m_registry.devices())
        if (d->key() == probe.key()) return d->id;
    return 0;
}

void Devices::pruneMidi()
{
    std::set<QString> used;
    for (const Endpoint *e : endpointList())
        if (e->kind == Kind::Midi) used.insert(midiKey(*e));
    for (auto it = m_midi.begin(); it != m_midi.end();) it = used.count(it->first) ? std::next(it) : m_midi.erase(it);
    for (auto it = m_virtualIn.begin(); it != m_virtualIn.end();) it = used.count(it->first) ? std::next(it) : m_virtualIn.erase(it);
}

} // namespace pxs::devices
