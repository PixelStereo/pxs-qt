#include <pxs/devicemanager/Ports.h>

#include <pxs/Midi.h>
#include <pxs/core/device/patching.h>

#include <QObject>
#include <algorithm>
#include <set>

namespace pxs::devicemanager::ports {

Endpoint osc(const QString &host, int port) { return core::patching::osc(ss(host), port); }
Endpoint oscListen(int port) { return core::patching::oscListen(port); }
Endpoint midi(const QString &portName) { return core::patching::midi(ss(portName)); }
Endpoint virtualMidi(const QString &name) { return core::patching::virtualMidi(ss(name)); }
Endpoint audio(const QString &device) { return core::patching::audio(ss(device)); }

QString label(const Endpoint &e)
{
    switch (e.kind) {
    case Kind::Osc:
        if (e.host == "0.0.0.0") return QObject::tr("UDP port %1").arg(e.port);
        [[fallthrough]];
    case Kind::OscQuery: return QStringLiteral("%1:%2").arg(qs(e.host)).arg(e.port);
    case Kind::Midi:
        if (e.isVirtual()) return QObject::tr("%1 (virtual port)").arg(qs(e.name));
        return e.midiPort.empty() ? QObject::tr("First MIDI port of the machine") : qs(e.midiPort);
    case Kind::Audio:
        return e.audioDevice.empty() || e.audioDevice == "@default" ? QObject::tr("System default") : qs(e.audioDevice);
    default: return qs(e.name);
    }
}

bool missing(const dev::Devices &devices, const Endpoint &e)
{
    if (e.kind == Kind::Midi) {
        if (e.isVirtual() || e.midiPort.empty()) return false;
        const QString port = qs(e.midiPort);
        const auto has = [&](const std::vector<std::string> &names) {
            return std::find(names.begin(), names.end(), e.midiPort) != names.end();
        };
        return !has(pxs::midi::inputNames()) && !has(pxs::midi::outputNames());
    }
    if (e.kind == Kind::Audio) {
        if (e.audioDevice.empty() || e.audioDevice == "@default") return false;
        const QString name = qs(e.audioDevice);
        const QStringList known = devices.audioDeviceNames(true) + devices.audioDeviceNames(false);
        return !known.isEmpty() && !known.contains(name); // an application that lists none cannot tell
    }
    return false; // a network address says it in its state: it cannot be known from a list
}

QString describe(const dev::Devices &devices, const Endpoint &e)
{
    return missing(devices, e) ? QObject::tr("%1 (not here)").arg(label(e)) : label(e);
}

quint64 find(const dev::Devices &devices, const Endpoint &like) { return core::patching::find(devices.store(), like); }

quint64 obtain(dev::Devices &devices, const Endpoint &like) { return core::patching::obtain(devices.store(), like); }

std::vector<const Device *> users(const dev::Devices &devices, quint64 endpoint) { return core::patching::users(devices.store(), endpoint); }

void prune(dev::Devices &devices, quint64 endpoint) { core::patching::prune(devices.store(), endpoint); }

bool connect(dev::Devices &devices, quint64 device, const Endpoint &to, Direction direction, int channel)
{
    return core::patching::connect(devices.store(), device, to, direction, channel);
}

bool relink(dev::Devices &devices, quint64 device, const Patch &from, const Endpoint &to)
{
    return core::patching::relink(devices.store(), device, from, to);
}

bool disconnect(dev::Devices &devices, quint64 device, const Patch &patch) { return core::patching::disconnect(devices.store(), device, patch); }

void moveAll(dev::Devices &devices, quint64 from, quint64 to, std::optional<Direction> only, quint64 except)
{
    core::patching::moveAll(devices.store(), from, to, only, except);
}

void removeDevice(dev::Devices &devices, quint64 device) { core::patching::removeDevice(devices.store(), device); }

quint64 retargetAudio(dev::Devices &devices, quint64 endpoint, const QString &device)
{
    return core::patching::retargetAudio(devices.store(), endpoint, ss(device));
}

int freeOscPort(const dev::Devices &devices, Direction direction) { return core::patching::freeOscPort(devices.store(), direction); }

QString freeMidiPort(const dev::Devices &devices, Direction direction)
{
    const std::vector<std::string> names = direction == Direction::In ? pxs::midi::inputNames() : pxs::midi::outputNames();
    return qs(core::patching::freeMidiPort(devices.store(), names));
}

} // namespace pxs::devicemanager::ports
