// Devices: the registry of devices, what they are patched to, and their parameters and values.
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


} // namespace pxs::devices
