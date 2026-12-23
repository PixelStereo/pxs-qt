#pragma once
// What comes in to Devices: the OSC sockets, MIDI ports and DMX monitors its IN patches ask for. What a message is for, and the values
// last received, are pxs-core's (device/inputs.h)
#include "DevicesInternal.h"

#include <pxs/DmxNet.h>
#include <pxs/core/device/inputs.h>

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
    explicit Receivers(Host host);
    ~Receivers() override { m_midiReceivers.clear(); }

    void sync();  // the receivers the patches ask for, and no other
    bool lookAgain(); // the same, once the ports that were unplugged are let go: whether one came or went
    void clear(); // none, and nothing received
    void forget(quint64 device) { m_inputs.forget(device); }
    void closeMidi(quint64 endpoint); // the next sync opens it again
    const double *value(quint64 device, const QString &path) const { return m_inputs.value(device, utf8(path)); } // the last received; null: none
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

        ~MidiReceiver()
        {
            lifetime.reset();
            if (port) port->stop(subscription);
        }
    };
    using DmxReceiverKey = std::tuple<bool, quint16, int>; // sACN, UDP port, network interface
    void syncDmx();
    void receiveDmx(const DmxReceiverKey &key, int universe);
    void receiveOsc(QUdpSocket &socket);
    struct Later { // closed at once, deleted once its signal is over: a message may take away the socket it came on
        void operator()(QUdpSocket *socket) const
        {
            socket->close();
            socket->deleteLater();
        }
    };
    using OscSocket = std::unique_ptr<QUdpSocket, Later>;

    Host m_host;
    pxs::core::device::Inputs m_inputs{m_host.registry};
    std::map<quint64, std::unique_ptr<MidiReceiver>> m_midiReceivers;
    std::map<quint16, OscSocket> m_oscReceivers;
    std::map<DmxReceiverKey, std::unique_ptr<pxs::dmx::Monitor>> m_dmxReceivers;
    std::map<quint64, DmxReceiverKey> m_dmxReceiverOf;
    std::set<quint64> m_dmxMulticastInputs;
};

} // namespace pxs::devices
