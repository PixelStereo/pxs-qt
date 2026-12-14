// pxs::App: pxs-core's application, network included, run by Qt's loop
#include <pxs/App.h>
#include <pxs/Bind.h>

#include <SliderField.h>

#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QUdpSocket>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication qt(argc, argv);
    pxs::core::app::Options options;
    options.localOnly = true;
    pxs::App app("Test", options);
    auto &level = app.core().number("/level", 0, 0, 1);
    CHECK(app.serve());
    CHECK(app.oscPort() != 0 && app.httpPort() != 0);
    // the loop pumps the frames and steps the animations: a ramp of a tenth of a second ends
    app.core().ramp("/level", 0, 1, 0.1);
    wait(400);
    CHECK(std::fabs(level.value() - 1) < 1e-6);
    // a datagram reaches the core through Qt's wait on its socket, not through a timer that polls
    {
        QByteArray osc("/level\0\0,f\0\0", 12);
        const float quarter = 0.25f;
        quint32 bits;
        std::memcpy(&bits, &quarter, 4);
        for (int shift = 24; shift >= 0; shift -= 8) osc.append(char((bits >> shift) & 0xff));
        QUdpSocket sender;
        sender.writeDatagram(osc, QHostAddress::LocalHost, app.oscPort());
        for (int i = 0; i < 100 && std::fabs(level.value() - 0.25) > 1e-6; ++i) wait(10);
        CHECK(std::fabs(level.value() - 0.25) < 1e-6);
    }
    // nothing polls: an idle application wakes about once per frame of the core's (60 a second), not every few milliseconds
    {
        auto *dispatcher = QAbstractEventDispatcher::instance();
        int wakeups = 0;
        const auto counting = QObject::connect(dispatcher, &QAbstractEventDispatcher::awake, [&] { ++wakeups; });
        wait(1000);
        QObject::disconnect(counting);
        std::printf("  idle wake-ups in a second: %d\n", wakeups);
        CHECK(wakeups < 150);
    }
    // a widget exposed in one line is in the same tree
    QCheckBox on;
    pxs::bindToggle(app.tree(), "/on", &on);
    CHECK(app.tree().find("/on") != nullptr && app.tree().find("/level") != nullptr);
    return failures ? 1 : 0;
}
