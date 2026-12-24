#include <pxs/devicemanager/Router.h>

#include <pxs/Midi.h>

namespace pxs::devicemanager {

Router::Router(dev::Devices &devices, QObject *parent) : QObject(parent), m_devices(devices)
{
    connect(&m_devices, &dev::Devices::changed, this, [this] { prune(); });
    connect(&m_devices, &dev::Devices::muteChanged, this, &Router::muteChanged);
}

Router::~Router() = default;

void Router::setMuted(Kind kind, bool on)
{
    if (muted(kind) == on) return;
    if (kind == Kind::Midi && on) {
        // A note started is ended first: nothing would release it afterwards
        for (const auto &note : m_sounding.releaseAll()) {
            const auto port = m_ports.find(note.port);
            if (port != m_ports.end() && m_devices.sendMidi(port->second, {note.bytes}) && sentMidi) sentMidi(qs(note.port), note.bytes);
        }
    }
    m_devices.setMuted(kind, on); // tells everyone, through muteChanged
}

namespace {
QString refusal(pxs::core::device::Refusal why, const QString &kindName, const QString &device)
{
    using pxs::core::device::Refusal;
    switch (why) {
    case Refusal::Muted: return QObject::tr("%1 is muted").arg(kindName);
    case Refusal::SendsToNothing: return QObject::tr("%1 sends to nothing").arg(device);
    default: return QObject::tr("The device is gone");
    }
}
} // namespace

Router::Result Router::sendOsc(quint64 device, const QString &path, double value)
{
    Result r;
    const Device *d = m_devices.find(device);
    if (!d || d->kind != Kind::Osc) return {0, tr("The device is gone")};
    const auto plan = pxs::core::device::route(m_devices.store(), m_devices.mute(), device);
    if (!plan.ok()) return {0, refusal(plan.refusal, QStringLiteral("OSC"), qs(d->name))};
    for (const auto &target : plan.targets) {
        // Devices resolves names without blocking: a host not found yet, or not at all, is said and not waited for
        if (m_devices.sendTo(target.patch.endpoint, path, 'f', value)) {
            ++r.sent;
            if (sentOsc) sentOsc(target.endpoint, path, value);
        } else {
            r.problem = QStringLiteral("%1: %2").arg(ports::label(target.endpoint), m_devices.endpointStatus(target.patch.endpoint));
        }
    }
    return r;
}

QString Router::portName(const Endpoint &port)
{
    if (port.isVirtual()) return qs(pxs::core::device::virtualPortName(port, Direction::Out));
    if (!port.midiPort.empty()) return qs(port.midiPort);
    const auto names = pxs::midi::outputNames(); // the first one
    return names.empty() ? tr("No MIDI output on this machine") : qs(names.front());
}

Router::Result Router::sendMidi(quint64 device, const std::vector<std::vector<uint8_t>> &messages)
{
    Result r;
    const Device *d = m_devices.find(device);
    if (!d || d->kind != Kind::Midi) return {0, tr("The device is gone")};
    const auto plan = pxs::core::device::route(m_devices.store(), m_devices.mute(), device);
    if (!plan.ok()) return {0, refusal(plan.refusal, QStringLiteral("MIDI"), qs(d->name))};
    for (const auto &target : plan.targets) {
        const QString name = portName(target.endpoint);
        if (!m_devices.sendMidi(target.patch.endpoint, messages)) {
            r.problem = QStringLiteral("%1: %2").arg(name, m_devices.endpointStatus(target.patch.endpoint));
            continue;
        }
        ++r.sent;
        m_ports[ss(name)] = target.patch.endpoint;
        for (const auto &bytes : messages) {
            m_sounding.sent(ss(name), bytes);
            if (sentMidi) sentMidi(name, bytes);
        }
    }
    return r;
}

void Router::prune()
{
    for (auto it = m_ports.begin(); it != m_ports.end();) {
        if (const Endpoint *e = m_devices.endpoint(it->second); e && m_devices.endpointOnline(it->second, Direction::Out) && ss(portName(*e)) == it->first) {
            ++it;
            continue;
        }
        m_sounding.forget(it->first);
        it = m_ports.erase(it);
    }
}

} // namespace pxs::devicemanager
