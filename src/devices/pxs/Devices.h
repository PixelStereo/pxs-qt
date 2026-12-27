#pragma once
// The devices an application drives or reads, and the endpoints they are patched on, the same in every application. pxs-core's model
// (the logic: pxs/core/device/device.h) with its transport:
//   Endpoint  a point of the transport: an OSC host and port, an OSCQuery server (found on the network, or added by its address), a MIDI
//             port, an audio device, a DMX output (its settings are the application's: the output is the same id). No direction.
//   Device    what is driven or read: an OSC namespace, a MIDI instrument, a DMX fixture (one circuit, or several), an OSCQuery namespace,
//             a timecode. It is patched on endpoints, IN or OUT (the patch's direction).
// The transport is opened here: OSCQuery clients and discovery, UDP, MIDI ports, and the DMX universes that the outputs send
// (`dmxUniverses`). MIDI, OSC and DMX inputs are opened when a device is patched on them.
// A virtual MIDI endpoint (pxs-core's kVirtualMidiPort) is the application's own pair of ports, made here for others to see: its input
// and its output are shared with whatever else uses ports of those names (the timecode's MTC), so that each exists once.
// What is missing (a server that restarts, a controller that is unplugged, a network card, a host that is not up yet) is looked for again
// every two seconds, and taken back when it is there: changed() says so, and says nothing while nothing changes.
#include <pxs/DmxOut.h>
#include <pxs/Parameter.h>
#include <pxs/core/value.h>
#include <pxs/core/device/device.h>
#include <pxs/core/device/dmx_board.h>
#include <pxs/core/device/routing.h>
#include <pxs/core/device/store.h>

#include <QByteArray>
#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <pxs/core/timecode/timecode.h>

#include <QStringList>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace pxs::oscquery {
class Client;
} // namespace pxs::oscquery

namespace pxs::core::mdns {
struct Device;
}
namespace pxs::core::net {
class Discovery;
class Loop;
} // namespace pxs::core::net

namespace pxs::dmx { class Monitor; }

namespace pxs::devices {

using Device = pxs::core::device::Device;
using Endpoint = pxs::core::device::Endpoint;
using Address = pxs::core::device::Address;
using Kind = pxs::core::device::Kind;
using Direction = pxs::core::device::Direction;
using Patch = pxs::core::device::Patch;

// "host:port" as it is shown and typed; an IPv6 address is in brackets, "[::1]:9000"
QString hostPort(const QString &host, int port);
struct HostPort { QString host; int port = 0; }; // empty, 0: not said
std::optional<HostPort> parseHostPort(const QString &typed); // "host:port", a host alone, a port alone; none: not a port

class Receivers;
class Transports;
struct SendState;

class Devices : public QObject
{
    Q_OBJECT
public:
    // `loop`: pxs-core's network loop, which the application runs (pxs::LoopPump, or pxs::App's own): what is found on the network arrives
    // through it, and it outlives the Devices. `selfName`: what the application itself is called here (nameOf(0)). What it announces through
    // pxs-core is never offered as a server; `selfPort`: the port of an announcement made by other means
    explicit Devices(pxs::core::net::Loop &loop, const QString &selfName = {}, quint16 selfPort = 0, QObject *parent = nullptr);
    ~Devices() override;

    // The devices and the endpoints as pxs-core's patching and routing see them: every change they make is made here, with its transport
    pxs::core::device::Store &store() { return *m_store; }
    const pxs::core::device::Store &store() const { return *m_store; }
    // What is muted: nothing of a muted kind is sent, from here or through the router. A device is sent to on every endpoint it is patched
    // on in that direction (that is online), not on the first only
    const pxs::core::device::Mute &mute() const { return m_mute; }
    void setMuted(Kind kind, bool muted);

    void startDiscovery(); // the OSCQuery servers of the network come and go
    pxs::core::net::Loop &loop() const { return m_loop; } // the one it was given: what else wants a client of a device takes it too
    pxs::core::net::Discovery *discovery() const { return m_discovery.get(); } // null before startDiscovery(); its found / lost are what tests call
    void setOwnOscPort(quint16 port); // reserve the application's UDP port for its OSC server

