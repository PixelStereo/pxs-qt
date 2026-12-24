#pragma once
// DMX on the network, above the frames of Dmx.h: a Monitor that listens to Art-Net and sACN and keeps what every source sends,
// the merge of those sources into the level of a universe (sACN priority first, then HTP or LTP), and a Transmitter that sends
// a universe and tells the Monitor which frames are the application's own. Qt Core and Network.
#include "Dmx.h"

#include <pxs/core/net/dmx_receiver.h>

#include <QHostAddress>
#include <QNetworkInterface>
#include <QObject>
#include <QSet>
#include <QUdpSocket>
#include <functional>
#include <map>
#include <string>
#include <utility>

namespace pxs::dmx {

using MergeMode = pxs::core::dmx::MergeMode; // HTP: highest level wins; LTP: last source to change a channel wins

// What one source sends, kept by pxs-core (the streams, their merge and the packets that come late are its)
using Stream = pxs::core::dmx::Stream;

class Transmitter : public QObject
{
    Q_OBJECT
public:
    explicit Transmitter(QObject *parent = nullptr);
    void setPorts(quint16 artNet, quint16 sacn) { m_artPort = artNet; m_sacnPort = sacn; }
    QByteArray cid() const { return m_cid; } // an sACN source's identity; random until set
    void setCid(const QByteArray &cid) { m_cid = cid.left(16); }
    // Binds to the interface's first IPv4 address (multicast out of that interface, TTL 1, looped back to this machine)
    bool start(const QNetworkInterface &network, QString *error);
    void stop();
    bool active() const { return m_socket.state() == QAbstractSocket::BoundState; }
    // Art-Net: to `destination` (unicast or broadcast). sACN: to the universe's multicast group. The sequence number is
    // the Transmitter's, one count for each universe; the CID is set here. A terminated sACN frame ends the stream (sent three times by `end`).
    bool send(Frame frame, const QHostAddress &destination, QString *error);
    bool end(Frame frame, QString *error); // sACN: the stream of that universe stops
    quint8 lastSequence() const { return m_sequence; } // the number of the last frame sent
    QHostAddress lastTarget() const { return m_lastTarget; }
    quint16 lastPort() const { return m_lastPort; }       // where the last frame went
    QHostAddress localAddress() const { return m_socket.localAddress(); }
    quint16 localPort() const { return m_socket.localPort(); }

private:
    QUdpSocket m_socket;
    QNetworkInterface m_network;
    QByteArray m_cid;
    std::map<std::pair<bool, int>, quint8> m_sequences; // by protocol (sACN) and universe
    quint8 m_sequence = 0;                              // the last one sent
    quint16 m_artPort = artNetPort, m_sacnPort = sacnPort;
    QHostAddress m_lastTarget;
    quint16 m_lastPort = 0;
};

// pxs-core's net::DmxReceiver, with Qt's signals and types: its sockets are on the loop the application runs (pxs::LoopPump, or
// pxs::App's own), which outlives it
class Monitor : public QObject
{
    Q_OBJECT
public:
    explicit Monitor(pxs::core::net::Loop &loop, QObject *parent = nullptr);
    void setPorts(quint16 artNet, quint16 sacn) { m_artPort = artNet; m_sacnPort = sacn; }
    // The Transmitter whose frames are the application's own: its CID, or its address and port, mark a stream `own`
    void setTransmitter(const Transmitter *transmitter) { m_transmitter = transmitter; }
    // An application that sends sACN by itself: its CID marks its streams as its own (an sACN source's identity)
    void setOwnCid(const QByteArray &cid) { m_ownCid = cid; }
    using OwnSource = std::function<bool(const Frame &, const QHostAddress &, quint16)>;
    void setOwnSource(OwnSource source) { m_ownSource = std::move(source); }
    // The name an own stream goes by in the source list and the log ("<application> output")
    void setOwnLabel(const QString &label) { m_core.ownLabel = label.toStdString(); }

    // Listens on that interface's first IPv4 address, to the broadcasts too. Several applications can share the ports. False with
    // the reason when a port cannot be used
    bool start(const QNetworkInterface &network, QString *error, bool artNet = true, bool sacn = true);
    void stop() { m_core.close(); }
    bool listening() const { return m_core.isOpen(); }
    // The sACN universe to receive (its multicast group is joined, the one before is left; 0: none). The groups the sources name for
    // their Sync packets are joined by themselves
    bool listenTo(int sacnUniverse, QString *error);
    bool listenToUniverses(const QSet<int> &universes, QString *error);
    bool listensToUniverse(int universe) const { return m_core.listensTo(universe); }
    QString artNetAddress() const { return QHostAddress(m_core.artNet().ip).toString(); }

    const std::map<std::string, Stream> &streams() const { return m_core.sources().streams(); }
    qint64 elapsed() const { return m_core.now(); }
    static constexpr qint64 staleMs = pxs::core::dmx::Sources::kStaleMs;   // a stream not heard for that long is not live
    static constexpr qint64 forgetMs = pxs::core::dmx::Sources::kForgetMs; // not heard for that long: forgotten
    static constexpr int maxStreams = int(pxs::core::dmx::Sources::kMaxStreams);
    bool live(const Stream &stream) const { return m_core.sources().live(stream, elapsed()); }
    void prune() { m_core.prune(); } // forgets the old streams

    // The level of a universe as the sources that are live make it: sACN priority first (only the highest priority's sources
    // count), then HTP or LTP. Empty without a live source; `live` says whether there is one. `externalOnly` leaves out the
    // application's own.
    QByteArray merged(bool sacn, int universe, MergeMode mode, bool externalOnly, bool *live = nullptr) const;

    using Stats = pxs::core::net::DmxReceiver::Stats;
    Stats stats() const { return m_core.stats(); }

    // One datagram, as the sockets give it (public for tests). True when it was taken in: now, or once its Sync packet comes (sACN)
    bool ingest(const QByteArray &data, const QHostAddress &from, quint16 port, bool sacn);

signals:
    void logged(const QString &line); // one line for the application's log: "RX · Art-Net · U0 · 192… · seq 3 · 1=255"
    void problem(const QString &text); // something that does not stop it (a local unicast listener unavailable…)
    void frameReceived(bool sacn, int universe); // an external stream was updated
    void timecodeReceived(const pxs::core::timecode::Timecode &timecode); // Art-Net's, of the master stream

protected:
    void connectNotify(const QMetaMethod &signal) override;

private:
    bool isOwn(const Frame &frame, const pxs::core::net::Address &from) const;
    pxs::core::net::DmxReceiver m_core;
    quint16 m_artPort = artNetPort, m_sacnPort = sacnPort;
    const Transmitter *m_transmitter = nullptr;
    QByteArray m_ownCid;
    OwnSource m_ownSource;
};

} // namespace pxs::dmx
