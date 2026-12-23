// Devices: what comes in: the receivers of OSC, MIDI and DMX
#include "Receivers.h"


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

namespace pxs::devices {

void Receivers::clear()
{
    m_midiReceivers.clear();
    m_oscReceivers.clear();
    m_dmxReceivers.clear();
    m_dmxReceiverOf.clear();
    m_dmxMulticastInputs.clear();
    m_received.clear();
}

const double *Receivers::value(quint64 device, const QString &path) const
{
    const auto it = m_received.find({device, path});
    return it == m_received.end() ? nullptr : &it->second;
}

bool Receivers::hasDmx(quint64 endpoint) const
{
    const auto source = m_dmxReceiverOf.find(endpoint);
    return source != m_dmxReceiverOf.end() && m_dmxReceivers.count(source->second) != 0;
}

void Receivers::sync()
{
    std::map<quint64, QString> midi;
    std::set<quint16> osc;
    for (const Device *d : m_host.registry.devices()) {
        for (const Patch &p : d->patches) {
            const Endpoint *e = m_host.endpoint(p.endpoint);
            if (p.direction != Direction::In || !e || e->kind != d->kind) continue;
            if (e->kind == Kind::Midi) midi.emplace(e->id, midiKey(*e));
            if (e->kind == Kind::Osc && e->port && e->port != m_host.ownOscPort()) osc.insert(e->port);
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
        const auto callback = [this, endpointId = id, lifetime = std::weak_ptr<int>(receiver->lifetime)](const uint8_t *data, size_t size) {
            pxs::core::midi::Message message;
            if (!pxs::core::midi::parse(data, size, message)) return;
            QMetaObject::invokeMethod(this, [this, endpointId, message, lifetime] {
                if (!lifetime.expired()) receiveMidi(endpointId, message);
            }, Qt::QueuedConnection);
        };
        const Endpoint *e = m_host.endpoint(id);
        if (e->isVirtual()) {
            const auto port = m_host.virtualInputs.find(key);
            if (port == m_host.virtualInputs.end() || !port->second) continue;
            receiver->port = port->second;
        } else {
            receiver->port = pxs::midi::openInput(key.toStdString(), nullptr);
        }
        if (!receiver->port) continue;
        receiver->subscription = receiver->port->listen(callback);
        m_midiReceivers.emplace(id, std::move(receiver));
    }
    syncDmx();
}

void Receivers::syncDmx()
{
    std::map<DmxReceiverKey, QSet<int>> desired;
    m_dmxReceiverOf.clear();
    m_dmxMulticastInputs.clear();
    for (const auto &output : m_host.dmxOutputs()) {
        const quint64 endpoint = Devices::dmxEndpointOf(output.id);
        const bool sacn = output.protocol == pxs::dmx::Protocol::Sacn;
        QSet<int> universes;
        bool timecode = false; // Art-Net carries it on the port of its levels
        for (const Device *d : m_host.registry.devices())
            if (d->kind == Kind::Timecode && !sacn) timecode = timecode || patchedIn(*d, endpoint);
            else if (d->kind == Kind::Dmx)
                for (const Patch &p : d->patches)
                    if (p.endpoint == endpoint && p.direction == Direction::In && p.universe >= 1 &&
                        output.wireUniverse(p.universe) <= output.highestUniverse())
                        universes.insert(output.wireUniverse(p.universe));
        if (universes.isEmpty() && !timecode) continue;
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
                return m_host.ownsDmxFrame(frame, from, sourcePort);
            });
            connect(monitor.get(), &pxs::dmx::Monitor::frameReceived, this, [this, receiverKey = key](bool, int universe) {
                receiveDmx(receiverKey, universe);
            }, Qt::QueuedConnection);
            connect(monitor.get(), &pxs::dmx::Monitor::timecodeReceived, this, [this, receiverKey = key](const pxs::core::timecode::Timecode &tc) {
                const auto readers = m_dmxReceiverOf; // who is told may edit the devices
                for (const auto &[endpoint, source] : readers)
                    if (source == receiverKey) emit timecodeReceived(endpoint, tc);
            }, Qt::QueuedConnection);
            m_dmxReceivers.emplace(key, std::move(monitor));
        }
        auto &monitor = *m_dmxReceivers.at(key);
        if (sacn) monitor.listenToUniverses(universes, nullptr);
        monitor.prune();
    }
}

