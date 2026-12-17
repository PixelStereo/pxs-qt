#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>

#include <QtWidgets>
#include <pxs/Scenario.h>
#include <pxs/DeviceTargetMenu.h>
#include <pxs/LoopPump.h>
#include <pxs/devicemanager/OscQueryView.h>
#include <pxs/devicemanager/Pages.h>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    pxs::core::net::Loop loop;
    pxs::LoopPump pump(loop);
    pxs::devices::Devices devices(loop, "Load");
    pxs::devicemanager::Context context(devices, "Load");
    pxs::scenario::Scenario scenario(context);
    std::unique_ptr<QWidget> panel(scenario.parameterView());
    panel->show();
    int requests = 0;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return 77;
    QByteArray tree = R"({"FULL_PATH":"/","CONTENTS":{)";
    for (int i = 0; i < 20000; ++i) {
        if (i) tree += ',';
        const auto key = QByteArray::number(i);
        tree += "\"" + key + R"(":{"FULL_PATH":"/)" + key + R"(","ACCESS":3,"TYPE":"f","VALUE":[1]})";
    }
    tree += "}}";
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &tree, &requests] {
            if (!socket->peek(8192).contains("\r\n\r\n")) return;
            const auto request = socket->readAll();
            QByteArray body;
            if (request.contains("HOST_INFO")) body = R"({"NAME":"Load test","OSC_PORT":9001,"EXTENSIONS":{}})";
            else if (request.contains("VALUE")) body = R"({"VALUE":[1]})";
            else { ++requests; body = tree; }
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });
    pxs::devicemanager::OscQueryPage page(context);
    page.resize(850, 500);
    page.show();
    const auto id = page.addServer(QStringLiteral("127.0.0.1:%1").arg(server.serverPort()));
    page.refresh();
    page.select(id);
    auto *view = page.findChild<pxs::devicemanager::OscQueryView *>();
    if (!view) return 1;
    auto *treeView = view->findChild<QTreeWidget *>();
    auto *combo = panel->findChild<QComboBox *>();
    auto *table = panel->findChild<QTreeView *>();
    QTimer heartbeat;
    QElapsedTimer elapsed;
    elapsed.start();
    qint64 last = 0, longest = 0;
    int step = 0;
    QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] {
        const auto now = elapsed.elapsed();
        longest = qMax(longest, now - last);
        last = now;
        if (now > 20000 || longest > 2000) {
            qWarning() << "Load failure at step" << step << "longest GUI interval" << longest;
            return app.exit(1);
        }
        if (!view->loaded() || combo->count() == 0) return;
        if (step == 0) {
            if (treeView->topLevelItemCount() != 128 || requests != 1) return app.exit(2);
            combo->setCurrentIndex(0);
            const auto snapshot = devices.parameterSnapshot(id);
            if (snapshot->size() != 20000 || snapshot != devices.parameterSnapshot(id)) return app.exit(3);
            QMenu menu;
            pxs::devices::addDeviceTargets(&menu, devices, &menu, [](quint64, const pxs::ParamInfo &) {});
            if (menu.findChildren<QAction *>().size() > 10 || table->model()->rowCount() != 20000) return app.exit(4);
            view->findChild<QPushButton *>("nextPage")->click();
            if (treeView->topLevelItemCount() != 128) return app.exit(5);
            panel->findChild<QLineEdit *>()->setText("/19999");
            view->findChild<QLineEdit *>("search")->setText("/19999");
            ++step;
        } else if (step == 1 && treeView->topLevelItemCount() == 1 && table->model()->rowCount() == 1) {
            if (!view->select("/19999") || !view->editorAt("/19999")) return app.exit(6);
            page.hide();
            ++step;
        } else if (step == 2) {
            page.show();
            qInfo() << "20000 paths, longest event loop interval (ms)" << longest;
            app.exit(requests == 1 ? 0 : 7);
        }
    });
    heartbeat.start(10);
    return app.exec();
}
