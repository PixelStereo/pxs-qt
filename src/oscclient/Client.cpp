#include "pxs/Client.h"

#include <pxs/Convert.h>

#include <QHostInfo>
#include <memory>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QUrl>

#ifdef PXS_HAS_WEBSOCKETS
#include <QWebSocket>
#endif

namespace pxs::oscquery {

namespace {
namespace oq = core::oscquery;
constexpr int kMaxReply = int(oq::kMaxReply);

// What a node is for a write: pxs-core's shape of it, with what the decision looks at
core::oscquery::RemoteNode portable(const RemoteNode &n)
{
    core::oscquery::RemoteNode c;
    c.path = convert::toUtf8(n.path);
    c.type = n.type.toLatin1().toStdString();
    c.access = n.access;
    if (!n.children.empty()) c.children[std::string()] = {};
    return c;
}

core::ValueList values(const QJsonArray &a)
{
    core::ValueList out;
    for (const QJsonValue &v : a) out.push_back(convert::fromJson(v));
    return out;
}

QString command(const char *what, const QString &path) { return convert::fromUtf8(oq::commandJson(what, convert::toUtf8(path))); }
} // namespace

Client::Client(QObject *parent) : QObject(parent)
{
    m_poll.setInterval(oq::kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &Client::poll);
}

Client::~Client() { close(); }

void Client::close()
{
    ++m_generation;
    m_poll.stop();
#ifdef PXS_HAS_WEBSOCKETS
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
#endif
    m_udp.close();
    m_follow.clear();
    m_refreshing = false;
    m_tree.clear();
    m_pushes = false;
    m_state = State::Idle;
}

void Client::fail(const QString &reason)
{
    if (m_state == State::Failed) return;
    const QString host = m_host;
    close();
    m_host = host;
    m_state = State::Failed;
    emit failed(reason);
}

void Client::get(const QString &target, std::function<void(const QJsonDocument &)> done, std::function<void()> missing)
{
    QUrl url;
    url.setScheme(QStringLiteral("http"));
    url.setHost(m_host);
    url.setPort(m_httpPort);
    url.setPath(target.section(QLatin1Char('?'), 0, 0));
    if (target.contains(QLatin1Char('?'))) url.setQuery(target.section(QLatin1Char('?'), 1));
    QNetworkRequest request(url);
    request.setTransferTimeout(5000);
    QNetworkReply *reply = m_net.get(request);
    reply->setReadBufferSize(kMaxReply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [=, this]() {
        reply->deleteLater();
        if (generation != m_generation) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status != 204) {
            if (missing && status) missing();
            else fail(reply->errorString());
            return;
        }
        if (status == 204) {
            if (missing) missing();
            return;
        }
        const QByteArray body = reply->read(kMaxReply);
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError) {
            fail(QStringLiteral("Not OSCQuery: %1").arg(error.errorString()));
            return;
        }
        done(doc);
    });
}

void Client::open(const QString &host, quint16 httpPort)
{
    close();
    m_host = host;
    m_httpPort = httpPort;
    m_state = State::Connecting;
    m_name.clear();
    m_oscPort = 0;
    get(QStringLiteral("/?HOST_INFO"), [this](const QJsonDocument &doc) {
        const auto info = oq::parseHostInfo(convert::toJsonText(doc.object()), m_httpPort);
        if (!info) return fail(QStringLiteral("Not OSCQuery"));
        m_name = convert::fromUtf8(info->name);
        m_oscPort = quint16(info->oscPort);
        const bool listen = info->listen;
        const int wsPort = info->wsPort;
        // The address: a number is taken as it is (a device found on the network gives one), a name is looked up
        const auto proceed = [this, listen, wsPort](const QHostAddress &address) {
            m_address = address;
            if (listen) openSocket(quint16(wsPort));
            get(QStringLiteral("/"), [this](const QJsonDocument &tree) {
                if (!m_tree.load(tree.object())) return fail(QStringLiteral("Not an OSCQuery tree"));
                m_state = State::Ready;
                m_poll.start(); // also with a WebSocket, slowly: a device that says it pushes does not always (see poll())
                emit ready();
            });
        };
        QHostAddress literal;
        if (literal.setAddress(m_host)) return proceed(literal);
        auto done = std::make_shared<bool>(false);
        const int generation = m_generation;
        QTimer::singleShot(4000, this, [this, done, generation] { // a lookup that never answers is a failure, not a wait
            if (*done || generation != m_generation) return;
            *done = true;
            fail(QStringLiteral("Cannot find %1").arg(m_host));
        });
        QHostInfo::lookupHost(m_host, this, [this, proceed, done, generation](const QHostInfo &found) {
            if (*done || generation != m_generation) return;
            *done = true;
            if (found.addresses().isEmpty()) return fail(QStringLiteral("Unknown host %1").arg(m_host));
            QHostAddress address = found.addresses().first();
            for (const QHostAddress &a : found.addresses())
                if (a.protocol() == QAbstractSocket::IPv4Protocol) { address = a; break; }
            proceed(address);
        });
    });
}

