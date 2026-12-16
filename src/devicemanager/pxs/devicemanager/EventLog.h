// What the Log page shows: a bounded ring of lines, written from any thread at a cost that does not depend on the traffic, read by the
// interface a few times a second.
//  - Every message is its own line: repeats are never merged.
//  - Beyond `maxPerSecond` new lines a second, the others are counted as discarded, not kept.
//  - The oldest lines leave the ring when it is full (counted too).
//  - What is hidden in the page is not even formatted by its producer (wants()).
#pragma once
#include <pxs/core/feed/event_log.h>

#include <QSet>
#include <QString>
#include <QStringList>
#include <atomic>
#include <mutex>
#include <vector>

namespace pxs::devicemanager {

class EventLog
{
public:
    enum Channel { OscIn = 0, OscOut, MidiIn, MidiOut, Keyboard, DmxIn, TimecodeIn, ChannelCount };
    static QString channelName(int channel); // "OSC IN"…

    using Journal = pxs::core::EventLog<QString>;
    using Entry = Journal::Entry;
    using Counters = Journal::Counters;

    explicit EventLog(int capacity = 5000, int maxPerSecond = 20000);
    static EventLog &instance(); // the application's: what it logs itself goes here

    bool wants(int channel) const;
    void setWanted(int channel, bool on);
    // The devices of a channel shown or not, IN and OUT together. "": what no device is for
    void setSourceWanted(int channel, const QString &source, bool on);
    bool sourceWanted(int channel, const QString &source) const;
    // The channel, and one of these devices at least (none named: what no device is for)
    bool wants(int channel, const QStringList &sources) const;

    // Any thread; the names of the devices go before the message. nowMs < 0: the clock now
    void append(int channel, const QString &message, const QStringList &sources = {}, qint64 nowMs = -1);
    void clear() { m_journal.clear(); }

    quint64 generation() const { return m_journal.generation(); } // changes on every change
    std::vector<Entry> entries() const { return m_journal.entries(); } // oldest first
    Counters counters() const { return m_journal.counters(); }

private:
    Journal m_journal;
    mutable std::mutex m_mutex;
    QSet<QString> m_hidden;
    std::atomic<quint32> m_wanted{(1u << ChannelCount) - 1};
};

} // namespace pxs::devicemanager
