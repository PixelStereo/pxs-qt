#include <pxs/QueryServer.h>
#include <pxs/Convert.h>
#include <pxs/core/oscquery/answer.h>
#include <pxs/core/websocket/frame.h>

#include <QJsonDocument>
#include <QNetworkInterface>
#include <QTimer>

namespace pxs {

namespace {
namespace oq = core::oscquery;

QByteArray bytes(const oq::Bytes &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }
} // namespace

QueryServer::QueryServer(const core::tree::Tree *tree, QObject *parent)
    : QObject(parent)
    , m_tree(tree)
    , m_server(this)
    , m_extensions(convert::jsonObjectFromText(core::oscquery::defaultExtensionsJson()))
{
    connect(&m_server, &QTcpServer::newConnection, this, &QueryServer::onNewConnection);
}

bool QueryServer::start(quint16 port)
{
    stop();
    if (!m_server.listen(m_bind, port)) {
        emit logMessage(QStringLiteral("OSCQuery: cannot listen on TCP port %1: %2").arg(port).arg(m_server.errorString()));
        return false;
    }
    emit logMessage(QStringLiteral("OSCQuery listening on HTTP port %1").arg(m_server.serverPort()));
    return true;
}

void QueryServer::stop()
{
    if (m_server.isListening()) m_server.close();
    const auto sockets = m_clients.keys();
    const bool had = webSocketCount() > 0;
    m_clients.clear();
    for (QTcpSocket *s : sockets) s->disconnectFromHost();
    if (had) emit webSocketsChanged(0);
}

void QueryServer::onNewConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        if (m_clients.size() >= qsizetype(oq::kMaxConnections)) { // a flood of connections must not take the application's memory
            socket->abort();
            socket->deleteLater();
            continue;
        }
        m_clients.insert(socket, oq::ServerConnection());
        QTimer::singleShot(oq::kHeaderMs, socket, [this, socket] { // one that never finishes its request, or never sends it
            const auto it = m_clients.constFind(socket);
            if (it != m_clients.constEnd() && !it->websocket()) socket->abort();
        });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { onReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            const auto it = m_clients.constFind(socket);
            const bool was = it != m_clients.constEnd() && it->websocket();
            m_clients.remove(socket);
            socket->deleteLater();
            if (was) emit webSocketsChanged(webSocketCount());
        });
    }
}

int QueryServer::webSocketCount() const
{
    int n = 0;
    for (const oq::ServerConnection &c : m_clients) n += c.websocket();
    return n;
}

void QueryServer::stream(const QString &address, const QByteArray &packet)
{
    const std::string to = convert::toUtf8(address);
    QByteArray frame;
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        if (!it->websocket() || !it->listening(to) || it.key()->bytesToWrite() > qint64(oq::kMaxBacklog)) continue;
        if (frame.isEmpty())
            frame = bytes(core::websocket::encode(core::websocket::Binary, reinterpret_cast<const std::uint8_t *>(packet.constData()),
                                                  std::size_t(packet.size())));
        it.key()->write(frame);
    }
}

QStringList QueryServer::pollSubscriptions()
{
    std::vector<oq::Peer> peers;
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        QTcpSocket *socket = it.key();
        peers.push_back({&it.value(), [socket] { return std::size_t(socket->bytesToWrite()); },
                         [socket](const oq::Bytes &frame) { return socket->write(bytes(frame)) == qint64(frame.size()); }});
    }
    QStringList sent;
    for (const std::string &address : oq::pollSubscriptions(*m_tree, peers)) sent << convert::fromUtf8(address);
    return sent;
}

void QueryServer::broadcast(const QByteArray &json)
{
    const QByteArray frame = bytes(core::websocket::encode(core::websocket::Text, reinterpret_cast<const std::uint8_t *>(json.constData()),
                                                           std::size_t(json.size())));
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it)
        if (it->websocket() && it.key()->bytesToWrite() <= qint64(oq::kMaxBacklog)) it.key()->write(frame);
}

void QueryServer::onReadyRead(QTcpSocket *socket)
{
    auto it = m_clients.find(socket);
    if (it == m_clients.end()) return;
    const QByteArray data = socket->readAll();
    const auto in = it->receive(reinterpret_cast<const std::uint8_t *>(data.constData()), std::size_t(data.size()), *m_tree, settings(),
                                std::size_t(webSocketCount()) < oq::kMaxWebSockets);
    if (!in.send.empty()) socket->write(bytes(in.send));
    if (in.upgraded) emit webSocketsChanged(webSocketCount());
    for (const oq::Bytes &packet : in.packets) {
        if (!m_clients.contains(socket)) return; // a handler may have closed the server
        emit packetReceived(bytes(packet));
    }
    if (in.close) socket->disconnectFromHost();
}

oq::ServerSettings QueryServer::settings() const
{
    oq::ServerSettings s;
    s.info.name = convert::toUtf8(m_name);
    s.info.oscPort = m_oscPort;
    s.info.extensionsJson = convert::toJsonText(m_extensions);
    s.info.moreJson = convert::toJsonText(m_more);
    s.cors = m_cors;
    s.beforeAnswer = m_beforeAnswer;
    // The decision is pxs-core's; what Qt adds is this machine's own addresses
    s.ownAddresses = [] {
        std::vector<std::string> own;
        for (const QHostAddress &address : QNetworkInterface::allAddresses()) own.push_back(address.toString().toStdString());
        return own;
    };
    return s;
}

QueryServer::Response QueryServer::answer(const QString &method, const QByteArray &target) const
{
    // What is answered is pxs-core's (the same on every platform); this server reads the request and writes the bytes
    const core::oscquery::HttpAnswer a =
        oq::answer(*m_tree, settings(), method.toStdString(), std::string_view(target.constData(), std::size_t(target.size())));
    Response resp;
    resp.status = a.status;
    resp.body = QByteArray(a.body.data(), qsizetype(a.body.size()));
    return resp;
}

bool QueryServer::originAllowed(const QByteArray &origin)
{
    std::vector<std::string> own;
    for (const QHostAddress &address : QNetworkInterface::allAddresses()) own.push_back(address.toString().toStdString());
    return core::oscquery::originAllowed(std::string_view(origin.constData(), std::size_t(origin.size())), own);
}

} // namespace pxs
