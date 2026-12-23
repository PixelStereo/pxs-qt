#include "pxs/DmxNet.h"

#include <QNetworkDatagram>
#include <QMetaMethod>
#include <algorithm>
#include <QTimer>
#include <QVariant>
#include <QUuid>

namespace pxs::dmx {

// --- Transmitter --------------------------------------------------------------------------------------------------------

Transmitter::Transmitter(QObject *parent) : QObject(parent), m_cid(QUuid::createUuid().toRfc4122()) {}

bool Transmitter::start(const QNetworkInterface &network, QString *error)
{
    if (!network.isValid() || !network.flags().testFlag(QNetworkInterface::IsUp)) {
        if (error) *error = QStringLiteral("The network interface is unavailable");
        return false;
    }
    QHostAddress local;
    for (const auto &entry : network.addressEntries())
        if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
            local = entry.ip();
            break;
        }
    if (m_socket.state() == QAbstractSocket::BoundState) {
        if (m_network.index() == network.index() && m_socket.localAddress() == local) return true; // already there
        m_socket.close(); // another card: the socket leaves from the one it was bound to otherwise
    }
    m_network = network;
    if (local.isNull() || !m_socket.bind(local, 0)) {
        if (error) *error = QStringLiteral("Could not bind output to the selected interface");
        return false;
    }
    m_socket.setMulticastInterface(network);
    m_socket.setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
    m_socket.setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
    return true;
}

void Transmitter::stop() { m_socket.close(); }

bool Transmitter::send(Frame frame, const QHostAddress &destination, QString *error)
{
    if (!active()) {
        if (error) *error = QStringLiteral("The output is not started");
        return false;
    }
    frame.cid.assign(m_cid.cbegin(), m_cid.cend());
    // Art-Net's sequence runs 1..255 (0 means "not used"); sACN's wraps
    const auto before = m_sequences.find({frame.sacn, frame.universe});
    const quint8 last = before == m_sequences.end() ? 0 : before->second;
    frame.sequence = frame.sacn ? quint8(last + 1) : quint8(last % 255 + 1);
    const auto packet = encode(frame);
    if (packet.empty()) {
        if (error) *error = QStringLiteral("Universe or priority out of range");
        return false;
    }
    m_sequences[{frame.sacn, frame.universe}] = m_sequence = frame.sequence;
    const QHostAddress target = frame.sacn ? QHostAddress(sacnGroup(frame.universe)) : destination;
    const quint16 port = frame.sacn ? m_sacnPort : m_artPort;
    if (m_socket.writeDatagram(reinterpret_cast<const char *>(packet.data()), qint64(packet.size()), target, port) < 0) {
        if (error) *error = m_socket.errorString();
        return false;
    }
    m_lastTarget = target;
    m_lastPort = port;
    return true;
}

bool Transmitter::end(Frame frame, QString *error)
{
    frame.sacn = true;
    frame.terminated = true;
    bool ok = true;
    for (int i = 0; i < 3; ++i) ok = send(frame, {}, error) && ok;
    return ok;
}

// --- Monitor ------------------------------------------------------------------------------------------------------------

Monitor::Monitor(QObject *parent) : QObject(parent)
{
    m_clock.start();
    connect(&m_art, &QUdpSocket::readyRead, this, [this] { drain(&m_art, false); });
    connect(&m_artUnicast, &QUdpSocket::readyRead, this, [this] { drain(&m_artUnicast, false); });
    connect(&m_sacn, &QUdpSocket::readyRead, this, [this] { drain(&m_sacn, true); });
}

bool Monitor::start(const QNetworkInterface &network, QString *error, bool artNet, bool sacn)
{
    if (!network.isValid() || !network.flags().testFlag(QNetworkInterface::IsUp)) {
        if (error) *error = QStringLiteral("The network interface is unavailable");
        return false;
    }
    m_network = network;
    const auto flags = QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint;
    const bool loopback = network.flags().testFlag(QNetworkInterface::IsLoopBack);
    // A specific loopback listener avoids losing local unicast to a more specific listener owned by another lighting application
    const QHostAddress artAddress = loopback ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::AnyIPv4);
    if ((artNet && !m_art.bind(artAddress, m_artPort, flags)) || (sacn && !m_sacn.bind(QHostAddress::AnyIPv4, m_sacnPort, flags))) {
        const QString reason = artNet && m_art.state() != QAbstractSocket::BoundState ? m_art.errorString() : m_sacn.errorString();
        stop();
        if (error) *error = reason;
        return false;
    }
    if (artNet && !loopback)
        for (const auto &entry : network.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                if (!m_artUnicast.bind(entry.ip(), m_artPort, flags))
                    emit problem(QStringLiteral("Local unicast listener unavailable: ") + m_artUnicast.errorString());
                break;
            }
    if (artNet) m_art.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1024 * 1024);
    if (sacn) m_sacn.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1024 * 1024);
    m_stats = {};
    m_sources = pxs::core::dmx::Sources();
    return true;
}

