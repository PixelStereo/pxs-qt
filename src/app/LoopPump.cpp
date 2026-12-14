#include <pxs/LoopPump.h>

#include <QMetaObject>
#include <QSocketNotifier>

#include <iterator>
#include <set>

namespace pxs {

LoopPump::LoopPump(core::net::Loop &loop, QObject *parent) : QObject(parent), m_loop(loop)
{
    m_due.setSingleShot(true);
    m_due.setTimerType(Qt::PreciseTimer);
    connect(&m_due, &QTimer::timeout, this, &LoopPump::pump);
    // Told from inside the loop's own calls (a socket opened, a timer set): look again once they return
    m_loop.onChange([this] { resyncLater(); });
    resync();
}

LoopPump::~LoopPump()
{
    m_loop.onChange({});
    m_due.stop();
    m_watches.clear(); // the notifiers go before the sockets they watch
}

void LoopPump::pump()
{
    m_loop.runOnce(0); // what is ready and what is due: it waits for nothing
    resync();
}

void LoopPump::resyncLater()
{
    if (m_resyncQueued) return;
    m_resyncQueued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_resyncQueued = false;
        resync();
    }, Qt::QueuedConnection);
}

void LoopPump::resync()
{
    std::set<qintptr> wanted;
    for (const auto &interest : m_loop.interest()) {
        const qintptr fd = qintptr(interest.fd);
        wanted.insert(fd);
        Watch &w = m_watches[fd];
        if (!w.read) {
            w.read = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Read, this);
            connect(w.read.get(), &QSocketNotifier::activated, this, &LoopPump::pump);
        }
        if (interest.write && !w.write) {
            w.write = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Write, this);
            connect(w.write.get(), &QSocketNotifier::activated, this, &LoopPump::pump);
        } else if (!interest.write) {
            w.write.reset(); // a socket that can be written is always ready: only watched while it has something to send
        }
    }
    for (auto it = m_watches.begin(); it != m_watches.end();) it = wanted.count(it->first) ? std::next(it) : m_watches.erase(it);

    const int due = m_loop.nextDueMs();
    if (due < 0) m_due.stop();
    else m_due.start(due);
}

} // namespace pxs
