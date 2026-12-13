#pragma once

// An application in a few lines, in Qt: pxs-core's app::App (the declared parameters, the animations, the presets, the project file, and
// its network: OSC, OSCQuery, mDNS), run by Qt's loop. The only thing added is the clock: a timer calls App::pump(), which does what the
// sockets have ready and the frames that are due. Nothing here knows a widget: the widgets are exposed by Bind.h, or the code declares
// parameters on core() and reads their handles.
//
//     QApplication qt(argc, argv);
//     pxs::App app("Lights");
//     auto &level = app.core().number("/mix/level", 0.5, 0, 1);
//     app.core().oscillate("/mix/level", 4, 0.2, 0.8);
//     app.serve();                                  // OSC, OSCQuery, announced
//     return qt.exec();
//
// All on the GUI thread, which owns the tree.

#include <pxs/core/app/app.h>

#include <QObject>
#include <QString>
#include <QTimer>

namespace pxs {

class App : public QObject {
    Q_OBJECT
public:
    explicit App(const QString &name, core::app::Options options = {}, QObject *parent = nullptr);
    ~App() override;

    core::app::App &core() { return m_core; }
    core::tree::Tree &tree() { return m_core.tree(); }

    // Open the network (the ports are core()'s Options). False when it could not.
    bool serve();
    quint16 oscPort() const { return m_core.oscPort(); }
    quint16 httpPort() const { return m_core.httpPort(); }

private:
    core::app::App m_core;
    QTimer m_pump;
    bool m_serving = false;
};

} // namespace pxs