bool Receivers::dmxOnline(const Patch &patch) const
{
    const auto source = m_dmxReceiverOf.find(patch.endpoint);
    if (source == m_dmxReceiverOf.end()) return false;
    const auto monitor = m_dmxReceivers.find(source->second);
    if (monitor == m_dmxReceivers.end() || !monitor->second->listening() || patch.universe < 1) return false;
    if (!std::get<0>(source->second)) return patch.universe <= 32768;
    return patch.universe <= 63999 && (!m_dmxMulticastInputs.count(patch.endpoint) || monitor->second->listensToUniverse(patch.universe));
}

void Receivers::receiveDmx(const DmxReceiverKey &key, int universe)
{
    const auto monitor = m_dmxReceivers.find(key);
    if (monitor == m_dmxReceivers.end()) return;
    const bool sacn = std::get<0>(key);
    monitor->second->prune();
    const auto levels = monitor->second->merged(sacn, universe, pxs::dmx::MergeMode::HTP, true);
    if (levels.isEmpty()) return;
    std::map<std::pair<quint64, QString>, double> updates;
    for (const Device *d : m_host.registry.devices()) {
        if (d->kind != Kind::Dmx) continue;
        for (const Patch &p : d->patches) {
            if (p.direction != Direction::In || p.universe != universe + (sacn ? 0 : 1)) continue;
            const auto source = m_dmxReceiverOf.find(p.endpoint);
            if (source == m_dmxReceiverOf.end() || source->second != key || !dmxOnline(p)) continue;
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
        if (!m_host.registry.findDevice(id)) continue;
        const auto before = m_received.find(target);
        if (before == m_received.end() || before->second != value) store(id, path, value);
    }
}

void Receivers::store(quint64 id, const QString &path, double value)
{
    m_received[{id, path}] = value;
    emit received(id, path, value);
}

void Receivers::forget(quint64 id)
{
    auto it = m_received.lower_bound({id, {}});
    while (it != m_received.end() && it->first.first == id) it = m_received.erase(it);
}

void Receivers::receiveMidi(quint64 endpoint, const pxs::core::midi::Message &message)
{
    using MidiKind = pxs::core::midi::Kind;
    const auto receiver = m_midiReceivers.find(endpoint);
    if (receiver == m_midiReceivers.end()) return;
    const int rawCc = int(std::round(message.value * 127));
    auto &controls = receiver->second->controls[size_t(message.channel - 1)];
    if (message.kind == MidiKind::ControlChange && message.number < 64)
        controls[size_t(message.number)] = rawCc;
    std::vector<std::tuple<quint64, QString, double>> updates;
    for (const Device *d : m_host.registry.devices()) {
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
        if (const Device *d = m_host.registry.findDevice(id); d && patchedIn(*d, endpoint)) store(id, path, value);
}

void Receivers::receiveOsc(QUdpSocket &socket)
{
    const auto port = socket.localPort();
    std::vector<pxs::core::osc::Message> messages;
    int budget = 32;
    while (socket.hasPendingDatagrams() && budget--) {
        const auto datagram = socket.receiveDatagram();
        const QByteArray data = datagram.data();
        if (m_host.sentFrom(quint16(datagram.senderPort())) &&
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
        for (const Device *d : m_host.registry.devices()) {
            if (d->kind != Kind::Osc || (!d->addresses.empty() && !d->address(message.address))) continue;
            if (std::any_of(d->patches.begin(), d->patches.end(), [this, port](const Patch &p) {
                const Endpoint *e = m_host.endpoint(p.endpoint);
                return p.direction == Direction::In && e && e->kind == Kind::Osc && e->port == port;
            })) targets.push_back(d->id);
        }
        const auto path = text(message.address);
        for (const auto id : targets) {
            const auto *device = m_host.registry.findDevice(id);
            if (!device) continue;
            if (device->addresses.empty() && !m_received.count({id, path})) {
                constexpr int maxOpenAddresses = 1024;
                auto it = m_received.lower_bound({id, {}});
                int count = 0;
                while (it != m_received.end() && it->first.first == id && count < maxOpenAddresses) { ++it; ++count; }
                if (count == maxOpenAddresses) continue;
            }
            store(id, path, value);
        }
    }
}

} // namespace pxs::devices
