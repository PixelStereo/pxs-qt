#pragma once
// An mDNS announcement as a test hears it: pxs-core's, with Qt's types around it
#include <pxs/core/mdns/mdns.h>

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QString>

namespace pxs::test {

struct Announced {
    QString type;
    quint16 port;
};

inline QByteArray announcement(const QString &instance, const QString &host, const QList<Announced> &services,
                               const QList<QHostAddress> &addresses, quint32 ttl)
{
    std::vector<core::mdns::Service> s;
    for (const auto &x : services) s.push_back({x.type.toStdString(), x.port});
    std::vector<std::uint32_t> a;
    for (const auto &x : addresses) a.push_back(x.toIPv4Address());
    const auto bytes = core::mdns::buildResponse(instance.toStdString(), host.toStdString(), s, a, ttl);
    return QByteArray(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size()));
}

} // namespace pxs::test