    // The application's own MIDI: a virtual endpoint "<name> Midi" (its ports "<name> Midi In" and "<name> Midi Out") and a MIDI device
    // "<name>" patched IN and OUT on it. Made once for a show: a show that had them keeps them as they were left (unpatched, renamed,
    // removed). Call it at start; a show read afterwards gets them if it never had them. Its id, 0: none
    quint64 setApplicationMidi(const QString &name);
    quint64 applicationMidiDevice() const;
    // Keep these found devices visible while absent: the holders the application still uses, which pxs-core collects
    // (interaction::referencedHolders of its interactions and graph, animation::referencedHolders of its animations)
    void setReferencedDevices(std::set<quint64> ids);

    // ---- endpoints: IN then OUT, by kind and name
    std::vector<const Endpoint *> endpoints() const;
    const Endpoint *endpoint(quint64 id) const;
    // It carries values: an OSC out whose host is resolved, an OSCQuery server whose namespace is read, a MIDI port that is open, a
    // DMX output. Use the directional overload to check a particular patch.
    bool endpointOnline(quint64 id) const;
    bool endpointOnline(quint64 id, Direction direction) const;
    bool patchOnline(const Patch &patch) const;
    QString endpointStatus(quint64 id) const;
    quint64 addEndpoint(Endpoint endpoint); // made by hand; its id
    bool setEndpoint(const Endpoint &endpoint); // edits one made by hand (its id): false: none, or not made by hand
    void removeEndpoint(quint64 id);        // made by hand; the devices patched on it lose that patch
    void refreshEndpoint(quint64 id);       // read again (OSCQuery), resolved again (OSC), its port opened again (MIDI)

    // The audio devices of the machine, inputs or outputs, by name: the host lists them (its audio library). Empty without one
    using AudioLister = std::function<QStringList(bool inputs)>;
    void setAudioLister(AudioLister lister) { m_audioLister = std::move(lister); }
    QStringList audioDeviceNames(bool inputs) const { return m_audioLister ? m_audioLister(inputs) : QStringList{}; }

    // The application's DMX outputs. Each is an OUT endpoint: its id is `dmxEndpointOf(output)`, a range of its own, so that it never
    // takes the id of a device. An output that goes takes its endpoint with it; the devices patched on it are offline until it is back
    // Saved with the devices. Edited here (the Ports page), or by the host
    void setDmxOutputs(const std::vector<pxs::dmx::Output> &outputs);
    const std::vector<pxs::dmx::Output> &dmxOutputs() const;
    // The state of an output as its sender reports it (the host's sender): shown by the page of the output
    using DmxStateSource = std::function<pxs::dmx::OutputState(quint64)>;
    void setDmxStateSource(DmxStateSource source) { m_dmxState = std::move(source); }
    // The host's sender, used to identify looped-back DMX. The sender must outlive reception.
    void setDmxSender(const pxs::dmx::Sender *sender) { m_dmxSender = sender; }
    // A frame heard that the host's own sender sent (looped back on the network): false without a sender
    bool ownsDmxFrame(const pxs::dmx::Frame &frame, const QHostAddress &from, quint16 port) const { return m_dmxSender && pxs::dmx::ownsFrame(*m_dmxSender, frame, from, port); }
    pxs::dmx::OutputState dmxOutputState(quint64 output) const { return m_dmxState ? m_dmxState(output) : pxs::dmx::OutputState{}; }
    static constexpr quint64 kDmxEndpointBase = pxs::core::device::kDmxEndpointBase;
    static quint64 dmxEndpointOf(quint64 output) { return pxs::core::device::dmxEndpointOf(output); }
    // An id for a new output: past every output there, every output a patch still names (a fixture whose output was deleted stays patched
    // on it, offline), and every id this one has handed out. A deleted output's id is not given to another; undo gives it back to its own
    quint64 nextDmxOutputId() const;
    static quint64 outputOf(quint64 endpoint) { return pxs::core::device::outputOf(endpoint); }

