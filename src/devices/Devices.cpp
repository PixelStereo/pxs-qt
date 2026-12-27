// Devices: the registry of devices, what they are patched to, and their parameters and values.
#include "DevicesInternal.h"
#include "Transports.h"
#include "Receivers.h"
#include "SendState.h"

#include <algorithm>
#include <utility>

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
    return universeProblem(d);
}

// Universe 0 is Art-Net's, 40000 is sACN's: on an output of the other protocol nothing would ever leave
QString Devices::universeProblem(const Device &d) const
{
    if (d.kind != Kind::Dmx) return {};
    for (const Patch &p : d.patches)
        for (const auto &o : m_board.outputs())
            if (dmxEndpointOf(o.id) == p.endpoint && !o.wireUniverse(p.universe))
                return (o.sacn() ? QStringLiteral("sACN has universes 1 to 63999, not %1") : QStringLiteral("Art-Net has universes 0 to 32767, not %1"))
                    .arg(p.universe);
    return {};
}

bool Devices::online(quint64 id) const
{
    const Device *d = m_registry.findDevice(id);
    if (!d) return false;
    if (d->kind == Kind::Dmx) {
        if (d->patches.empty()) return false;
        if (!d->validate().empty() || !universeProblem(*d).isEmpty()) return false;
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
        const Link *l = m_transports->linkOf(out->endpoint);
        if (l && !l->error.isEmpty()) return l->error;
        if (const QString problem = universeProblem(*d); !problem.isEmpty()) return problem;
        return text(d->validate()).isEmpty() ? endpointStatus(out->endpoint) : text(d->validate());
    }
    if (d->kind == Kind::Timecode) return QStringLiteral("Sends timecode");
    if (d->kind == Kind::Dmx) {
        const Patch &p = *out;
        const int footprint = std::max(1, d->footprint());
        return QStringLiteral("Universe %1, channels %2–%3").arg(p.universe).arg(p.start).arg(p.start + footprint - 1);
    }
    const auto n = d->kind == Kind::OscQuery ? parameterSnapshot(id)->size() : d->addresses.size();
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
    e.name = utf8(hostPort(host.trimmed(), httpPort));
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
    if (!was || !was->manual || was->kind != device.kind) return false;
    // One whose output has changed its protocol is still renamed
    if (const QString why = patchProblem(device); !why.isEmpty() && (device.patches != was->patches || why != universeProblem(device))) return false;
    Device d = device;
    d.manual = true;
    if (d.kind != Kind::OscQuery) d.name = utf8(uniqueName(d));
    const bool patchesChanged = d.patches != was->patches || d.addresses != was->addresses;
    m_registry.put(d);
    if (patchesChanged) m_receivers->forget(d.id);
    if (d.kind == Kind::Dmx) rebuildDmx(); // what it took of its universes is let go and taken again
    else if (patchesChanged) m_memory->forget(m_registry, d.id);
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
    // An OSCQuery device is its server: the connection goes with it. A port stays, for the other devices
    const auto servers = d->kind == Kind::OscQuery ? d->patches : std::vector<Patch>();
    m_receivers->forget(id);
    m_memory->forget(m_registry, id);
    m_registry.remove(id);
    for (const Patch &p : servers) {
        const auto left = m_registry.devices();
        if (std::none_of(left.begin(), left.end(), [&p](const Device *other) { return patchedOn(*other, p.endpoint); })) removeEndpoint(p.endpoint);
    }
    if (dmx) rebuildDmx();
    emit changed();
}

void Devices::refresh(quint64 id)
{
    const Device *d = m_registry.findDevice(id);
    const auto patches = d ? d->patches : std::vector<Patch>(); // each one tells changed(), and who hears it may edit the device
    for (const Patch &p : patches) refreshEndpoint(p.endpoint);
    emit changed();
}

std::shared_ptr<Client> Devices::queryClient(quint64 endpoint) const
{
    const auto *link = m_transports->linkOf(endpoint);
    return link ? link->client : nullptr;
}

