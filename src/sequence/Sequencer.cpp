#include "pxs/Sequencer.h"

#include <QMetaObject>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace pxs {

Sequencer::Sequencer(Host &host, QObject *parent) : QObject(parent), core::sequence::Sequencer(host)
{
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    onChanged = [this] { emit changed(); };
    onPositionChanged = [this] { emit positionChanged(); };
    beforeGo = [this] {
        // A newly started wait must not inherit time since the previous tick.
        if (m_timer.isActive() && anyActive()) tick();
        else m_clock.start();
    };
    onActive = [this] { schedule(); };
}

Sequencer::~Sequencer() = default;

void Sequencer::setTimeScale(double scale)
{
    const double next = std::isfinite(scale) ? std::clamp(scale, 0.0, 100.0) : 1.0;
    if (m_scale == next) return;
    if (m_timer.isActive() && anyActive()) advance(m_clock.tick() * m_scale);
    m_scale = next;
    m_clock.start();
    schedule();
}

void Sequencer::schedule()
{
    const double seconds = nextWake();
    if (seconds < 0 || (m_scale == 0 && seconds > 0)) {
        m_timer.stop();
        return;
    }
    // Timelines may finish outside the sequencer. Fixed waits only need
    // intermediate samples for the progress display, at most 50 per second.
    const int delay = m_scale == 0 ? 50 : seconds == 0 ? 2
        : int(std::clamp(std::ceil(seconds * 1000.0 / m_scale), 1.0, 20.0));
    m_timer.start(delay);
}

void Sequencer::tick()
{
    advance(m_clock.tick() * m_scale);
    schedule();
}

void Sequencer::post(std::function<void(core::sequence::Sequencer &)> command)
{
    if (QThread::currentThread() == thread()) {
        command(*this);
        return;
    }
    QMetaObject::invokeMethod(this, [this, command = std::move(command)] { command(*this); }, Qt::QueuedConnection);
}

} // namespace pxs
