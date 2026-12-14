#include <pxs/devicemanager/Router.h>

#include <pxs/Midi.h>

#include <QSet>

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
        // A note started is ended before its port is let go: nothing would release it afterwards
        for (const auto &note : m_sounding.releaseAll()) {
            if (const auto out = m_outputs.value(qs(note.port))) out->send(note.bytes);
            if (sentMidi) sentMidi(qs(note.port), note.bytes);
        }
        m_outputs.clear();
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

std::shared_ptr<pxs::midi::Output> Router::output(const Endpoint &port, QString *name, QString *error)
{
    const bool isVirtual = port.isVirtual();
    QString wanted = isVirtual ? qs(pxs::core::device::virtualPortName(port, Direction::Out)) : qs(port.midiPort);
    if (wanted.isEmpty()) {
        const auto names = pxs::midi::outputNames();
        if (!names.empty()) wanted = qs(names.front());
    }
    if (name) *name = wanted;
    if (wanted.isEmpty()) {
        if (error) *error = tr("No MIDI output on this machine");
        return {};
    }
    if (auto held = m_outputs.value(wanted)) return held; // asked for once: opening takes the lock of the ports
    std::shared_ptr<pxs::midi::Output> out;
    std::string why;
    if (isVirtual) {
        out = pxs::midi::virtualOutput(wanted.toStdString(), &why);
    } else {
        auto opened = std::make_shared<pxs::midi::Output>();
        if (opened->open(wanted.toStdString(), &why)) out = std::move(opened);
    }
    if (!out && error) *error = qs(why);
    if (out) m_outputs.insert(wanted, out);
    return out;
}

Router::Result Router::sendMidiTo(const Endpoint &port, const std::vector<std::vector<uint8_t>> &messages)
{
    if (muted(Kind::Midi) || muted(port.kind)) return {0, tr("MIDI is muted")};
    const Endpoint copy = port; // opening a port may run the event loop, and the endpoint may go meanwhile
    QString name, error;
    const auto out = output(copy, &name, &error);
    if (!out) return {0, error.isEmpty() ? tr("%1 cannot be opened").arg(name) : error};
    for (const auto &bytes : messages) {
        out->send(bytes);
        m_sounding.sent(ss(name), bytes);
        if (sentMidi) sentMidi(name, bytes);
    }
    return {1, QString()};
}

Router::Result Router::sendMidi(quint64 device, const std::vector<std::vector<uint8_t>> &messages)
{
    Result r;
    const Device *d = m_devices.find(device);
    if (!d || d->kind != Kind::Midi) return {0, tr("The device is gone")};
    const auto plan = pxs::core::device::route(m_devices.store(), m_devices.mute(), device);
    if (!plan.ok()) return {0, refusal(plan.refusal, QStringLiteral("MIDI"), qs(d->name))};
    for (const auto &target : plan.targets) {
        const Result one = sendMidiTo(target.endpoint, messages);
        r.sent += one.sent;
        if (!one.problem.isEmpty()) r.problem = one.problem;
    }
    return r;
}

// Kept: the application's own ports that are still patched, and those of the machine that are patched and there. One pulled out is let go,
// so that it is opened again once it is back: the handle held would send nowhere
void Router::prune()
{
    if (m_outputs.isEmpty()) return;
    QSet<QString> own, machine;
    const QStringList present = pxs::midi::qtNames(pxs::midi::outputNames());
    for (const Endpoint *e : m_devices.endpoints()) {
        if (e->kind != Kind::Midi) continue;
        if (e->isVirtual()) own.insert(qs(pxs::core::device::virtualPortName(*e, Direction::Out)));
        else machine.insert(e->midiPort.empty() ? present.value(0) : qs(e->midiPort));
    }
    for (auto it = m_outputs.begin(); it != m_outputs.end();) {
        if (own.contains(it.key()) || (machine.contains(it.key()) && present.contains(it.key()))) {
            ++it;
            continue;
        }
        m_sounding.forget(ss(it.key()));
        it = m_outputs.erase(it);
    }
}

} // namespace pxs::devicemanager
