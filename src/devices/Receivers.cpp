// Devices: what comes in: the receivers of OSC, MIDI and DMX
#include "Receivers.h"

#include <pxs/DmxNet.h>
#include <pxs/Midi.h>
#include <pxs/core/dmx/frame.h>

#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <tuple>

namespace pxs::devices {

Receivers::Receivers(Host host) : m_host(std::move(host))
{
    m_inputs.received = [this](std::uint64_t device, const std::string &path, double value) { emit received(device, text(path), value); };
}

void Receivers::closeMidi(quint64 endpoint)
{
    m_midiReceivers.erase(endpoint);
    m_inputs.portClosed(endpoint);
}

bool Receivers::lookAgain()
{
    // A port of the machine is known by its name: the application's own are not in the list
    const auto hardware = [](const auto &entry) { return !pxs::midi::isOwnPort(entry.second->port->name()); };
    std::vector<quint64> gone;
    if (std::any_of(m_midiReceivers.begin(), m_midiReceivers.end(), hardware)) {
        const auto names = pxs::midi::inputNames();
        for (const auto &entry : m_midiReceivers)
            if (hardware(entry) && std::find(names.begin(), names.end(), entry.second->port->name()) == names.end()) gone.push_back(entry.first);
    }
    for (const quint64 endpoint : gone) closeMidi(endpoint);
    const auto dmx = m_dmxReceiverOf;
    const auto count = [this] { return m_midiReceivers.size() + m_oscReceivers.size() + m_dmxReceivers.size(); };
    const auto before = count();
    sync();
    return !gone.empty() || before != count() || dmx != m_dmxReceiverOf;
}

void Receivers::clear()
{
    m_midiReceivers.clear();
    m_oscReceivers.clear();
    m_dmxReceivers.clear();
    m_dmxReceiverOf.clear();
    m_dmxMulticastInputs.clear();
    m_inputs.clear();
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
        OscSocket socket(new QUdpSocket(this)); // a child too, for one that is to be deleted later when this goes
        if (!socket->bind(QHostAddress::Any, port, QUdpSocket::DontShareAddress)) continue;
        connect(socket.get(), &QUdpSocket::readyRead, this, [this, port] {
            if (const auto it = m_oscReceivers.find(port); it != m_oscReceivers.end()) receiveOsc(*it->second);
        });
        m_oscReceivers.emplace(port, std::move(socket));
    }

    for (auto it = m_midiReceivers.begin(); it != m_midiReceivers.end();) {
        const auto desired = midi.find(it->first);
        if (desired != midi.end() && desired->second == it->second->key) ++it;
        else {
            m_inputs.portClosed(it->first);
            it = m_midiReceivers.erase(it);
        }
    }
    for (const auto &[id, key] : midi) {
        if (m_midiReceivers.count(id)) continue;
        auto receiver = std::make_unique<MidiReceiver>();
        receiver->key = key;
        const auto callback = [this, endpointId = id, lifetime = std::weak_ptr<int>(receiver->lifetime)](const uint8_t *data, size_t size) {
            pxs::core::midi::Message message;
            if (!pxs::core::midi::parse(data, size, message)) return;
            QMetaObject::invokeMethod(this, [this, endpointId, message, lifetime] {
                if (!lifetime.expired()) m_inputs.receiveMidi(endpointId, message);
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
    // Application numbering: sACN's universes from 1, Art-Net's from 0
    m_inputs.receiveDmx(universe + (sacn ? 0 : 1), reinterpret_cast<const std::uint8_t *>(levels.constData()), std::size_t(levels.size()),
                        [this, &key](const Patch &p) {
                            const auto source = m_dmxReceiverOf.find(p.endpoint);
                            return source != m_dmxReceiverOf.end() && source->second == key && dmxOnline(p);
                        });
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
    for (const auto &message : messages) m_inputs.receiveOsc(port, message);
}

} // namespace pxs::devices
