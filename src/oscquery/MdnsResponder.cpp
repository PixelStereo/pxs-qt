#include <pxs/MdnsResponder.h>
#include <QDateTime>
#include <QHostInfo>
#include <QTimer>

namespace pxs {

namespace {

const QHostAddress kGroup(QString::fromLatin1(core::mdns::kGroupAddress));
constexpr quint16 kMdnsPort = core::mdns::kPort;

QByteArray bytes(const core::mdns::Bytes &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }

std::vector<core::mdns::Service> portable(const QVector<MdnsResponder::Service> &services)
{
    std::vector<core::mdns::Service> out;
    for (const MdnsResponder::Service &s : services) out.push_back({s.type.toStdString(), s.port});
    return out;
}

std::vector<std::uint32_t> portable(const QList<QHostAddress> &addresses)
{
    std::vector<std::uint32_t> out;
    for (const QHostAddress &a : addresses)
        if (a.protocol() == QAbstractSocket::IPv4Protocol) out.push_back(a.toIPv4Address());
    return out;
}

} // namespace

MdnsResponder::MdnsResponder(QObject *parent)
    : QObject(parent)
{
    connect(&m_socket, &QUdpSocket::readyRead, this, &MdnsResponder::onReadyRead);
}

MdnsResponder::~MdnsResponder()
{
    stop();
}

QByteArray MdnsResponder::encodeName(const QString &dottedName) { return bytes(core::mdns::encodeName(dottedName.toStdString())); }

QByteArray MdnsResponder::buildResponse(const QString &instance, const QString &host, const QVector<Service> &services,
                                        const QList<QHostAddress> &addresses, quint32 ttl)
{
    return bytes(core::mdns::buildResponse(instance.toStdString(), host.toStdString(), portable(services), portable(addresses), ttl));
}

QStringList MdnsResponder::parseQuestions(const QByteArray &p, int *end)
{
    std::size_t at = 0;
    QStringList names;
    for (const std::string &name : core::mdns::parseQuestions(reinterpret_cast<const std::uint8_t *>(p.constData()), std::size_t(p.size()), &at))
        names << QString::fromStdString(name);
    if (end && !names.isEmpty()) *end = int(at);
    return names;
}

QList<QHostAddress> MdnsResponder::localAddresses() const
{
    QList<QHostAddress> out;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) || (flags & QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries()) {
            const QHostAddress a = entry.ip();
            if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback()) out << a;
        }
    }
    return out;
}

bool MdnsResponder::start(const QString &instanceName, const QVector<Service> &services)
{
    stop();
    m_instance = instanceName;
    m_responder = core::mdns::Responder(instanceName.toStdString(), core::mdns::hostLabel(QHostInfo::localHostName().toStdString()),
                                        portable(services));

    if (!m_socket.bind(QHostAddress::AnyIPv4, kMdnsPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        emit logMessage(QStringLiteral("OSCQuery: cannot announce on the network (mDNS): %1").arg(m_socket.errorString()));
        return false;
    }
    m_socket.setSocketOption(QAbstractSocket::MulticastTtlOption, 255);
    m_socket.setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);

    m_interfaces.clear();
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || !(flags & QNetworkInterface::CanMulticast)) continue;
        if (m_socket.joinMulticastGroup(kGroup, iface)) m_interfaces << iface;
    }
    if (m_interfaces.isEmpty() && !m_socket.joinMulticastGroup(kGroup)) {
        emit logMessage(QStringLiteral("OSCQuery: cannot join the mDNS multicast group: %1").arg(m_socket.errorString()));
        m_socket.close();
        return false;
    }

    m_running = true;
    announce(120);
    QTimer::singleShot(1000, this, [this]() { if (m_running) announce(120); });
    emit logMessage(QStringLiteral("OSCQuery announced on the network as \"%1\"").arg(m_instance));
    return true;
}

void MdnsResponder::stop()
{
    if (!m_running) return;
    announce(0); // goodbye: the records are dropped from the caches
    m_running = false;
    m_socket.close();
    m_interfaces.clear();
}

void MdnsResponder::announce(quint32 ttl)
{
    send(bytes(m_responder.announcement(portable(localAddresses()), ttl)));
}

void MdnsResponder::send(const QByteArray &packet)
{
    if (m_interfaces.isEmpty()) {
        m_socket.writeDatagram(packet, kGroup, kMdnsPort);
        return;
    }
    for (const QNetworkInterface &iface : m_interfaces) {
        m_socket.setMulticastInterface(iface);
        m_socket.writeDatagram(packet, kGroup, kMdnsPort);
    }
}

void MdnsResponder::onReadyRead()
{
    while (m_socket.hasPendingDatagrams()) {
        QByteArray data;
        data.resize(int(m_socket.pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        m_socket.readDatagram(data.data(), data.size(), &sender, &senderPort);

        if (!m_running) continue;
        const auto answer = m_responder.answer(reinterpret_cast<const std::uint8_t *>(data.constData()), std::size_t(data.size()), senderPort,
                                               portable(localAddresses()), QDateTime::currentMSecsSinceEpoch());
        if (!answer) continue;
        if (answer->unicast) m_socket.writeDatagram(bytes(answer->packet), sender, senderPort);
        else send(bytes(answer->packet));
    }
}

} // namespace pxs
