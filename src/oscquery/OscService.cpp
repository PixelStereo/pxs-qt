#include <pxs/OscService.h>
#include <pxs/Convert.h>
#include <pxs/core/tree/osc_bridge.h>

#include <QThread>

namespace pxs {

OscService::OscService(core::tree::Tree *tree, const QString &name, QObject *parent)
    : QObject(parent), m_tree(tree), m_name(name), m_http(tree, this), m_mdns(this)
{
    m_http.setName(name);
    m_pathTimer.setSingleShot(true);
    m_pathTimer.setInterval(50);
    connect(&m_pathTimer, &QTimer::timeout, this, &OscService::onPathTimer);
    connect(&m_http, &QueryServer::packetReceived, this, [this](const QByteArray &packet) { apply(packet, nullptr, 0); });
    connect(&m_http, &QueryServer::webSocketsChanged, this, [this](int count) { m_webSockets = count; });
    connect(&m_udp, &QUdpSocket::readyRead, this, &OscService::onReadyRead);
    connect(&m_http, &QueryServer::logMessage, this, &OscService::logMessage);
    connect(&m_mdns, &MdnsResponder::logMessage, this, &OscService::logMessage);
}

OscService::~OscService() { stop(); }

bool OscService::start(quint16 oscPort, quint16 httpPort, bool announce)
{
    stop();
    const QHostAddress where = m_localOnly ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::Any);
    m_http.setBindAddress(where);
    m_http.setCorsOpen(!m_localOnly);
    if (m_localOnly) announce = false;
    if (!m_udp.bind(where, oscPort, QUdpSocket::DontShareAddress)) {
        emit logMessage(QStringLiteral("OSC: cannot listen on UDP port %1: %2").arg(oscPort).arg(m_udp.errorString()));
        if (m_udp.error() != QAbstractSocket::AddressInUseError ||
            !m_udp.bind(where, 0, QUdpSocket::DontShareAddress)) return false;
        emit logMessage(QStringLiteral("OSC: using UDP %1 instead").arg(m_udp.localPort()));
    }
    m_http.setOscPort(m_udp.localPort());
    if (!m_http.start(httpPort)) {
        if (!httpPort || m_http.listenError() != QAbstractSocket::AddressInUseError || !m_http.start(0)) {
            m_udp.close();
            return false;
        }
        emit logMessage(QStringLiteral("OSCQuery: using TCP %1 instead of TCP %2").arg(m_http.port()).arg(httpPort));
    }
    m_http.setExtensions(convert::jsonObjectFromText(core::oscquery::serviceExtensionsJson()));
    m_http.setHostInfoMore(QJsonObject{{"WS_PORT", int(m_http.port())}});
    // Tree dispatch snapshots can outlive a subscription. Invalidate queued work on restart too.
    m_run = std::make_shared<int>(0);
    const std::weak_ptr<int> run = m_run;
    m_tree->setOutput([this, run](const core::osc::Message &m) {
        if (run.expired()) return;
        if (QThread::currentThread() == thread()) send(m);
        else QMetaObject::invokeMethod(this, [this, run, m] {
            if (!run.expired()) send(m);
        }, Qt::QueuedConnection);
    });
    m_observer = m_tree->addObserver([this, run](const core::tree::Node &n, const core::ValueList &args) {
        if (!run.expired()) onChanged(n, args);
    });
    m_structureObserver = m_tree->addStructureObserver([this, run](const std::string &path, core::tree::Tree::Change change) {
        if (!run.expired()) onStructure(path, change);
    });
    if (announce) {
        const QString type = QStringLiteral("_oscjson._tcp");
        m_mdns.start(m_name, {{type, m_http.port()}, {QStringLiteral("_osc._udp"), m_udp.localPort()}});
    }
    emit logMessage(QStringLiteral("OSC on UDP %1, OSCQuery on HTTP %2").arg(m_udp.localPort()).arg(m_http.port()));
    return true;
}

void OscService::stop()
{
    if (!m_run) return;
    m_run.reset();
    m_mdns.stop();
    m_http.stop();
    m_udp.close();
    m_tree->setOutput(nullptr);
    if (m_observer) m_tree->removeObserver(m_observer);
    m_observer = 0;
    if (m_structureObserver) m_tree->removeStructureObserver(m_structureObserver);
    m_structureObserver = 0;
    m_pathTimer.stop();
    m_pending.clear();
}

void OscService::addTarget(const QHostAddress &address, quint16 port)
{
    m_destinations.addTarget({address, port});
}

void OscService::clearTargets() { m_destinations.clearTargets(); }

void OscService::onReadyRead()
{
    while (m_udp.hasPendingDatagrams()) {
        QHostAddress from;
        quint16 port = 0;
        QByteArray packet(int(m_udp.pendingDatagramSize()), Qt::Uninitialized);
        m_udp.readDatagram(packet.data(), packet.size(), &from, &port);
        apply(packet, &from, port);
    }
}

void OscService::apply(const QByteArray &packet, const QHostAddress *from, quint16 port)
{
    std::vector<core::osc::Message> messages;
    if (!core::osc::decode(reinterpret_cast<const std::uint8_t *>(packet.constData()), std::size_t(packet.size()), messages)) return;
    if (from) m_destinations.heard({*from, port}); // hears the feedback
    for (const core::osc::Message &m : messages) emit messageReceived(convert::fromCore(m), m_tree->apply(m));
}

// What a client that listens to an address is sent: the message a parameter says it holds, or the signal as it was fired
void OscService::onChanged(const core::tree::Node &node, const core::ValueList &args)
{
    if (m_webSockets.load() == 0) return;
    const auto said = core::oscquery::changeMessage(node, args);
    if (!said) return;
    const core::osc::Message &m = *said;
    const QString address = convert::fromUtf8(m.address);
    const core::osc::Bytes bytes = core::osc::encode(m);
    const QByteArray packet(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size()));
    const auto stream = [this, address, packet, run = std::weak_ptr<int>(m_run)] {
        if (!run.expired()) m_http.stream(address, packet);
    };
    if (QThread::currentThread() == thread()) stream();
    else QMetaObject::invokeMethod(this, stream, Qt::QueuedConnection); // a socket is written by its own thread
}

void OscService::onStructure(const std::string &where, core::tree::Tree::Change change)
{
    if (m_webSockets.load() == 0) return;
    const auto note = [this, where, change, run = std::weak_ptr<int>(m_run)] {
        if (run.expired()) return;
        m_pending.note(where, change);
        if (!m_pathTimer.isActive()) m_pathTimer.start(); // a layer made of dozens of nodes is one message
    };
    if (QThread::currentThread() == thread()) note();
    else QMetaObject::invokeMethod(this, note, Qt::QueuedConnection);
}

void OscService::onPathTimer()
{
    for (const std::string &json : m_pending.take(*m_tree)) m_http.broadcast(QByteArray(json.data(), qsizetype(json.size())));
}

void OscService::send(const core::osc::Message &message)
{
    if (m_udp.state() != QAbstractSocket::BoundState) return;
    const core::osc::Bytes bytes = core::osc::encode(message);
    const QByteArray packet(reinterpret_cast<const char *>(bytes.data()), qsizetype(bytes.size()));
    const core::tree::Node *node = m_tree->find(message.address);
    m_destinations.each(node && node->kind() == core::tree::Kind::Signal,
                        [this, &packet](const QPair<QHostAddress, quint16> &t) { m_udp.writeDatagram(packet, t.first, t.second); });
}

} // namespace pxs
