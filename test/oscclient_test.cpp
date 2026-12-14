// The OSCQuery client: the tree of a device, its values (polled: this server does not push), writes over OSC, discovery's packets,
// and a control that is a view of a remote parameter.
#include <pxs/Convert.h>
#include <pxs/core/osc/codec.h>
#include <pxs/Client.h>
#include <pxs/App.h>
#include <pxs/RemoteSource.h>

#include <QCoreApplication>
#include <QJsonDocument>
#include <QElapsedTimer>
#ifdef PXS_HAS_WEBSOCKETS
#include <QWebSocket>
#include <QWebSocketServer>
#endif
#include <cstdio>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

using namespace pxs;
using namespace pxs::oscquery;

// Returns as soon as the condition holds: a long limit costs nothing when it does, and shared CI runners can be slow
static void pump(const std::function<bool()> &until, int ms = 12000)
{
    QElapsedTimer t;
    t.start();
    while (!until() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // The tree of a device
    core::app::Options appOptions;
    appOptions.announce = false;
    pxs::App host("Fake", appOptions);
    core::tree::Tree &tree = host.tree();
    double level = 0.25;
    bool on = false;
    int cue = -1;
    int momentaryHits = 0;
    auto p = std::make_unique<core::tree::Parameter>("level", "Level", core::tree::Parameter::Type::Float);
    p->range(-6, 6).bind([&] { return core::Value(level); }, [&](const core::Value &v) { level = v.number().value_or(0.0); });
    tree.add("/mix/level", std::move(p));
    auto q = std::make_unique<core::tree::Parameter>("on", "On", core::tree::Parameter::Type::Bool);
    q->bind([&] { return core::Value(on); }, [&](const core::Value &v) { on = v.truthy(); });
    tree.add("/mix/on", std::move(q));
    tree.addAction("/show/go", "i", [&](const core::ValueList &a) { cue = int(a.front().number().value_or(-1)); return true; });
    const auto hit = [&](const core::ValueList &args) {
        if (args.size() != 1 || !args.front().isNil()) return false;
        ++momentaryHits;
        return true;
    };
    tree.addAction("/show/nil", "N", hit);
    tree.addAction("/show/infinitum", "I", hit);
    CHECK(host.serve());
    core::net::OscService &service = host.core().service();

    core::tree::ParamInfo info;

    // The client: tree, polled values, writes
    Client client(host.core().loop());
    bool ready = false;
    QString failure;
    QObject::connect(&client, &Client::ready, [&] { ready = true; });
    QObject::connect(&client, &Client::failed, [&](const QString &r) { failure = r; });
    client.open("127.0.0.1", service.httpPort());
    pump([&] { return ready || !failure.isEmpty(); }, 12000); // a slow runner (Windows CI): the tree comes after the host info
    if (!ready) std::fprintf(stderr, "client not ready: failure='%s' state=%d name='%s' oscPort=%d http=%d\n", qPrintable(failure), int(client.state()), qPrintable(client.name()), int(client.oscPort()), int(service.httpPort()));
    CHECK(ready && failure.isEmpty());
    CHECK(client.name() == "Fake" && client.oscPort() == service.oscPort());
    CHECK(client.tree().find("/mix/level") != nullptr);

    core::ValueList heard;
    const auto heardNumber = [&] { return heard.empty() ? 0.0 : heard[0].number().value_or(0.0); };
    QObject::connect(&client, &Client::valueChanged, [&](const QString &path, const core::ValueList &v) {
        if (path == "/mix/level") heard = v;
    });
    client.listen("/mix/level");
    pump([&] { return !heard.empty(); });
    CHECK(!heard.empty() && heardNumber() == 0.25);
    level = 1.5; // the device changes it itself
    heard.clear();
    pump([&] { return !heard.empty(); });
    CHECK(!heard.empty() && heardNumber() == 1.5);

    CHECK(client.write("/mix/level", {core::Value(-2.0)}));
    pump([&] { return level == -2.0; });
    CHECK(level == -2.0);
    CHECK(client.write("/mix/on", {core::Value(true)}));
    pump([&] { return on; });
    CHECK(on);
    CHECK(client.write("/show/go", {core::Value(3)}));
    pump([&] { return cue == 3; });
    CHECK(cue == 3);
    // The device's tree changes: the client says so, once
    int changes = 0;
    QObject::connect(&client, &Client::treeChanged, [&] {
        ++changes;
        heard.clear();
    });
    client.refresh();
    pump([&] { return false; }, 300);
    CHECK(changes == 0); // the same tree
    auto extra = std::make_unique<core::tree::Parameter>("extra", "Extra", core::tree::Parameter::Type::Float);
    extra->range(0, 1).bind([] { return core::Value(0.0); }, [](const core::Value &) {});
    tree.add("/mix/extra", std::move(extra));
    client.refresh();
    pump([&] { return changes > 0; });
    CHECK(changes == 1 && client.tree().find("/mix/extra"));
    // refresh() emits treeChanged before fetching ?VALUE for listened paths.
    // Finish that HTTP read before testing the next independent WebSocket push.
    pump([&] { return heardNumber() == -2.0; });
    CHECK(heardNumber() == -2.0);
    // This device says LISTEN (OscService serves the WebSocket): what it changes is pushed, and a node it makes is told with PATH_CHANGED
    CHECK(client.pushes());
    level = 2.5;
    heard.clear();
    tree.changed("/mix/level");
    pump([&] { return !heard.empty(); });
    CHECK(!heard.empty() && heardNumber() == 2.5);
    auto extra2 = std::make_unique<core::tree::Parameter>("extra2", "Extra 2", core::tree::Parameter::Type::Float);
    extra2->range(0, 1).bind([] { return core::Value(0.0); }, [](const core::Value &) {});
    tree.add("/mix/extra2", std::move(extra2));
    pump([&] { return changes > 1; }, 1500); // before the client's own look at the tree (every 3 s), no refresh() asked
    CHECK(changes == 2 && client.tree().find("/mix/extra2"));
    CHECK(!client.write("/nowhere", {core::Value(1)}) && !client.write("/mix/level", {core::Value(1), core::Value(2)}));

    // A control that is a view of the remote parameter
    RemoteSource source(&client);
    for (const QString &type : {QStringLiteral("N"), QStringLiteral("I")}) {
        const QString path = type == "N" ? QStringLiteral("/show/nil") : QStringLiteral("/show/infinitum");
        const core::oscquery::RemoteNode *node = client.tree().find(path.toStdString());
        CHECK(node && node->type == type.toStdString());
        CHECK(source.info(0, path.toStdString(), &info) && info.type == core::tree::ParamInfo::Type::Trigger);
        const int expected = momentaryHits + 1;
        CHECK(source.setValue(0, path.toStdString(), core::Value(1.0)));
        pump([&] { return momentaryHits == expected; });
        CHECK(momentaryHits == expected);
    }
    const auto view = core::controls::forParameter(source, 0, "/mix/level", 0);
    CHECK(view && view->kind == core::controls::Control::Kind::Slider && view->min == -6 && view->max == 6 &&
          view->boundParam == "/mix/level");
    core::controls::Control c = *view;
    CHECK(core::controls::setBound(c, source, 4.0));
    pump([&] { return level == 4.0; });
    CHECK(level == 4.0);
    pump([&] {
        core::controls::fillBound(c, source);
        return c.value == 4.0;
    });
    CHECK(c.value == 4.0);
    CHECK(core::controls::forParameter(source, 0, "/mix/on", 0)->kind == core::controls::Control::Kind::Toggle);

#ifdef PXS_HAS_WEBSOCKETS
    // A device that pushes, as NyxMap does: HOST_INFO says LISTEN and WS_PORT; LISTEN over the WebSocket, values come back as binary OSC
    {
        QWebSocketServer wss("fake", QWebSocketServer::NonSecureMode);
        CHECK(wss.listen(QHostAddress::LocalHost, 0));
        QStringList listened;
        QWebSocket *peer = nullptr;
        QObject::connect(&wss, &QWebSocketServer::newConnection, [&] {
            peer = wss.nextPendingConnection();
            QObject::connect(peer, &QWebSocket::textMessageReceived, [&](const QString &t) {
                const QJsonObject o = QJsonDocument::fromJson(t.toUtf8()).object();
                if (o.value("COMMAND").toString() == "LISTEN") listened << o.value("DATA").toString();
            });
        });
        // The device says its WebSocket is the fake one: the service is started again with that HOST_INFO (on other ports)
        core::net::ServiceOptions says;
        says.announce = false;
        says.extensionsJson = R"({"ACCESS":true,"VALUE":true,"RANGE":true,"LISTEN":true})";
        says.moreJson = "{\"WS_PORT\":" + std::to_string(wss.serverPort()) + "}";
        CHECK(service.start(says));
        Client pushed(host.core().loop());
        bool up = false;
        QObject::connect(&pushed, &Client::ready, [&] { up = true; });
        pushed.open("127.0.0.1", service.httpPort());
        pump([&] { return up && peer && pushed.pushes(); });
        CHECK(up && peer && pushed.pushes());
        core::ValueList got;
        QObject::connect(&pushed, &Client::valueChanged, [&](const QString &path, const core::ValueList &v) {
            if (path != "/mix/level" || v.empty() || v[0].number().value_or(0.0) != 7.0) return;
            // HTTP can complete in the same event-loop turn. Verify the cache at the push notification.
            const core::oscquery::RemoteNode *node = pushed.tree().find(path.toStdString());
            CHECK(node && node->value == v);
            got = v;
        });
        pushed.listen("/mix/level");
        pump([&] { return listened.contains("/mix/level"); });
        CHECK(listened.contains("/mix/level"));
        core::osc::Message m;
        m.address = "/mix/level";
        m.types = "f";
        m.args.emplace_back(7.0f);
        const core::osc::Bytes packet = core::osc::encode(m);
        peer->sendBinaryMessage(QByteArray(reinterpret_cast<const char *>(packet.data()), static_cast<qsizetype>(packet.size())));
        pump([&] { return !got.empty(); });
        CHECK(!got.empty() && got[0].number().value_or(0.0) == 7.0);
    }
#endif

    // A device by its name, not its number
    {
        Client named(host.core().loop());
        bool up = false;
        QObject::connect(&named, &Client::ready, [&] { up = true; });
        named.open("localhost", service.httpPort());
        pump([&] { return up; });
        CHECK(up);
    }

    // An unreachable device fails, once
    Client nobody(host.core().loop());
    QString why;
    QObject::connect(&nobody, &Client::failed, [&](const QString &r) { why = r; });
    nobody.open("127.0.0.1", 1);
    // A runner's network stack may drop the connection to a closed port instead of refusing it (macOS and Windows runners
    // did): the client gives up on its own transfer timeout (5 s), so wait longer than that
    pump([&] { return !why.isEmpty(); }, 8000);
    CHECK(!why.isEmpty() && nobody.state() == Client::State::Failed);

    if (!failures) std::printf("oscclient: ok\n");
    return failures ? 1 : 0;
}
