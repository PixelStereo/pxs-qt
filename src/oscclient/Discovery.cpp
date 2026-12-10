#include "pxs/Discovery.h"

namespace pxs::oscquery {

namespace {
const QHostAddress kGroup(QString::fromLatin1(core::mdns::kGroupAddress));
constexpr quint16 kMdnsPort = core::mdns::kPort;

const std::uint8_t *data(const QByteArray &p) { return reinterpret_cast<const std::uint8_t *>(p.constData()); }

Device device(const core::mdns::Device &d)
{
    Device out;
    out.name = QString::fromStdString(d.name);
    out.host = QString::fromStdString(d.host);
    out.address = QHostAddress(quint32(d.address));
    out.port = d.port;
    return out;
}
} // namespace

Discovery::Discovery(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<pxs::oscquery::Device>();
    m_clock.start();
    connect(&m_socket, &QUdpSocket::readyRead, this, &Discovery::onReadyRead);
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &Discovery::ask);
}

Discovery::~Discovery() { stop(); }

bool Discovery::start(const QString &serviceType)
{
    stop();
    m_type = serviceType;
    m_browser = core::mdns::Browser(serviceType.toStdString());
    if (m_socket.bind(QHostAddress::AnyIPv4, kMdnsPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
            const auto flags = iface.flags();
            if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::CanMulticast)) continue;
            if (m_socket.joinMulticastGroup(kGroup, iface)) m_interfaces << iface;
        }
        if (m_interfaces.isEmpty() && !m_socket.joinMulticastGroup(kGroup)) {
            qWarning("OSCQuery discovery: cannot join mDNS on UDP %d: %s", kMdnsPort, qPrintable(m_socket.errorString()));
            m_socket.close();
        }
    } else {
        qWarning("OSCQuery discovery: cannot bind UDP %d: %s", kMdnsPort, qPrintable(m_socket.errorString()));
    }
    if (m_socket.state() != QAbstractSocket::BoundState) {
        if (!m_socket.bind(QHostAddress::AnyIPv4, 0, QUdpSocket::DontShareAddress)) {
            qWarning("OSCQuery discovery: cannot open a fallback UDP port: %s", qPrintable(m_socket.errorString()));
            return false;
        }
        qWarning("OSCQuery discovery: UDP %d for unicast replies; queries still go to UDP %d", m_socket.localPort(), kMdnsPort);
        for (const auto &iface : QNetworkInterface::allInterfaces())
            if (iface.flags().testFlag(QNetworkInterface::IsUp) && iface.flags().testFlag(QNetworkInterface::CanMulticast))
                m_interfaces << iface;
    }
    m_running = true;
    ask();
    m_timer.start();
    return true;
}

void Discovery::stop()
{
    m_timer.stop();
    if (m_socket.state() != QAbstractSocket::UnconnectedState) m_socket.close();
    m_interfaces.clear();
    m_running = false;
}

QByteArray Discovery::query(const QString &serviceType)
{
    const core::mdns::Bytes q = core::mdns::buildQuery(serviceType.toStdString());
    return QByteArray(reinterpret_cast<const char *>(q.data()), qsizetype(q.size()));
}

void Discovery::ask()
{
    tell(m_browser.expire(now()));
    QByteArray q = query(m_type);
    if (m_socket.localPort() != kMdnsPort) {
        // Legacy unicast mDNS queries use an ephemeral source port and a nonzero transaction ID.
        q[0] = 0;
        q[1] = 1;
    }
    if (m_interfaces.isEmpty()) {
        m_socket.writeDatagram(q, kGroup, kMdnsPort);
        return;
    }
    for (const QNetworkInterface &iface : std::as_const(m_interfaces)) {
        m_socket.setMulticastInterface(iface);
        m_socket.writeDatagram(q, kGroup, kMdnsPort);
    }
}

QList<DnsRecord> Discovery::parse(const QByteArray &p)
{
    QList<DnsRecord> out;
    for (const core::mdns::Record &r : core::mdns::parseResponse(data(p), std::size_t(p.size()))) {
        DnsRecord d;
        d.name = QString::fromStdString(r.name);
        d.type = r.type;
        d.ttl = r.ttl;
        d.target = QString::fromStdString(r.target);
        d.port = r.port;
        if (r.type == core::mdns::TypeA) d.address = QHostAddress(quint32(r.address));
        out.append(d);
    }
    return out;
}

void Discovery::onReadyRead()
{
    while (m_socket.hasPendingDatagrams()) {
        QByteArray packet;
        packet.resize(int(m_socket.pendingDatagramSize()));
        m_socket.readDatagram(packet.data(), packet.size());
        handle(packet);
    }
}

void Discovery::handle(const QByteArray &packet) { tell(m_browser.handle(data(packet), std::size_t(packet.size()), now())); }

QList<Device> Discovery::devices() const
{
    QList<Device> out;
    for (const core::mdns::Device &d : m_browser.devices()) out << device(d);
    return out;
}

void Discovery::tell(const std::vector<core::mdns::Browser::Event> &events)
{
    for (const auto &e : events) {
        if (e.found) emit deviceFound(device(e.device));
        else emit deviceLost(device(e.device));
    }
}

} // namespace pxs::oscquery
