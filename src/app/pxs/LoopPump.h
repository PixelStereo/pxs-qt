#pragma once

// pxs-core's net::Loop run by Qt's loop. Qt only lends its wait: the Loop says which sockets and which time to wait on
// (Loop::interest, nextDueMs), a QSocketNotifier per socket and one timer sleep on them, and Loop::runOnce(0) does what is ready.
// Nothing polls: with no timer due and no packet, the application sleeps. All on the thread that made the Loop.
//
//     pxs::core::net::Loop loop;
//     pxs::LoopPump pump(loop);
//     pxs::core::net::OscService service(loop, tree, "Name");
//     service.start();
//     return qt.exec();
//
// pxs::App is this and a core::app::App; use LoopPump alone for a tree and a service of one's own.

#include <pxs/core/net/loop.h>

#include <QObject>
#include <QTimer>

#include <map>
#include <set>
#include <memory>

class QSocketNotifier;

namespace pxs {

class LoopPump : public QObject {
    Q_OBJECT
public:
    // `loop` outlives the pump, and the pump is made on the loop's thread
    explicit LoopPump(core::net::Loop &loop, QObject *parent = nullptr);
    ~LoopPump() override;

    // Look again at what the loop waits on: after a call that opened or closed a socket, or set a timer, from outside a callback of the loop
    // (the loop's own onChange does it from inside)
    void resync();

private:
    void pump();
    void forget(const std::set<qintptr> &wanted); // retires the notifiers of the others
    void drop(); // the notifiers of the sockets the loop no longer watches
    void resyncLater();

    struct Watch {
        std::unique_ptr<QSocketNotifier> read, write;
    };
    core::net::Loop &m_loop;
    QTimer m_due;
    std::map<qintptr, Watch> m_watches;
    bool m_resyncQueued = false;
};

} // namespace pxs
