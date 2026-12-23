#include "pxs/Server.h"
#include "pxs/ControlsPage.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QTcpServer>
#include <QTcpSocket>

namespace pxs::controls {
namespace {
QByteArray hashOf(const QByteArray &text)
{
    return "'sha256-" + QCryptographicHash::hash(text, QCryptographicHash::Sha256).toBase64() + "'";
}
} // namespace

// What the hub says of its application's own affairs goes to the hooks, and what happened goes out as signals
struct Server::Bridge final : core::controls::Delegate {
    explicit Bridge(Server &server) : s(server) {}
    bool hasShowPage() const override { return s.hasShowPage(); }
    bool servePage(const std::string &path, std::string *html, std::string *csp) override
    {
        QByteArray h, c;
        if (!s.servePage(QString::fromStdString(path), &h, &c)) return false;
        *html = h.toStdString();
        *csp = c.toStdString();
        return true;
    }
    bool message(ClientId client, const std::string &type, const std::string &json) override
    {
        return s.message(client, QString::fromStdString(type), QJsonDocument::fromJson(QByteArray::fromStdString(json)).object());
    }
    void tick() override { s.tick(); }
    void clientGone(ClientId client) override { s.clientGone(client); }
    void clientsChanged(int count) override { emit s.clientsChanged(count); }
    void layoutEdited() override { emit s.layoutEdited(); }
    void controlMoved() override { emit s.controlMoved(); }
    void pageShown(std::uint64_t id) override { emit s.pageShown(id); }
    Server &s;
};

QByteArray Server::policy(const QByteArray &script, const QByteArray &style, const QByteArray &extra, bool frameable)
{
    return "default-src 'none'; script-src " + hashOf(script) + "; style-src " + hashOf(style) +
           "; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors " + QByteArray(frameable ? "'self'" : "'none'") + (extra.isEmpty() ? QByteArray() : "; " + extra);
}

QByteArray Server::page(const QString &title)
{
    return QByteArray("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
                      "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\"><title>") +
           title.toHtmlEscaped().toUtf8() + "</title><style>" + page::style() + "</style></head><body>" + page::kBody + "<script>" + page::script() + "</script></body></html>";
}

Server::Server(Backend *backend, QObject *parent)
    : QObject(parent), m_bridge(std::make_unique<Bridge>(*this)), m_hub(backend, m_bridge.get())
{
    // The timers are children of the server, so that they move with it to another thread (a member without a parent stays where it
    // was made, and starting it from the server's thread is refused: "Timers cannot be started from another thread")
    m_timer.setParent(this);
    m_physics.setParent(this);
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        m_hub.tick(now());
        flush();
    });
    m_physics.setInterval(16);
    connect(&m_physics, &QTimer::timeout, this, [this] {
        m_hub.stepPhysics(now());
        flush();
    });
    m_clock.start();
}

Server::~Server() { stop(); }

QString Server::makePin(int digits)
{
    return QString::fromStdString(core::controls::Hub::makePin(digits));
}
bool Server::pinValid(const QString &pin)
{
    return core::controls::Hub::pinValid(pin.toStdString());
}

void Server::setName(const QString &name)
{
    m_name = name;
    m_hub.setName(name.toStdString());
}

void Server::setDefaultSizes(const QJsonObject &sizes)
{
    m_hub.setDefaultSizes(QJsonDocument(sizes).toJson(QJsonDocument::Compact).toStdString());
}

void Server::setPageOptions(const QString &inspector, const QString &physicsWidget)
{
    m_hub.setPageOptions(inspector.toStdString(), physicsWidget.toStdString());
}

void Server::setCurrentPage(quint64 id)
{
    m_hub.setCurrentPage(id);
    flush();
}

bool Server::start(quint16 port, const QString &pin, const QString &listen)
{
    stop();
    if (!pin.isEmpty() && !pinValid(pin)) {
        m_status = m_name + QStringLiteral(": the code has to be 4 to 32 letters or digits");
        return false;
    }
    m_hub.setPin(pin.toStdString());
    m_hub.setPage(page(m_pageTitle).toStdString(), policy(page::script(), page::style(), {}, m_frameable).toStdString(), m_frameable);
    m_server = new QTcpServer(this);
    const QHostAddress address = listen.isEmpty() ? QHostAddress(QHostAddress::Any) : QHostAddress(listen);
    if (!m_server->listen(address, port)) {
        m_status = m_name + QStringLiteral(": port %1 is not available (%2)").arg(port).arg(m_server->errorString());
        delete m_server;
        m_server = nullptr;
        return false;
    }
    connect(m_server, &QTcpServer::newConnection, this, &Server::onConnection);
    m_timer.start();
    const QStringList list = urls();
    m_status = m_name + QStringLiteral(" on port %1").arg(m_server->serverPort()) +
               (pin.isEmpty() ? QStringLiteral(" (no code)") : QString()) +
               (list.isEmpty() ? QString() : QStringLiteral(": ") + list.join(QStringLiteral("  ")));
    return true;
}