void Monitor::stop()
{
    m_art.close();
    m_artUnicast.close();
    m_sacn.close();
    m_groups.clear();
}

bool Monitor::listenTo(int universe, QString *error)
{
    return listenToUniverses(universe > 0 ? QSet<int>{universe} : QSet<int>{}, error);
}

bool Monitor::listenToUniverses(const QSet<int> &universes, QString *error)
{
    m_universes = universes;
    return followGroups(error);
}

bool Monitor::followGroups(QString *error)
{
    if (m_sacn.state() != QAbstractSocket::BoundState) return true;
    m_syncGroups = m_sources.syncUniverses();
    QSet<int> universes = m_universes;
    for (const int group : m_syncGroups) universes.insert(group);
    for (int old : m_groups - universes) {
        m_sacn.leaveMulticastGroup(QHostAddress(sacnGroup(old)), m_network);
        m_groups.remove(old);
    }
    bool ok = true;
    for (int universe : universes - m_groups) {
        if (m_sacn.joinMulticastGroup(QHostAddress(sacnGroup(universe)), m_network)) m_groups.insert(universe);
        else {
            if (error) *error = QStringLiteral("Could not join multicast group: ") + m_sacn.errorString();
            ok = false;
        }
    }
    return ok;
}

// A line of the log, made only when somebody reads it: an input of the show has no log, and hears thousands of frames a second
template <class Line> void Monitor::say(const Line &line)
{
    if (isSignalConnected(QMetaMethod::fromSignal(&Monitor::logged))) emit logged(line());
}

template <class Cid> static QString cidText(const Cid &cid)
{
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(cid.data()), qsizetype(cid.size())).toHex());
}

void Monitor::prune()
{
    m_sources.prune(elapsed());
    if (m_syncGroups != m_sources.syncUniverses()) followGroups(nullptr);
}

bool Monitor::synchronize(const pxs::core::dmx::Sync &sync, const QHostAddress &from)
{
    const auto universes = m_sources.synchronize(sync, elapsed());
    say([&] {
        QStringList taken;
        for (int universe : universes) taken << QStringLiteral("U%1").arg(universe);
        return QStringLiteral("RX · sACN · sync U%1 · %2 · seq %3 · CID %4 · %5")
            .arg(sync.universe)
            .arg(from.toString())
            .arg(sync.sequence)
            .arg(cidText(sync.cid), taken.isEmpty() ? QStringLiteral("nothing waited") : taken.join(QStringLiteral(", ")));
    });
    ++m_stats.received;
    for (int universe : universes) emit frameReceived(true, universe);
    return true;
}

void Monitor::drain(QUdpSocket *socket, bool sacn)
{
    int budget = 256;
    while (socket->hasPendingDatagrams() && budget--) {
        const QNetworkDatagram d = socket->receiveDatagram();
        if (!d.isValid()) break;
        ingest(d.data(), d.senderAddress(), quint16(d.senderPort()), sacn, d.interfaceIndex());
    }
    // Drain in bounded batches, yielding to the interface and the timers between batches
    if (socket->hasPendingDatagrams() && !m_draining.contains(socket)) {
        m_draining.insert(socket);
        QTimer::singleShot(0, this, [this, socket, sacn] {
            m_draining.remove(socket);
            drain(socket, sacn);
        });
    }
}

