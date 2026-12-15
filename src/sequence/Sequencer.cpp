#include "pxs/Sequencer.h"

#include <QMetaObject>
#include <QThread>

#include <algorithm>
#include <cmath>

namespace pxs {

Sequencer::Sequencer(Host &host, QObject *parent) : QObject(parent), core::sequence::Sequencer(host)
{
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(2); // a wait ends within ~2 ms of its time
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    onChanged = [this] { emit changed(); };
    onPositionChanged = [this] { emit positionChanged(); };
    onActive = [this] {
        if (m_timer.isActive()) return;
        m_clock.start(); // the time since the GO is already in the runs: the clock counts from now
        m_timer.start();
    };
}

Sequencer::~Sequencer() = default;

void Sequencer::setTimeScale(double scale)
{
    const double next = std::isfinite(scale) ? std::clamp(scale, 0.0, 100.0) : 1.0;
    if ((next == 0) != (m_scale == 0)) {
        // Keep checking external completions during a pause, without a 2 ms wake-up.
        m_timer.setInterval(next == 0 ? 50 : 2);
        m_clock.start();
    }
    m_scale = next;
}

void Sequencer::tick()
{
    // The time that really went by (a monotonic clock): a tick that came late is caught up at once, the waits do not drift with the timer's
    // own lateness
    const double dt = m_clock.tick() * m_scale;
    advance(dt);
    if (!anyActive()) m_timer.stop();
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
