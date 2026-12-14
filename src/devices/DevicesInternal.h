// What the files of the device manager share and nobody else sees: the helpers of text and bytes, what an endpoint is
// connected through. Not an interface: the manager is pxs/Devices.h.
#pragma once

#include <pxs/Devices.h>

#include <pxs/Client.h>
#include <pxs/Midi.h>
#include <pxs/core/net/discovery.h>
#include <pxs/core/dmx/frame.h>

#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkDatagram>
#include <QNetworkInterface>

#include <algorithm>

namespace pxs::devices {

namespace core = pxs::core::device;
using pxs::oscquery::Client;
using RemoteNode = pxs::core::oscquery::RemoteNode;

inline std::string utf8(const QString &s) { return s.toUtf8().toStdString(); }
inline QString text(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

inline QByteArray bytes(const std::vector<std::uint8_t> &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }

inline QJsonObject parsed(const std::string &json) { return QJsonDocument::fromJson(QByteArray::fromStdString(json)).object(); }

// The writable numeric nodes, as an editor names them ("Mixer › Fader 1"), by their path in the device
inline void collect(const RemoteNode &node, const QString &category, std::vector<ParamInfo> &out)
{
    for (const auto &[name, child] : node.children) {
        pxs::core::tree::ParamInfo core;
        if ((child.access & 2) && child.kind != "signal" && child.toParamInfo(&core) &&
            (core.type == pxs::core::tree::ParamInfo::Type::Float || core.type == pxs::core::tree::ParamInfo::Type::Int ||
             core.type == pxs::core::tree::ParamInfo::Type::Bool)) {
            ParamInfo p = ParamInfo::fromCore(core);
            p.path = text(child.path);
            p.label = category.isEmpty() ? text(child.name) : category + QStringLiteral(" › ") + text(child.name);
            p.animatable = true;
            if (p.type == ParamInfo::Type::Bool) { // driven as 0..1: on from the middle
                p.type = ParamInfo::Type::Float;
                p.min = p.lo = 0;
                p.max = p.hi = 1;
            }
            out.push_back(p);
        }
        collect(child, category.isEmpty() ? text(child.name) : category + QStringLiteral(" › ") + text(child.name), out);
    }
}

// The port an endpoint opens: a port of the machine by its name, or a virtual one by its endpoint's name
inline QString midiKey(const Endpoint &e) { return e.isVirtual() ? QStringLiteral("@virtual:") + text(e.name) : text(e.midiPort); }

inline bool patchedOn(const Device &device, std::uint64_t endpoint)
{
    return std::any_of(device.patches.begin(), device.patches.end(), [endpoint](const Patch &p) { return p.endpoint == endpoint; });
}

inline bool patchedIn(const Device &device, quint64 endpoint)
{
    return std::any_of(device.patches.begin(), device.patches.end(), [endpoint](const Patch &p) {
        return p.endpoint == endpoint && p.direction == Direction::In;
    });
}

inline QNetworkInterface dmxInterface(const QString &address)
{
    const QHostAddress ip(address);
    QNetworkInterface fallback;
    for (const auto &network : QNetworkInterface::allInterfaces()) {
        if (!network.flags().testFlag(QNetworkInterface::IsUp)) continue;
        for (const auto &entry : network.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            if (!address.isEmpty()) {
                if (entry.ip() == ip) return network;
            } else {
                if (!network.flags().testFlag(QNetworkInterface::IsLoopBack) &&
                    network.flags().testFlag(QNetworkInterface::CanMulticast)) return network;
                fallback = network;
            }
        }
    }
    return fallback;
}


// What an endpoint is connected through, as it is now
struct Devices::Link {
    std::unique_ptr<Client> client; // OSCQuery
    QHostAddress address;           // OSC: resolved
    bool ready = false;             // OSCQuery: its namespace is read
    QString error;                  // why it cannot carry values
};

struct Devices::MidiReceiver {
    QString key;
    std::shared_ptr<pxs::midi::SharedInput> port;
    int subscription = 0;
    std::shared_ptr<int> lifetime = std::make_shared<int>();
    std::array<std::array<int, 64>, 16> controls{};

    ~MidiReceiver()
    {
        lifetime.reset();
        if (port) port->stop(subscription);
    }
};

} // namespace pxs::devices
