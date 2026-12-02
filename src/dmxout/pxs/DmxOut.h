#pragma once
// The DMX outputs of an application, the same everywhere: what an output is (its settings, validated and saved as JSON), the universes
// the fixtures are patched in, sent to the network's, and the Sender that streams them on a thread of its own, steadily, whatever the
// application's frame rate. Art-Net and sACN. Settings are modelled on what lighting consoles and QLC+ offer: unicast or the protocol's
// group (Art-Net broadcast, sACN multicast), the network card, a port, a rate, an sACN priority and source name, full or partial frames.
// Universes are numbered from 1 in the application, as in the consoles; the protocol's own numbering (Art-Net from 0, sACN from 1) is
// only in `Output::wireUniverse`. Qt Core and Network.
#include <pxs/Dmx.h>

#include <QHostAddress>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUuid>
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace pxs::dmx {

enum class Protocol { ArtNet, Sacn };
// Unicast: to each address. Group: Art-Net broadcasts on the card's network, sACN sends to each universe's multicast group
enum class Delivery { Unicast, Group };
// Full: 512 channels in every packet. Partial: only the channels the application hands over (its used ones): less traffic, for the
// receivers that take a short frame
enum class Transmission { Full, Partial };

struct Output {
    quint64 id = 0; // the application's: frames are addressed to it
    QString name;
    bool enabled = true;
    Protocol protocol = Protocol::ArtNet;
    Delivery delivery = Delivery::Group;
    QStringList destinations;  // Unicast: IPv4 addresses
    QString interfaceAddress;  // the local IPv4 address to send from (a network card); empty: the system routes
    int port = 0;              // 0: the protocol's (Art-Net 6454, sACN 5568)
    double rate = 40;          // frames per second and universe, 1 to maxRate()
    int priority = 100;        // sACN, 0..200
    QString sourceName = QStringLiteral("pxs"); // sACN
    Transmission transmission = Transmission::Full;

    // A new output of a protocol, with the settings that suit it
    static Output defaults(Protocol protocol);
    int effectivePort() const { return port > 0 ? port : protocol == Protocol::ArtNet ? artNetPort : sacnPort; }
    // The protocol's own numbering: Art-Net counts its universes from 0 (0..32767), sACN from 1 (1..63999)
    int wireUniverse(int universe) const { return protocol == Protocol::ArtNet ? universe - 1 : universe; }
    int firstWireUniverse() const { return protocol == Protocol::ArtNet ? 0 : 1; }
    int highestUniverse() const { return protocol == Protocol::ArtNet ? 32767 : 63999; } // the protocol's last, numbered as it is sent
    double maxRate() const { return protocol == Protocol::ArtNet ? 44 : 120; } // Art-Net's limit; sACN has none, LED pixels want more
    // Why it cannot send, or empty: the rate, priority, port, card and addresses. The Sender opens an output only if this is empty.
    QString validate() const;
    bool operator==(const Output &other) const;
    bool operator!=(const Output &other) const { return !(*this == other); }
    QJsonObject toJson() const;
    static Output fromJson(const QJsonObject &json); // what is missing takes the protocol's default
};

// The universes to send: by output and network universe (as the protocol numbers it), the levels (Partial: as many bytes as channels to
// send; Full: padded)
using Universes = std::map<std::pair<quint64, int>, QByteArray>;
// What the application patches: by output and the application's universe (from 1), 512 levels each
using AppUniverses = std::map<std::pair<quint64, int>, QByteArray>;

// The application's universes onto the enabled outputs they are patched on: each (output, universe) becomes the network universe of
// the output's protocol (`wireUniverse`). A universe the protocol does not have is left out.
Universes toWire(const AppUniverses &frame, const std::vector<Output> &outputs);

struct OutputState {
    enum Level { Off, Ok, Error };
    Level level = Off;
    QString text;        // the error
    quint64 packets = 0; // sent since the output started
    QHostAddress sourceAddress;
    quint16 sourcePort = 0;
};

class Sender
{
public:
    Sender();
    ~Sender();
    Sender(const Sender &) = delete;
    Sender &operator=(const Sender &) = delete;

    // --- Any thread
    // The outputs as they are now (cheap when nothing changed): an output that changed or went off ends its sACN streams
    void follow(const std::vector<Output> &outputs);
    // The latest levels, sent at each output's rate until the next ones; `owned`: for sACN, the channels that are ours (a non-zero
    // byte), which get a per-channel priority about once a second (0xDD), 0 for the others so that a receiver takes them from
    // another source
    void submit(Universes frame, Universes owned = {});
    void stop(); // the sACN streams terminated, the thread joined; follow() starts it again
    OutputState state(quint64 output) const;
    // An sACN source's identity: random, or the application's own to keep it stable between runs
    QUuid cid() const;
    void setCid(const QUuid &cid);
    bool ownsFrame(const Frame &frame, const QHostAddress &from, quint16 port) const;

private:
    struct Link;
    void run();
    void ensureThread();

    QUuid m_cid;
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::vector<Output> m_outputs;                 // (m_mutex)
    std::shared_ptr<const Universes> m_frame;      // (m_mutex)
    std::shared_ptr<const Universes> m_owned;      // (m_mutex)
    std::map<quint64, OutputState> m_states;       // (m_mutex)
    bool m_quit = false;                           // (m_mutex)
    bool m_changed = false;                        // outputs changed (m_mutex)
    std::thread m_thread;
};

} // namespace pxs::dmx
