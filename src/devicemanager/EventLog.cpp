#include <pxs/devicemanager/EventLog.h>

#include <QDateTime>

namespace pxs::devicemanager {

static bool isChannel(int channel) { return channel >= 0 && channel < EventLog::ChannelCount; }

QString EventLog::channelName(int channel)
{
    static const char *const names[ChannelCount] = {"OSC IN", "OSC OUT", "MIDI IN", "MIDI OUT", "KEYBOARD", "DMX IN", "TIMECODE"};
    return isChannel(channel) ? QString::fromLatin1(names[channel]) : QString();
}

EventLog::EventLog(int capacity, int maxPerSecond) : m_journal(capacity, maxPerSecond) {}

EventLog &EventLog::instance()
{
    static EventLog log;
    return log;
}

bool EventLog::wants(int channel) const { return isChannel(channel) && (m_wanted.load(std::memory_order_relaxed) >> channel & 1u); }

void EventLog::setWanted(int channel, bool on)
{
    if (!isChannel(channel)) return;
    if (on) m_wanted.fetch_or(1u << channel, std::memory_order_relaxed);
    else m_wanted.fetch_and(~(1u << channel), std::memory_order_relaxed);
}

static QString sourceKey(int channel, const QString &source)
{
    const int protocol = channel == EventLog::OscOut ? EventLog::OscIn : channel == EventLog::MidiOut ? EventLog::MidiIn : channel;
    return QString::number(protocol) + QLatin1Char('/') + source;
}

void EventLog::setSourceWanted(int channel, const QString &source, bool on)
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    if (on) m_hidden.remove(sourceKey(channel, source));
    else m_hidden.insert(sourceKey(channel, source));
}

bool EventLog::sourceWanted(int channel, const QString &source) const
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    return !m_hidden.contains(sourceKey(channel, source));
}

bool EventLog::wants(int channel, const QStringList &sources) const
{
    if (!wants(channel)) return false;
    if (sources.isEmpty()) return sourceWanted(channel, QString());
    for (const QString &source : sources)
        if (sourceWanted(channel, source)) return true;
    return false;
}

void EventLog::append(int channel, const QString &message, const QStringList &sources, qint64 nowMs)
{
    if (!wants(channel, sources)) return;
    if (nowMs < 0) nowMs = QDateTime::currentMSecsSinceEpoch();
    const QString line = sources.isEmpty() ? message : sources.join(QStringLiteral(", ")) + QStringLiteral(" · ") + message;
    m_journal.append(channel, line, nowMs, [](const QString &, const QString &) { return false; });
}

} // namespace pxs::devicemanager
