// The one way out, and the one place that says what is muted. A message sent to a device goes to every port it sends to. A kind that is
// muted is neither sent nor (by the pages that listen) heard. The host is told what left, for its log.
#pragma once
#include <pxs/devicemanager/Ports.h>

#include <pxs/core/device/routing.h>

#include <QHash>
#include <QObject>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace pxs::core::midi {
class Output;
}
namespace pxs::midi {
using pxs::core::midi::Output;
}

namespace pxs::devicemanager {

class Router : public QObject
{
    Q_OBJECT
public:
    explicit Router(dev::Devices &devices, QObject *parent = nullptr);
    ~Router() override;

    bool muted(Kind kind) const { return m_devices.mute().muted(kind); } // the devices hold it: nothing of a muted kind is sent from anywhere
    void setMuted(Kind kind, bool on);

    struct Result {
        int sent = 0;    // the ports it reached
        QString problem; // why one (or all) did not take it; empty: all did
    };
    // A float at an OSC address, to every output of an OSC device
    Result sendOsc(quint64 device, const QString &path, double value);
    // MIDI messages, to every output of a MIDI device
    Result sendMidi(quint64 device, const std::vector<std::vector<uint8_t>> &messages);
    // MIDI messages to one port (a timecode or a test that aims at a port, not at a device)
    Result sendMidiTo(const Endpoint &port, const std::vector<std::vector<uint8_t>> &messages);

    std::function<void(const Endpoint &to, const QString &path, double value)> sentOsc;
    std::function<void(const QString &port, const std::vector<uint8_t> &message)> sentMidi;

signals:
    void muteChanged();

private:
    std::shared_ptr<pxs::midi::Output> output(const Endpoint &port, QString *name, QString *error);
    void prune(); // the ports no endpoint names any more are let go

    dev::Devices &m_devices;
    QHash<QString, std::shared_ptr<pxs::midi::Output>> m_outputs;
    pxs::core::device::SoundingNotes m_sounding; // by port: what was started and not released
};

} // namespace pxs::devicemanager