    // ---- devices
    std::vector<const Device *> all() const; // every device, by kind and name
    const Device *find(quint64 id) const;
    QString nameOf(quint64 id) const; // the application's name for 0; "" for none
    // It can be sent to: every patch of a DMX fixture exists, an OSC or MIDI device is patched on an online endpoint, an OSCQuery one
    // reads its namespace
    bool online(quint64 id) const;
    QString status(quint64 id) const; // why it is not online, or what it is ("12 addresses", "Universe 1, channels 10–11")

    // Made by hand. A name already taken gets " 2", " 3"… An OSCQuery device is made from its server: see addOscQuery
    quint64 add(Kind kind);
    quint64 add(Device device);
    quint64 addOscQuery(const QString &host, quint16 httpPort);
    // Edits a device made by hand (by its id): what it is, its addresses, its patches. False: no such device, or not made by hand
    bool set(const Device &device);
    // One more address on a device made by hand, declared where it is used (the menus of targets and sources) instead of in the manager
    // first. An OSC device takes a path, a tag and a range; a MIDI device a message. False, with `why`: no such device, one not made by
    // hand, an OSCQuery or timecode device (their values are read from the server or are the time: nothing is kept), a path the device
    // already has, or an address that does not hold (its path, its channel or its number out of range)
    bool addAddress(quint64 device, const Address &address, QString *why = nullptr);
    void remove(quint64 id); // only devices made by hand
    void refresh(quint64 id);

    // The values a device takes: an OSCQuery device has writable numeric nodes, the others their addresses
    std::vector<ParamInfo> params(quint64 id) const;
    // Immutable snapshots can outlive a reconnect or an open parameter picker.
    std::shared_ptr<const std::vector<ParamInfo>> parameterSnapshot(quint64 id) const;
    std::shared_ptr<oscquery::Client> queryClient(quint64 endpoint) const;
    bool value(quint64 id, const QString &path, double *v) const; // the last one known (read from the device, or sent)
    // The values of OSCQuery devices, asked of them now, for value() to say what they hold: the last one known may be old, a console is
    // moved by its own hands too. `done` says those that did not come; at once when none is to be asked (another kind of device)
    using Parameter = std::pair<quint64, QString>;
    void readValues(const std::vector<Parameter> &wanted, std::function<void(const std::set<Parameter> &missing)> done);
    // Sends a value in the device's units. Sent again only when it changed (DMX: written in its universes, streamed by the outputs). An
    // OSCQuery device may have been moved by others since: the same value is held back only while it is repeated without a pause (a
    // timeline that rests on it), and asked for again later it is sent
    // `always`: sent even when it is the same as the last one (an event fires: each time it fires).
    // False: no such device or address, or it cannot be reached now
    bool send(quint64 id, const QString &path, double value, bool always = false);
    // To an OSC endpoint, at any path, as `type` says (f, d, i, h, T): the address does not need to be declared
    bool sendTo(quint64 endpoint, const QString &path, char type, double value);
    // MIDI messages to one port, as they are; false: it is not open, or MIDI is muted
    bool sendMidi(quint64 endpoint, const std::vector<pxs::core::midi::Bytes> &messages);
    // A discrete event to a device's address: its typed arguments, as they are (a string, a blob, three floats, an integer, a float…),
    // sent each time, never scaled nor held back because it is the same. OSC and OSCQuery only; false otherwise, or when it cannot be sent
    bool sendEvent(quint64 id, const QString &path, const std::vector<pxs::core::Value> &args);
    int sent() const { return m_sent; } // messages sent since the start (shown)

    // Why a device cannot be patched like this, or empty: a DMX fixture on a DMX output, a MIDI device on a MIDI port, an OSC device on
    // an OSC endpoint, a universe that the protocol of its output has. An output that is not there yet is not a problem: the device is
    // offline until it is.
    QString patchProblem(const pxs::core::device::Device &device) const;

