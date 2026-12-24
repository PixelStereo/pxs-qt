// Devices: what goes out: the DMX outputs, the sends of values and events.
#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/DmxNet.h>
#include <pxs/Midi.h>
#include <pxs/core/dmx/frame.h>
#include <pxs/core/tree/osc_bridge.h>

#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <type_traits>
#include "DevicesInternal.h"
#include "Transports.h"
#include "SendState.h"

namespace pxs::devices {

pxs::dmx::Universes Devices::dmxUniverses() const { return m_board.universes(); }

const std::vector<pxs::dmx::Output> &Devices::dmxOutputs() const { return m_board.outputs(); }

void Devices::setDmxOutputs(const std::vector<pxs::dmx::Output> &outputs)
{
    m_board.setOutputs(outputs, m_registry);
    rebuildDmx();
    emit outputsChanged();
    emit changed();
}

void Devices::rebuildDmx()
{
    m_board.configure(m_registry);
    sayDmx();
}

// The values sent in one turn of the event loop make one rebuild and one signal: a rebuild goes through every circuit, so one for each
// value sent made a frame cost the square of the circuits
void Devices::rebuildDmxLater()
{
    if (m_dmxQueued) return;
    m_dmxQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_dmxQueued = false;
            sayDmx();
        },
        Qt::QueuedConnection);
}

quint64 Devices::nextDmxOutputId() const { return m_board.nextOutputId(m_registry); }

void Devices::sayDmx()
{
    if (m_board.takeChanged()) emit dmxChanged();
}

bool Devices::send(quint64 id, const QString &path, double value, bool always)
{
    const Device *d = m_registry.findDevice(id);
    if (!d || !std::isfinite(value)) return false;
    const std::string p = utf8(path);
    if (d->kind == Kind::Dmx) {
        if (!m_board.send(id, p, value)) return false;
        rebuildDmxLater();
        return true;
    }
    const Address *address = d->address(p);
    // Every endpoint it is patched on that is there and not muted; the ones that are online get it
    const core::Plan plan = core::route(*m_store, m_mute, id);
    if (!plan.ok()) return false;
    std::vector<quint64> online;
    for (const core::Target &t : plan.targets)
        if (endpointOnline(t.patch.endpoint, Direction::Out)) online.push_back(t.patch.endpoint);
    if (online.empty()) return false;
    // The same as the last one sent: not again (after the route, so that a device that is muted or offline says so)
    if (const auto last = m_registry.last(id, p); !always && d->kind != Kind::Midi && last && std::abs(*last - value) < 1e-9) return true;
    bool done = false;
    if (d->kind == Kind::Midi) {
        if (!address) return false;
        const auto message = core::midiBytes(*address, value);
        auto &last = m_memory->midi[{id, p}];
        if (!always && message == last) return true;
        for (const quint64 endpoint : online) {
            const Endpoint *e = endpointAt(endpoint);
            if (!e) continue;
            done = m_transports->midi.send(*e, message) || done;
        }
        last = message;
    } else {
        for (const quint64 endpoint : online) {
            const Endpoint *e = endpointAt(endpoint);
            if (d->kind == Kind::OscQuery) {
                const Link *l = m_transports->linkOf(endpoint);
                const RemoteNode *n = l && l->client ? l->client->tree().find(utf8(path)) : nullptr;
                if (!n) continue;
                const pxs::core::Value arg = n->type == "T" || n->type == "F" ? pxs::core::Value(value >= 0.5) : pxs::core::Value(value);
                done = l->client->write(path, {arg}) || done;
            } else if (d->kind == Kind::Osc) {
                if (!address || !e) return false;
                done = m_transports->sendOsc(endpoint, e->port, core::oscMessage(*address, value)) || done;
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
    if (!m_transports->sendOsc(endpoint, e->port, core::oscMessage(utf8(path), type, value))) return false;
    ++m_sent;
    return true;
}

bool Devices::sendMidi(quint64 endpoint, const std::vector<pxs::core::midi::Bytes> &messages)
{
    const Endpoint *e = endpointAt(endpoint);
    if (!e || e->kind != Kind::Midi || m_mute.muted(Kind::Midi) || !endpointOnline(endpoint, Direction::Out)) return false;
    for (const auto &message : messages) m_transports->midi.send(*e, message);
    ++m_sent;
    return true;
}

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
            const Link *l = m_transports->linkOf(endpoint);
            if (!l || !l->client) continue;
            done = l->client->write(path, args) || done;
        } else {
            const Endpoint *e = endpointAt(endpoint);
            if (!e) continue;
            done = m_transports->sendOsc(endpoint, e->port, pxs::core::tree::toOscMessage(utf8(path), args)) || done;
        }
    }
    if (done) ++m_sent;
    return done;
}


} // namespace pxs::devices
