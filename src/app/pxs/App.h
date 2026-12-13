#pragma once

// An application in a few lines, in Qt: pxs-core's app::App (the declared parameters, the animations, the presets, the project file, and
// its network: OSC, OSCQuery, mDNS), run by Qt's loop. Qt only lends its wait: the core says which sockets and which time to wait on
// (App::waitingOn, nextDueMs), a QSocketNotifier per socket and one timer sleep on them, and App::pump() does what is ready. Nothing
// polls: an idle application wakes once per frame of the core's. Nothing here knows a widget: the widgets are
// exposed by Bind.h, or the code declares parameters on core() and reads their handles.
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

#include <map>
#include <memory>

class QSocketNotifier;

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
    // Sleeps on what the core waits on, and again after each pump
    void pump();
    void resync();
    void resyncLater();

    struct Watch {
        std::unique_ptr<QSocketNotifier> read, write;
    };
    core::app::App m_core;
    QTimer m_due;
    std::map<qintptr, Watch> m_watches;
    bool m_serving = false, m_resyncQueued = false;
};

} // namespace pxs
