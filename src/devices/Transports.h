#pragma once
// What Devices' endpoints are reached through: a link for each endpoint (its OSCQuery client, its resolved address, why it cannot
// carry values), the sockets OSC is sent from and the MIDI ports that are open. Devices connects them; this holds them
#include "DevicesInternal.h"

#include <QUdpSocket>

namespace pxs::devices {

struct Link {
    std::shared_ptr<Client> client;
    mutable std::shared_ptr<const std::vector<ParamInfo>> parameters;
    ~Link() { if (client) client->close(); }
    QHostAddress address;           // OSC: resolved
    bool looking = false;           // OSC: the host's address is asked for
    bool ready = false;             // OSCQuery: its namespace is read
    QString error;                  // why it cannot carry values
};

class Transports
{
public:
    Transports()
    {
        m_udp.bind(QHostAddress::AnyIPv4, 0);
        m_udp6.bind(QHostAddress::AnyIPv6, 0);
    }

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

    // One socket for each family of address
    QUdpSocket &udpFor(const QHostAddress &to) { return to.protocol() == QAbstractSocket::IPv6Protocol ? m_udp6 : m_udp; }
    bool sends(quint16 port) const { return port == m_udp.localPort() || port == m_udp6.localPort(); }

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
    QUdpSocket m_udp, m_udp6;
};

} // namespace pxs::devices
