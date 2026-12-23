#pragma once
// What comes in to Devices: the OSC sockets, MIDI ports and DMX monitors its IN patches ask for, and the values last received
#include "DevicesInternal.h"

#include <pxs/DmxNet.h>

#include <QUdpSocket>

namespace pxs::devices {

class Receivers : public QObject
{
    Q_OBJECT
public:
    // What it needs of its Devices
    struct Host {
        const pxs::core::device::Registry &registry;
        const std::map<QString, std::shared_ptr<pxs::midi::SharedInput>> &virtualInputs; // by midiKey
        std::function<const Endpoint *(quint64)> endpoint;
        std::function<const std::vector<pxs::dmx::Output> &()> dmxOutputs;
        std::function<quint16()> ownOscPort;          // the application's own server's: not listened to
        std::function<bool(quint16)> sentFrom;        // one of the ports Devices sends OSC from
        std::function<bool(const pxs::dmx::Frame &, const QHostAddress &, quint16)> ownsDmxFrame;
    };
    explicit Receivers(Host host) : m_host(std::move(host)) {}
    ~Receivers() override { m_midiReceivers.clear(); }

    void sync();  // the receivers the patches ask for, and no other
    void clear(); // none, and nothing received
    void forget(quint64 device);
    void closeMidi(quint64 endpoint) { m_midiReceivers.erase(endpoint); } // the next sync opens it again
    const double *value(quint64 device, const QString &path) const;      // the last received; null: none
    bool hasMidi(quint64 endpoint) const { return m_midiReceivers.count(endpoint) != 0; }
    bool hasOsc(quint16 port) const { return m_oscReceivers.count(port) != 0; }
    bool hasDmx(quint64 endpoint) const;
    bool dmxOnline(const Patch &patch) const;

signals:
    void received(quint64 device, const QString &path, double value);
    void timecodeReceived(quint64 endpoint, const pxs::core::timecode::Timecode &timecode);

private:
    struct MidiReceiver {
        QString key;
        std::shared_ptr<pxs::midi::SharedInput> port;
        int subscription = 0;
        std::shared_ptr<int> lifetime = std::make_shared<int>();
        std::array<std::array<int, 64>, 16> controls{};

        ~MidiReceiver()
        {
            lifetime.reset();
            if (port) port->stop(subscription);
        }
    };
    using DmxReceiverKey = std::tuple<bool, quint16, int>; // sACN, UDP port, network interface
    void syncDmx();
    void receiveDmx(const DmxReceiverKey &key, int universe);
    void receiveMidi(quint64 endpoint, const pxs::core::midi::Message &message);
    void receiveOsc(QUdpSocket &socket);
    void store(quint64 id, const QString &path, double value);

    Host m_host;
    std::map<quint64, std::unique_ptr<MidiReceiver>> m_midiReceivers;
    std::map<quint16, std::unique_ptr<QUdpSocket>> m_oscReceivers;
    std::map<DmxReceiverKey, std::unique_ptr<pxs::dmx::Monitor>> m_dmxReceivers;
    std::map<quint64, DmxReceiverKey> m_dmxReceiverOf;
    std::set<quint64> m_dmxMulticastInputs;
    std::map<std::pair<quint64, QString>, double> m_received;
};

} // namespace pxs::devices
