#pragma once
// An mDNS announcement as a test hears one: pxs-core's packet builder (the one the responder of every application uses), with Qt's types
// for the Discovery under test.
#include <pxs/core/mdns/mdns.h>

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QString>
#include <QVector>

namespace pxs::testing {

struct Service {
    QString type; // "_oscjson._tcp"
    quint16 port = 0;
};

inline QByteArray buildResponse(const QString &instance, const QString &host, const QVector<Service> &services, const QList<QHostAddress> &addresses,
                                quint32 ttl)
{
    std::vector<core::mdns::Service> wire;
    for (const Service &s : services) wire.push_back({s.type.toStdString(), s.port});
    std::vector<std::uint32_t> ipv4;
    for (const QHostAddress &a : addresses)
        if (a.protocol() == QAbstractSocket::IPv4Protocol) ipv4.push_back(a.toIPv4Address());
    const core::mdns::Bytes packet = core::mdns::buildResponse(instance.toStdString(), host.toStdString(), wire, ipv4, ttl);
    return QByteArray(reinterpret_cast<const char *>(packet.data()), qsizetype(packet.size()));
}

} // namespace pxs::testing
