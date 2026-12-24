#pragma once
// What Devices' endpoints are reached through: a link for each endpoint (its OSCQuery client, its resolved address, why it cannot
// carry values), the sockets OSC is sent from and the MIDI ports that are open. Devices connects them; this holds them
#include "DevicesInternal.h"

#include <pxs/core/net/udp.h>

namespace pxs::devices {

struct Link {
    std::shared_ptr<Client> client;
    mutable std::shared_ptr<const std::vector<ParamInfo>> parameters;
    ~Link() { if (client) client->close(); }
    std::optional<pxs::core::net::Address> address; // OSC: resolved
    bool looking = false;           // OSC: the host's address is asked for
    bool ready = false;             // OSCQuery: its namespace is read
    QString error;                  // why it cannot carry values
};

class Transports
{
public:
    explicit Transports(pxs::core::net::Loop &loop) : m_udp(loop) { m_udp.open({.broadcast = true}); }

    Link &link(quint64 endpoint) // made if there is none
    {
        auto &l = m_links[endpoint];
        if (!l) l = std::make_unique<Link>();
        return *l;
    }
    const Link *linkOf(quint64 endpoint) const
    {
        const auto it = m_links.find(endpoint);
        return it == m_links.end() ? nullptr : it->second.get();
    }
    void drop(quint64 endpoint) { m_links.erase(endpoint); }

    // To an endpoint whose host is resolved. False: it is not, or the system did not take the message
    bool sendOsc(quint64 endpoint, quint16 port, const pxs::core::osc::Message &message)
    {
        const Link *l = linkOf(endpoint);
        if (!l || !l->address) return false;
        auto to = *l->address;
        to.port = port;
        return m_udp.send(pxs::core::osc::encode(message), to);
    }
    bool sends(quint16 port) const { return m_udp.isOpen() && port == m_udp.local().port; }

    std::map<QString, std::shared_ptr<pxs::midi::Output>> midi;           // by midiKey
    std::map<QString, std::shared_ptr<pxs::midi::SharedInput>> virtualIn; // the virtual endpoints' inputs, by midiKey

    void closeMidi(const QString &key)
    {
        midi.erase(key);
        virtualIn.erase(key);
    }
    // The ports no endpoint uses are closed (a virtual one is gone for others)
    void keepMidi(const std::set<QString> &used)
    {
        for (auto it = midi.begin(); it != midi.end();) it = used.count(it->first) ? std::next(it) : midi.erase(it);
        for (auto it = virtualIn.begin(); it != virtualIn.end();) it = used.count(it->first) ? std::next(it) : virtualIn.erase(it);
    }
    void clear()
    {
        m_links.clear();
        midi.clear();
        virtualIn.clear();
    }

private:
    std::map<quint64, std::unique_ptr<Link>> m_links; // by endpoint
    pxs::core::net::UdpSocket m_udp; // what OSC is sent from, IPv4 and IPv6 on one port
};

} // namespace pxs::devices