bool Monitor::ingest(const QByteArray &data, const QHostAddress &from, quint16 port, bool isSacn, uint interfaceIndex)
{
    ++m_stats.datagrams;
    if (interfaceIndex != 0 && interfaceIndex != uint(m_network.index())) {
        bool local = false;
        for (const auto &entry : m_network.addressEntries())
            if (entry.ip() == from) local = true;
        // Same-machine traffic may be delivered through the loopback interface
        if (from.isLoopback()) local = true;
        if (!local) {
            ++m_stats.otherInterface;
            return false;
        }
    }
    if (pxs::core::dmx::Sync sync;
        isSacn && pxs::core::dmx::decode(reinterpret_cast<const std::uint8_t *>(data.constData()), size_t(data.size()), sync))
        return synchronize(sync, from);
    if (!isSacn)
        if (const auto packet = pxs::core::timecode::artnet::decode(reinterpret_cast<const std::uint8_t *>(data.constData()), size_t(data.size()))) {
            emit logged(QStringLiteral("RX · Art-Net · timecode %1 · %2:%3 · stream %4")
                            .arg(QString::fromStdString(packet->timecode.toString()), from.toString())
                            .arg(port)
                            .arg(packet->stream));
            ++m_stats.received;
            if (!packet->stream) emit timecodeReceived(packet->timecode);
            return true;
        }
    Frame f;
    if (!decode(reinterpret_cast<const std::uint8_t *>(data.constData()), size_t(data.size()), isSacn, f)) {
        ++m_stats.invalid;
        say([&] { return QStringLiteral("RX unsupported · %1:%2 · %3 bytes").arg(from.toString()).arg(port).arg(data.size()); });
        return false;
    }
    const auto isOwn = [&](const Frame &frame) {
        const auto sameCid = [&frame](const QByteArray &mine) {
            return frame.cid.size() == size_t(mine.size()) &&
                   std::equal(frame.cid.begin(), frame.cid.end(), reinterpret_cast<const std::uint8_t *>(mine.constData()));
        };
        bool own = false;
        if (m_transmitter)
            own = isSacn ? sameCid(m_transmitter->cid())
                         : port == m_transmitter->localPort() && m_transmitter->localPort() != 0 && from == m_transmitter->localAddress();
        if (!own && isSacn && !m_ownCid.isEmpty() && sameCid(m_ownCid)) own = true;
        if (!own && m_ownSource) own = m_ownSource(frame, from, port);
        return own;
    };
    const auto result = m_sources.ingest(f, from.toString().toStdString(), port, elapsed(), isOwn, m_ownLabel.toStdString());
    using Outcome = pxs::core::dmx::Sources::Outcome;
    if (result.outcome == Outcome::Terminated) {
        say([&] { return QStringLiteral("RX · sACN · U%1 · %2 · CID %3 · stream terminated").arg(f.universe).arg(from.toString(), cidText(f.cid)); });
        return false;
    }
    if (f.sync && (result.outcome == Outcome::Taken || result.outcome == Outcome::Held) && !m_syncGroups.count(f.sync)) {
        QString error;
        if (!followGroups(&error)) emit problem(error);
    }
    if (result.outcome == Outcome::Held) {
        say([&] {
            return QStringLiteral("RX · sACN · U%1 · %2 · seq %3 · priority %4 · CID %5 · waits for sync U%6")
                .arg(f.universe)
                .arg(from.toString())
                .arg(f.sequence)
                .arg(f.priority)
                .arg(cidText(f.cid))
                .arg(f.sync);
        });
        ++m_stats.received;
        return true;
    }
    if (result.outcome != Outcome::Taken) return false;
    const auto &s = *result.stream;
    say([&] {
        QStringList changes;
        for (int ch : result.firstChanged) changes << QStringLiteral("%1=%2").arg(ch + 1).arg(f.values[size_t(ch)]);
        const QString name = QString::fromStdString(s.frame.name);
        return QStringLiteral("RX · %1 · U%2 · %3%4 · seq %5%6 · %7")
            .arg(isSacn ? "sACN" : "Art-Net")
            .arg(f.universe)
            .arg(QString::fromStdString(s.ip), name.isEmpty() ? QString() : QStringLiteral(" · ") + name)
            .arg(f.sequence)
            .arg(isSacn ? QStringLiteral(" · priority %1 · CID %2").arg(f.priority).arg(cidText(f.cid)) : QString())
            .arg(changes.isEmpty() ? QStringLiteral("unchanged")
                                   : changes.join(QStringLiteral(", ")) +
                                         (result.changed > 8 ? QStringLiteral(" … (%1 changed)").arg(result.changed) : QString()));
    });
    ++m_stats.received;
    if (!s.own) emit frameReceived(isSacn, f.universe);
    return true;
}

QByteArray Monitor::merged(bool sacn, int universe, MergeMode mode, bool externalOnly, bool *liveOut) const
{
    const auto level = m_sources.merged(sacn, universe, mode, externalOnly, elapsed(), liveOut);
    return QByteArray(reinterpret_cast<const char *>(level.data()), qsizetype(level.size()));
}

} // namespace pxs::dmx