std::shared_ptr<const std::vector<ParamInfo>> Devices::parameterSnapshot(quint64 id) const
{
    const auto *device = find(id);
    const auto *patch = device && device->kind == Kind::OscQuery ? firstOut(*device) : nullptr;
    const auto *link = patch ? m_transports->linkOf(patch->endpoint) : nullptr;
    if (!device || device->kind != Kind::OscQuery) return std::make_shared<const std::vector<ParamInfo>>(params(id));
    if (!link || !link->client || !link->client->tree().loaded()) return std::make_shared<const std::vector<ParamInfo>>();
    if (!link->parameters) {
        auto result = std::make_shared<std::vector<ParamInfo>>();
        collect(link->client->tree().root(), {}, *result);
        link->parameters = result;
    }
    return link->parameters;
}

std::vector<ParamInfo> Devices::params(quint64 id) const
{
    std::vector<ParamInfo> out;
    const Device *d = m_registry.findDevice(id);
    if (!d) return out;
    if (d->kind == Kind::OscQuery) return *parameterSnapshot(id);
    for (const Address &a : d->addresses) {
        ParamInfo p;
        p.path = a.path;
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
    if (const double *in = m_receivers->value(id, path)) {
        *v = *in;
        return true;
    }
    if (d->kind == Kind::OscQuery) {
        const Patch *outPatch = firstOut(*d);
        const Link *l = outPatch ? m_transports->linkOf(outPatch->endpoint) : nullptr;
        if (l && l->client) {
            if (const RemoteNode *n = l->client->tree().find(utf8(path)); n && !n->value.empty()) {
                *v = n->value.front().number().value_or(0.0);
                return true;
            }
        }
    }
    if (d->kind == Kind::Dmx) {
        if (const auto level = m_board.value(id, utf8(path))) {
            *v = *level;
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

void Devices::readValues(const std::vector<Parameter> &wanted, std::function<void(const std::set<Parameter> &)> done)
{
    struct Asked {
        std::shared_ptr<Client> client;
        QStringList paths;
    };
    std::map<quint64, Asked> devices;
    std::set<Parameter> unreachable;
    for (const Parameter &p : wanted) {
        const Device *d = m_registry.findDevice(p.first);
        if (!d || d->kind != Kind::OscQuery) continue;
        const Patch *out = firstOut(*d);
        const auto client = out ? queryClient(out->endpoint) : nullptr;
        if (!client) unreachable.insert(p);
        else {
            auto &asked = devices[p.first];
            asked.client = client;
            asked.paths.append(p.second);
        }
    }
    struct Answers {
        std::set<Parameter> missing;
        std::map<quint64, QStringList> waiting;
        std::function<void(const std::set<Parameter> &)> done;
    };
    if (devices.empty()) return done(unreachable);
    const auto answers = std::make_shared<Answers>(Answers{std::move(unreachable), {}, std::move(done)});
    for (const auto &[id, asked] : devices) answers->waiting.emplace(id, asked.paths);
    // A device removed meanwhile takes its connection with it, and its answer
    QTimer::singleShot(3000, this, [answers] {
        if (answers->waiting.empty()) return;
        for (const auto &[device, paths] : std::exchange(answers->waiting, {}))
            for (const auto &path : paths) answers->missing.insert({device, path});
        answers->done(answers->missing);
    });
    for (const auto &[id, asked] : devices)
        asked.client->readValues(asked.paths, [answers, device = id](const QSet<QString> &missing) {
            if (!answers->waiting.erase(device)) return; // too late
            for (const auto &path : missing) answers->missing.insert({device, path});
            if (answers->waiting.empty()) answers->done(answers->missing);
        });
}

std::optional<int> Devices::dmxLevel(quint64 id, const QString &path) const { return m_board.level(m_registry, id, utf8(path)); }

pxs::core::midi::Bytes Devices::midiOutput(quint64 id, const QString &path) const
{
    const auto message = m_memory->midi.find({id, utf8(path)});
    return message == m_memory->midi.end() ? pxs::core::midi::Bytes{} : message->second;
}


} // namespace pxs::devices
