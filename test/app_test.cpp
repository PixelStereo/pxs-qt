// pxs::App: pxs-core's application, network included, run by Qt's loop
#include <pxs/App.h>
#include <pxs/Bind.h>

#include <SliderField.h>

#include <QApplication>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <cmath>
#include <cstdio>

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
    // a widget exposed in one line is in the same tree
    QCheckBox on;
    pxs::bindToggle(app.tree(), "/on", &on);
    CHECK(app.tree().find("/on") != nullptr && app.tree().find("/level") != nullptr);
    return failures ? 1 : 0;
}