void Server::stop()
{
    m_timer.stop();
    m_physics.stop();
    for (QTcpSocket *s : std::as_const(m_sockets)) {
        s->disconnect(this);
        s->abort();
        s->deleteLater();
    }
    m_sockets.clear();
    const bool had = m_hub.clientCount() > 0;
    m_hub.reset();
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    if (!had) emit clientsChanged(0);
}

bool Server::isRunning() const { return m_server && m_server->isListening(); }
quint16 Server::port() const { return m_server ? m_server->serverPort() : 0; }

QStringList Server::urls() const
{
    QStringList out;
    if (!m_server) return out;
    const auto url = [this](const QHostAddress &at) {
        const QString host = at.protocol() == QAbstractSocket::IPv6Protocol ? QLatin1Char('[') + at.toString() + QLatin1Char(']') : at.toString();
        return QStringLiteral("http://%1:%2/control").arg(host).arg(m_server->serverPort());
    };
    const QHostAddress on = m_server->serverAddress();
    if (on != QHostAddress(QHostAddress::Any) && on != QHostAddress(QHostAddress::AnyIPv4) && on != QHostAddress(QHostAddress::AnyIPv6))
        return {url(on)}; // one card only: the others do not answer
    for (const QNetworkInterface &nif : QNetworkInterface::allInterfaces()) {
        if (!(nif.flags() & QNetworkInterface::IsUp) || (nif.flags() & QNetworkInterface::IsLoopBack)) continue;
        for (const QNetworkAddressEntry &e : nif.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                out << url(e.ip());
    }
    return out;
}

bool Server::servePage(const QString &, QByteArray *, QByteArray *) { return false; }
bool Server::message(ClientId, const QString &, const QJsonObject &)
{
    return false;
}
void Server::tick()
{
}
void Server::clientGone(ClientId)
{
}

void Server::sendText(ClientId client, const QByteArray &json)
{
    m_hub.sendText(client, json.toStdString());
    // Not written here: a hook calls this from inside the hub, and writing can close a connection, which the hub is still walking
    QMetaObject::invokeMethod(this, &Server::flush, Qt::QueuedConnection);
}

QList<ClientId> Server::websockets() const
{
    const std::vector<ClientId> ids = m_hub.websockets();
    return QList<ClientId>(ids.begin(), ids.end());
}

void Server::checkpoint(const QString &what)
{
    m_hub.checkpoint(what.toStdString());
}
bool Server::undo()
{
    return m_hub.undo();
}
bool Server::redo()
{
    return m_hub.redo();
}
void Server::leaveControls(ClientId client)
{
    m_hub.leaveControls(client);
}

void Server::onConnection()
{
    while (QTcpSocket *s = m_server->nextPendingConnection()) {
        const ClientId id = m_hub.open(s->peerAddress().toString().toStdString(), now());
        if (!id) { // a flood: no more room
            s->abort();
            s->deleteLater();
            continue;
        }
        m_sockets.insert(id, s);
        connect(s, &QTcpSocket::readyRead, this, [this, id, s] {
            const QByteArray data = s->readAll();
            m_hub.receive(id, reinterpret_cast<const std::uint8_t *>(data.constData()), static_cast<std::size_t>(data.size()), now());
            flush();
        });
        connect(s, &QTcpSocket::disconnected, this, [this, id, s] {
            m_sockets.remove(id);
            s->deleteLater();
            m_hub.closed(id);
            flush();
        });
    }
}

void Server::flush()
{
    for (const core::controls::Out &o : m_hub.drain()) {
        QTcpSocket *s = m_sockets.value(o.client);
        if (!s) continue;
        if (!o.bytes.empty()) {
            if (static_cast<std::size_t>(s->bytesToWrite()) >
                core::controls::Hub::kMaxBacklog) { // a client that does not read: dropped, not buffered without end
                // Not here and now: abort() emits disconnected() at once, which takes the client out of the hub while it may be walking it
                QMetaObject::invokeMethod(s, &QAbstractSocket::abort, Qt::QueuedConnection);
                continue;
            }
            s->write(reinterpret_cast<const char *>(o.bytes.data()), static_cast<qint64>(o.bytes.size()));
        }
        if (o.close) s->disconnectFromHost();
    }
    if (m_hub.physicsActive() != m_physics.isActive()) {
        if (m_hub.physicsActive()) m_physics.start();
        else m_physics.stop();
    }
}

} // namespace pxs::controls
