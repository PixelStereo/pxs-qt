// What the machine itself does, for an application that shows all of it: the keys, and every MIDI input.
#include <pxs/devicemanager/StandardPages.h>

#include "LogNames.h"

#include <pxs/devicemanager/LogPage.h>

#include <pxs/core/device/routing.h>
#include <pxs/core/midi/ports.h>

#include <pxs/Midi.h>

#include <QCoreApplication>
#include <QHash>
#include <QKeyEvent>
#include <QKeySequence>
#include <QTimer>
#include <memory>
#include <mutex>

namespace pxs::devicemanager {
namespace {

// The names of the MIDI devices on each port, one way
QHash<QString, QStringList> midiSources(const Context &context, Direction direction)
{
    QHash<QString, QStringList> byPort;
    for (const auto *d : context.devices.all()) {
        if (d->kind != Kind::Midi) continue;
        for (const auto &p : d->patches) {
            const auto *e = p.direction == direction ? context.devices.endpoint(p.endpoint) : nullptr;
            if (!e) continue;
            QString port = qs(e->isVirtual() ? pxs::core::device::virtualPortName(*e, direction) : e->midiPort);
            if (port.isEmpty()) // the first port of the machine
                port = pxs::midi::qtNames(direction == Direction::In ? pxs::midi::inputNames() : pxs::midi::outputNames()).value(0);
            QStringList &names = byPort[port];
            if (!names.contains(qs(d->name))) names << qs(d->name);
        }
    }
    return byPort;
}

// Lives with the Log page
class Machine : public QObject
{
public:
    Machine(Context &context, LogPage *page) : QObject(page), m_context(context), m_log(page->log())
    {
        m_listener.setCallback([in = m_in, log = &m_log](const std::string &port, const uint8_t *m, size_t n) {
            const QString name = QString::fromStdString(port);
            QStringList who;
            {
                const std::lock_guard<std::mutex> lock(in->mutex);
                who = in->byPort.value(name);
            }
            if (log->wants(EventLog::MidiIn, who)) log->append(EventLog::MidiIn, name + QStringLiteral(" \u00b7 ") + midiText(m, n), who);
        });
        connect(&m_scan, &QTimer::timeout, this, [this] { m_listener.rescan(); }); // a controller plugged in is heard
        m_scan.start(2000);
        const auto mute = [this] { m_listener.setWanted(!m_context.router.muted(Kind::Midi)); };
        connect(&context.router, &Router::muteChanged, this, mute);
        mute();
        connect(&context.devices, &dev::Devices::changed, this, [this] { readPorts(); });
        readPorts();
        qApp->installEventFilter(this);
    }

protected:
    // The keys, once as they reach a window, however many widgets they then go through
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if ((e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) && o->isWindowType() && m_log.wants(EventLog::Keyboard)) {
            const auto *k = static_cast<QKeyEvent *>(e);
            if (!(k->key() == Qt::Key_unknown && k->text().isEmpty())) {
                const QString name = QKeySequence(k->key() | int(k->modifiers() & ~Qt::KeypadModifier)).toString(QKeySequence::NativeText);
                m_log.append(EventLog::Keyboard, QStringLiteral("%1 = %2%3")
                                 .arg(name.isEmpty() ? QStringLiteral("0x%1").arg(k->key(), 0, 16) : name)
                                 .arg(e->type() == QEvent::KeyPress ? 1 : 0)
                                 .arg(k->isAutoRepeat() ? QStringLiteral(" (auto-repeat)") : QString()));
            }
        }
        return QObject::eventFilter(o, e);
    }

private:
    // Kept apart, as messages come on the MIDI thread
    struct ByPort {
        std::mutex mutex;
        QHash<QString, QStringList> byPort;
    };
    void readPorts()
    {
        auto byPort = midiSources(m_context, Direction::In);
        // What is sent on a virtual port comes back as an input of this machine: named for the device it was sent for
        const auto out = midiSources(m_context, Direction::Out);
        for (auto i = out.constBegin(); i != out.constEnd(); ++i)
            if (!byPort.contains(i.key())) byPort.insert(i.key(), i.value());
        const std::lock_guard<std::mutex> lock(m_in->mutex);
        m_in->byPort = byPort;
    }

    Context &m_context;
    EventLog &m_log;
    std::shared_ptr<ByPort> m_in = std::make_shared<ByPort>();
    QTimer m_scan;
    pxs::core::midi::Listener m_listener; // last: stopped before what its callback reads goes
};

} // namespace

void pages::hearMachine(Context &context, const Manager::Page &log)
{
    auto *page = static_cast<LogPage *>(log.widget);
    page->setProperty("hearsMidi", true); // every input is heard here: not again from the devices
    page->showKeyboard();
    new Machine(context, page);
}

} // namespace pxs::devicemanager
