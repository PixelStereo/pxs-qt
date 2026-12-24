#include "pxs/DmxNet.h"

#include <QMetaMethod>
#include <algorithm>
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

Monitor::Monitor(pxs::core::net::Loop &loop, QObject *parent) : QObject(parent), m_core(loop)
{
    m_core.own = [this](const Frame &frame, const pxs::core::net::Address &from) { return isOwn(frame, from); };
    m_core.frame = [this](bool sacn, int universe) { emit frameReceived(sacn, universe); };
    m_core.timecode = [this](const pxs::core::timecode::Timecode &timecode) { emit timecodeReceived(timecode); };
    m_core.problem = [this](const std::string &text) { emit problem(QString::fromStdString(text)); };
}

// A line of the log is made only when somebody reads it: an input of the show has no log, and hears thousands of frames a second
void Monitor::connectNotify(const QMetaMethod &signal)
{
    if (signal == QMetaMethod::fromSignal(&Monitor::logged) && !m_core.logged)
        m_core.logged = [this](const std::string &line) { emit logged(QString::fromStdString(line)); };
}

bool Monitor::start(const QNetworkInterface &network, QString *error, bool artNet, bool sacn)
{
    pxs::core::net::DmxReceiver::Options options;
    if (network.isValid() && network.flags().testFlag(QNetworkInterface::IsUp))
        for (const auto &entry : network.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol) {
                options.interfaceAddress = entry.ip().toString().toStdString();
                break;
            }
    options.artNet = artNet;
    options.sacn = sacn;
    options.artNetPort = m_artPort;
    options.sacnPort = m_sacnPort;
    std::string why;
    if (m_core.open(options, &why)) return true;
    if (error) *error = QString::fromStdString(why);
    return false;
}

bool Monitor::listenTo(int universe, QString *error)
{
    return listenToUniverses(universe > 0 ? QSet<int>{universe} : QSet<int>{}, error);
}

bool Monitor::listenToUniverses(const QSet<int> &universes, QString *error)
{
    std::string why;
    if (m_core.listen({universes.begin(), universes.end()}, &why)) return true;
    if (error) *error = QString::fromStdString(why);
    return false;
}

bool Monitor::ingest(const QByteArray &data, const QHostAddress &from, quint16 port, bool sacn)
{
    return m_core.ingest(reinterpret_cast<const std::uint8_t *>(data.constData()), std::size_t(data.size()), {from.toIPv4Address(), port}, sacn);
}

bool Monitor::isOwn(const Frame &frame, const pxs::core::net::Address &from) const
{
    const auto sameCid = [&frame](const QByteArray &mine) {
        return frame.cid.size() == size_t(mine.size()) &&
               std::equal(frame.cid.begin(), frame.cid.end(), reinterpret_cast<const std::uint8_t *>(mine.constData()));
    };
    const QHostAddress address(from.ip);
    if (m_transmitter && (frame.sacn ? sameCid(m_transmitter->cid())
                                     : from.port && from.port == m_transmitter->localPort() && address == m_transmitter->localAddress()))
        return true;
    if (frame.sacn && !m_ownCid.isEmpty() && sameCid(m_ownCid)) return true;
    return m_ownSource && m_ownSource(frame, address, from.port);
}

QByteArray Monitor::merged(bool sacn, int universe, MergeMode mode, bool externalOnly, bool *liveOut) const
{
    const auto level = m_core.merged(sacn, universe, mode, externalOnly, liveOut);
    return QByteArray(reinterpret_cast<const char *>(level.data()), qsizetype(level.size()));
}

} // namespace pxs::dmx
