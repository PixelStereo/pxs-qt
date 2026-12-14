#include <pxs/App.h>

#include <QMetaObject>
#include <QSocketNotifier>

#include <iterator>
#include <set>

namespace pxs {

App::App(const QString &name, core::app::Options options, QObject *parent)
    : QObject(parent), m_core(name.toStdString(), options)
{
    // The sockets and the frames are pxs-core's, on this thread. It says what to wait on and until when; Qt only waits
    m_due.setSingleShot(true);
    m_due.setTimerType(Qt::PreciseTimer);
    connect(&m_due, &QTimer::timeout, this, &App::pump);
    // Told from inside the core's own calls (a socket opened, a timer set): look again once they return
    m_core.onChange([this] { resyncLater(); });
    resync();
}

App::~App()
{
    m_core.onChange({});
    m_due.stop();
    m_watches.clear(); // the notifiers go before the sockets they watch
    if (m_serving) m_core.shutdown();
}

bool App::serve()
{
    m_serving = m_core.start();
    resync();
    return m_serving;
}

void App::pump()
{
    m_core.pump(0); // what is ready and what is due: it waits for nothing
    resync();
}

void App::resyncLater()
{
    if (m_resyncQueued) return;
    m_resyncQueued = true;
    QMetaObject::invokeMethod(this, [this] {
        m_resyncQueued = false;
        resync();
    }, Qt::QueuedConnection);
}

void App::resync()
{
    std::set<qintptr> wanted;
    for (const auto &interest : m_core.waitingOn()) {
        const qintptr fd = qintptr(interest.fd);
        wanted.insert(fd);
        Watch &w = m_watches[fd];
        if (!w.read) {
            w.read = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Read, this);
            connect(w.read.get(), &QSocketNotifier::activated, this, &App::pump);
        }
        if (interest.write && !w.write) {
            w.write = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Write, this);
            connect(w.write.get(), &QSocketNotifier::activated, this, &App::pump);
        } else if (!interest.write) {
            w.write.reset(); // a socket that can be written is always ready: only watched while it has something to send
        }
    }
    for (auto it = m_watches.begin(); it != m_watches.end();) it = wanted.count(it->first) ? std::next(it) : m_watches.erase(it);

    const int due = m_core.nextDueMs();
    if (due < 0) m_due.stop();
    else m_due.start(due);
}

} // namespace pxs
