// Devices: what comes in: the receivers of OSC, MIDI and DMX, and the routing of pxs-core over the devices.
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
#include "DmxBoard.h"

namespace pxs::devices {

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

Devices::Devices(pxs::core::net::Loop &loop, const QString &selfName, quint16 selfPort, QObject *parent)
    : QObject(parent), m_loop(loop), m_selfName(selfName), m_selfPort(selfPort), m_store(std::make_unique<DevicesStore>(*this))
{
    m_board = std::make_unique<DmxBoard>();
    m_udp.bind(QHostAddress::AnyIPv4, 0);
    m_udp6.bind(QHostAddress::AnyIPv6, 0);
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
            receiver->port = pxs::midi::openInput(key.toStdString(), nullptr);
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
    for (const auto &output : m_board->outputs()) {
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
        if ((datagram.senderPort() == m_udp.localPort() || datagram.senderPort() == m_udp6.localPort()) &&
            (datagram.senderAddress().isLoopback() || QNetworkInterface::allAddresses().contains(datagram.senderAddress())))
            continue;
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


} // namespace pxs::devices
