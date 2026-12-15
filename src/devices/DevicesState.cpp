// Devices: what is kept of them: JSON, the state to undo to, and the MIDI port of the application.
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

namespace pxs::devices {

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
    m_written.clear();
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
            for (auto it = m_written.begin(); it != m_written.end();) it = it->first.first == id ? m_written.erase(it) : std::next(it);
            forgetOutputState(id);
        }
    for (const auto &[id, d] : state.devices) {
        const auto was = now.devices.find(id);
        if (was != now.devices.end() && was->second == d) continue;
        if (was == now.devices.end() || was->second.patches != d.patches || was->second.addresses != d.addresses)
            forgetReceived(id);
        m_registry.put(d);
        forgetOutputState(id);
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