void Client::openSocket(quint16 port)
{
#ifdef PXS_HAS_WEBSOCKETS
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::connected, this, [this]() {
        m_pushes = true;
        for (const std::string &path : m_follow.listening()) m_socket->sendTextMessage(command("LISTEN", convert::fromUtf8(path)));
    });
    connect(m_socket, &QWebSocket::binaryMessageReceived, this, &Client::onPacket);
    connect(m_socket, &QWebSocket::textMessageReceived, this, [this](const QString &text) {
        if (oq::saysTreeChanged(convert::toUtf8(text))) refresh();
    });
    connect(m_socket, &QWebSocket::disconnected, this, [this]() {
        m_pushes = false;
    });
    m_socket->open(QUrl(QStringLiteral("ws://%1:%2/").arg(m_address.toString()).arg(port)));
#else
    Q_UNUSED(port);
#endif
}

void Client::refresh()
{
    if (m_state != State::Ready || m_refreshing) return;
    m_refreshing = true;
    get(QStringLiteral("/"), [this](const QJsonDocument &doc) {
        m_refreshing = false;
        RemoteTree fresh;
        if (!fresh.load(doc.object()) || fresh.signature() == m_tree.signature()) return; // the same tree: nothing to say
        m_tree = std::move(fresh);
        emit treeChanged();
        for (const std::string &listened : m_follow.listening()) { // its values again
            const QString path = convert::fromUtf8(listened);
            get(path + QStringLiteral("?VALUE"), [this, path](const QJsonDocument &v) {
                const QJsonArray value = v.object().value("VALUE").toArray();
                if (!value.isEmpty() && m_tree.setValue(path, value)) emit valueChanged(path, value);
            }, [] {});
        }
    }, [this] { m_refreshing = false; });
}

void Client::listen(const QString &path)
{
    if (!m_follow.listen(convert::toUtf8(path))) return;
#ifdef PXS_HAS_WEBSOCKETS
    if (m_socket && m_pushes)
        m_socket->sendTextMessage(command("LISTEN", path));
#endif
    // Its value now (a listener only hears the changes)
    get(path + QStringLiteral("?VALUE"), [this, path](const QJsonDocument &doc) {
        const QJsonArray value = doc.object().value("VALUE").toArray();
        if (!value.isEmpty() && m_tree.setValue(path, value)) emit valueChanged(path, value);
    }, [] {});
}

void Client::ignore(const QString &path)
{
    if (!m_follow.ignore(convert::toUtf8(path))) return;
#ifdef PXS_HAS_WEBSOCKETS
    if (m_socket && m_pushes)
        m_socket->sendTextMessage(command("IGNORE", path));
#endif
}

void Client::poll()
{
    const oq::Follow::Tick tick = m_follow.tick(m_pushes);
    if (tick.refresh) refresh();
    for (const std::string &listened : tick.values) {
        const QString path = convert::fromUtf8(listened);
        get(path + QStringLiteral("?VALUE"), [this, path](const QJsonDocument &doc) {
            const QJsonArray value = doc.object().value("VALUE").toArray();
            const RemoteNode *n = m_tree.find(path);
            if (value.isEmpty() || !n || n->value == value) return;
            m_tree.setValue(path, value);
            emit valueChanged(path, value);
        }, [] {});
    }
}

QJsonArray Client::toJson(const osc::Message &m)
{
    // A message has one argument for each tag, with or without data; the brackets of an array are not values
    QJsonArray out;
    for (const core::Value &v : oq::fromMessage(convert::toCore(m))) out.append(convert::toJson(v));
    return out;
}

osc::Message Client::toMessage(const RemoteNode &node, const QJsonArray &arguments)
{
    return convert::fromCore(oq::toMessage(portable(node), values(arguments)));
}

bool Client::write(const QString &path, const QJsonArray &arguments)
{
    const RemoteNode *n = m_tree.find(path);
    if (m_state != State::Ready || !n || !m_oscPort) return false;
    const auto plan = oq::planWrite(portable(*n), values(arguments));
    if (!plan) return false;
    if (m_udp.state() == QAbstractSocket::UnconnectedState) m_udp.bind(QHostAddress::AnyIPv4, 0);
    const core::osc::Bytes encoded = core::osc::encode(plan->message);
    const QByteArray packet(reinterpret_cast<const char *>(encoded.data()), qsizetype(encoded.size()));
    const bool sent = m_udp.writeDatagram(packet, m_address, m_oscPort) >= 0;
    if (sent && !plan->action && (n->access & 1)) { // what it holds now, as far as this client knows (a device that pushes will confirm)
        QJsonArray told;
        for (const core::Value &v : plan->told) told.append(convert::toJson(v));
        m_tree.setValue(path, told);
    }
    return sent;
}

void Client::onPacket(const QByteArray &packet)
{
    std::vector<osc::Message> messages;
    if (!osc::decode(packet, messages)) return;
    for (const osc::Message &m : messages) {
        const QJsonArray value = toJson(m);
        if (m_tree.setValue(m.address, value)) emit valueChanged(m.address, value);
    }
}

} // namespace pxs::oscquery