    // The DMX level of a fixture's circuit on its first output patch, when it is patched
    std::optional<int> dmxLevel(quint64 id, const QString &path) const;
    // The MIDI message last sent for a device's address
    pxs::core::midi::Bytes midiOutput(quint64 id, const QString &path) const;
    // The levels of every (DMX output, application universe) that a fixture is patched on: 512 bytes each
    pxs::dmx::Universes dmxUniverses() const;

    // What was made by hand, devices and endpoints by their ids: an undo step keeps two of them. The DMX outputs are apart (setDmxOutputs)
    struct State {
        std::map<quint64, Device> devices;
        std::map<quint64, Endpoint> endpoints;
        bool operator==(const State &o) const { return devices == o.devices && endpoints == o.endpoints; }
        bool operator!=(const State &o) const { return !(*this == o); }
    };
    State state() const;
    // Back to a state, by difference: what is the same stays as it is (its port open, its values sent), what differs takes its id again
    void restore(const State &state);

    // Devices made by hand and endpoints made by hand, with every id; and back. The servers found on the network are read again
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject &json);

signals:
    void muteChanged();
    void changed();    // a device or an endpoint came, went, was read or edited
    void dmxChanged(); // a universe changed: the outputs have something new to send (values sent: once per turn of the event loop)
    void outputsChanged(); // the DMX outputs themselves changed (set, or read from a file)
    void received(quint64 device, const QString &path, double value);
    void timecodeReceived(quint64 endpoint, const pxs::core::timecode::Timecode &timecode); // Art-Net's, on a DMX output's port and card

private:
    // `again`: it failed before, and why stays said until it is known better
    void openClient(quint64 endpoint, bool again = false);
    void resolve(quint64 endpoint, bool again = false);
    void openMidi(quint64 endpoint);
    void lookAgain();
    void connectEndpoint(quint64 endpoint); // its transport, as it is now
    void found(const pxs::core::mdns::Device &device);
    bool announced(const QString &name) const;
    QString uniqueName(const Device &device) const;
    void rebuildDmx();                            // the universes from the values of every fixture, now
    void rebuildDmxLater();                       // the same, once for all that changes in this turn of the event loop
    void sayDmx();                                // dmxChanged, if they changed since it was last said
    const Endpoint *endpointAt(quint64 id) const; // any endpoint, the DMX outputs' too
    QString universeProblem(const Device &device) const;
    const Patch *firstOut(const Device &device) const; // the first patch on an output: what a value is sent on
    std::vector<const Endpoint *> endpointList() const;
    const pxs::dmx::Sender *m_dmxSender = nullptr;

    pxs::core::net::Loop &m_loop;
    QString m_selfName;
    quint16 m_selfPort;
    quint16 m_selfOscPort = 0;
    pxs::core::device::Registry m_registry;
    pxs::core::device::Mute m_mute;
    std::unique_ptr<pxs::core::device::Store> m_store;
    void pruneMidi(); // the ports no endpoint uses are closed (a virtual one is gone for others)
    void ensureApplicationMidi();
    QString m_appMidi;          // the application's name for its own MIDI ("": none)
    bool m_appMidiMade = false; // this show has had them (saved)
    std::set<QString> m_announced;                       // the OSCQuery servers on the network, by name
    std::set<quint64> m_referenced;                      // found devices kept while absent
    bool m_dmxQueued = false;                                                     // rebuildDmxLater is on its way
    std::unique_ptr<Transports> m_transports;           // what endpoints are reached through (Transports.h)
    std::unique_ptr<Receivers> m_receivers;             // what comes in (Receivers.h)
    std::unique_ptr<SendState> m_memory;                // what has gone out (SendState.h)
    mutable pxs::core::device::DmxBoard m_board;        // the outputs, the levels and their universes, computed when they are read
    std::unique_ptr<pxs::core::net::Discovery> m_discovery; // from startDiscovery()
    AudioLister m_audioLister;
    DmxStateSource m_dmxState;
    QTimer m_lookAgain; // one shot, started again once it has looked: opening a MIDI port turns the run loop on macOS
    int m_sent = 0;
};

} // namespace pxs::devices
