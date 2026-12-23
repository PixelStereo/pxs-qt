#pragma once
// Where the layers' timecodes go.
//  - Timecode outputs: named by the user. A clock drives one of them; an output is patched to any number of destinations, and each destination says the
//    protocol: a MIDI output carries MTC, an audio channel LTC, a viewport ATC (in the pictures of its NDI and DeckLink
//    outputs). A destination takes one timecode output.
//  - MIDI outputs and audio channels (the patch): named by the user too, each one given a port or a channel of a device
//    of this machine. A project opened on another machine is patched again there: its routes name the patch, not the
//    hardware.
// TimecodeRouter sends MTC and LTC: it is pxs-core's (its threads, what is sent and when), given the MIDI ports of pxs::midi
// and the host's audio devices; none of its threads takes the engine's lock. The host reads ATC when producing a video frame.

#include <pxs/core/timecode/timecode.h>
#include <pxs/core/timecode/router.h>

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

struct MidiOutput {
    quint64 id = 0;
    QString name;
    QString port; // a port of this machine, by its name ("": none; kVirtualPort: the application's own, see virtualPortName)
    static constexpr const char *kVirtualPort = "@virtual"; // pxs-core's kVirtualMidiPort
    // The virtual output MTC goes to for an output of that name: "Show Midi Out" for "Show Midi", as pxs-core's virtualPortName
    static QString virtualPortName(const QString &name) { return name + QStringLiteral(" Out"); }

    bool operator==(const MidiOutput &o) const { return id == o.id && name == o.name && port == o.port; }
};

struct AudioChannelOutput {
    quint64 id = 0;
    QString name;
    QString device;  // an audio output of this machine, by its name ("": none; kDefaultDevice: the system's)
    int channel = 0; // from 0 (shown from 1)
    static constexpr const char *kDefaultDevice = "@default";

    bool operator==(const AudioChannelOutput &o) const
    {
        return id == o.id && name == o.name && device == o.device && channel == o.channel;
    }
};

struct TimecodeOutput {
    quint64 id = 0;
    QString name;
    QStringList routes; // destinations: "midi:<id>" (MTC), "audio:<id>" (LTC), "viewport:<layer id>" (ATC)

    bool operator==(const TimecodeOutput &o) const { return id == o.id && name == o.name && routes == o.routes; }
};

namespace tcroute {
enum class Kind { None, Midi, Audio, Viewport };
QString make(Kind k, quint64 id);              // "midi:12"
Kind kind(const QString &route);               // None: a route this version does not know
quint64 id(const QString &route);              // 0: none
QString protocol(Kind k);                      // "MTC", "LTC", "ATC"
inline QString midi(quint64 id) { return make(Kind::Midi, id); }
inline QString audio(quint64 id) { return make(Kind::Audio, id); }
inline QString viewport(quint64 id) { return make(Kind::Viewport, id); }
// Keep existing, unclaimed destinations in patch order.
void claim(QStringList &routes, std::set<QString> &taken, const std::function<bool(const QString &)> &exists);
} // namespace tcroute

// MTC from a clock's readings: pxs-core's (quarter frames while it runs forwards, full frames when it starts, jumps or is held)
using MtcSender = pxs::core::timecode::MtcSender;

class TimecodeRouter
{
public:
    using Reading = std::function<std::optional<pxs::core::timecode::TcReading>()>;
    using AtcReading = std::function<std::optional<pxs::core::timecode::Timecode>()>;
    using AtcPatch = std::map<quint64, AtcReading>;

    // One source and its patch. The host supplies clock reads and consumes ATC at video frame time.
    struct Stream {
        quint64 output = 0;
        Reading read;
        AtcReading atc;
        QStringList routes;
    };

    class AudioDevice
    {
    public:
        using Playback = std::function<void(float *interleaved, int frames, int channels)>;
        virtual ~AudioDevice() = default;
        virtual bool openPlayback(const QString &name, Playback cb, QString *error) = 0;
        virtual QString name() const = 0;
        virtual int channels() const = 0;
        // Asked now and then on the router's audio thread: false once it is unplugged. It is then let go, and opened again when it is back
        virtual bool connected() { return true; }
    };
    using AudioFactory = std::function<std::unique_ptr<AudioDevice>()>;

    explicit TimecodeRouter(AudioFactory audioFactory, int audioRate);
    ~TimecodeRouter();
    AtcPatch configure(std::vector<Stream> streams, std::vector<MidiOutput> midi, std::vector<AudioChannelOutput> audio);
    QString midiStatus(quint64 midiOutput) const;    // "Sending MTC", "Port not found"…
    QString audioStatus(quint64 audioOutput) const;  // "Sending LTC", "Channel 3: the device has 2"…
    // Tests: the MIDI messages for each MIDI output go here instead of its port (none: back to the ports)
    using Sink = std::function<void(quint64 midiOutput, const std::vector<uint8_t> &msg)>;
    void setTestSink(Sink sink);
    void sendMidi(quint64 output, MtcSender::Message message);

private:
    std::unique_ptr<pxs::core::timecode::TimecodeRouter> m_router;
};
