#pragma once
// MIDI: the ports of the machine (RtMidi: CoreMIDI, Windows MM, ALSA), the messages that come in as an interaction's event
// (and the ones that go out), and the inputs an application listens to while a MIDI interaction needs them or while it
// learns. Ports exist only when the application gives pxs an RtMidi (see CMakeLists.txt: PXS_RTMIDI_TARGET); without one
// `available()` is false, the lists are empty, and everything about messages still works.
#include "Interactions.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <memory>
#include <vector>

namespace pxs::midi {

bool available();          // built with a MIDI backend
bool virtualPorts();       // ports of its own can be made (macOS, Linux)
void setClientName(const QString &name); // what other software sees of us; before the first port (default "pxs")
QStringList outputNames(); // the ports to send to (not our own virtual ones)
QStringList inputNames();  // the ports to receive from (not our own virtual ones)
bool isOwnPort(const QString &name); // one of the virtual ports this application made, as a port list may name it

class Output
{
public:
    Output();
    ~Output();
    bool open(const QString &name, QString *err); // empty: the first port
    // A port of its own other software reads from, named so (macOS, Linux; false elsewhere)
    bool openVirtual(const QString &name, QString *err);
    void send(const std::vector<uint8_t> &msg); // from any thread
    QString name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

class Input
{
public:
    using Callback = std::function<void(const uint8_t *msg, size_t len)>; // its thread
    Input();
    ~Input();
    bool open(const QString &name, Callback cb, QString *err); // empty: the first port
    // A port of its own other software sends to, named so (macOS, Linux; false elsewhere)
    bool openVirtual(const QString &name, Callback cb, QString *err);
    QString name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// --- The application's own ports ----------------------------------------------------------------------------------------

// A hardware or virtual input shared by the device patches and the interaction listeners.
class SharedInput
{
public:
    using Callback = Input::Callback;
    SharedInput();
    ~SharedInput();
    // Callbacks run on the port's thread, one lock held: stop(token) returns only once the callback is not running (so what it uses
    // may be destroyed after it), and for that a callback must not call listen() or stop() itself
    int listen(Callback cb); // its token
    void stop(int token);
    QString name() const;

private:
    friend std::shared_ptr<SharedInput> virtualInput(const QString &, QString *);
    friend std::shared_ptr<SharedInput> openInput(const QString &, QString *);
    struct Impl;
    std::unique_ptr<Impl> d;
    bool open(const QString &name, bool virtualPort, QString *error);
};

// The virtual port of that name, made by the first one who asks and shared by every other (the devices that send on it, the
// timecode's MTC): one port for other software to see. It goes with the last one who holds it. None: it cannot be made (`err`)
std::shared_ptr<Output> virtualOutput(const QString &name, QString *err);
std::shared_ptr<SharedInput> virtualInput(const QString &name, QString *err);
std::shared_ptr<SharedInput> openInput(const QString &name, QString *err);
std::vector<std::shared_ptr<SharedInput>> openVirtualInputs();

// --- Messages ---------------------------------------------------------------------------------------------------------

// A message as an interaction's event (source MIDI; channel 1..16; value 0..1): control change, note on and off (a note on at
// velocity 0 is an off), pitch bend, program change (value 1: a program chosen, then the caller sends 0). The port is the
// caller's to fill. False for anything else (clock, SysEx, aftertouch…) or a message too short.
bool parse(const uint8_t *msg, size_t len, interaction::InteractionEvent &event);
// The bytes of a message (channel 1..16, number 0..127, value 0..1)
std::vector<uint8_t> controlChange(int channel, int controller, double value);
std::vector<uint8_t> noteOn(int channel, int note, double velocity);
std::vector<uint8_t> noteOff(int channel, int note);
std::vector<uint8_t> pitchBend(int channel, double value);
std::vector<uint8_t> programChange(int channel, int program);
// MIDI learn: makes the interaction listen for what the event is (its port, channel, kind and number)
void learn(interaction::Interaction &interaction, const interaction::InteractionEvent &event);

// --- Inputs -----------------------------------------------------------------------------------------------------------

// The machine's inputs and the application's virtual inputs, listened to while wanted, looked for
// again every few seconds so that a controller plugged in is heard. The callback runs on the port's thread; a program
// change comes as two events, up then down.
class Inputs : public QObject
{
public:
    using Callback = std::function<void(const interaction::InteractionEvent &)>;
    explicit Inputs(QObject *parent = nullptr);
    ~Inputs() override;
    void setCallback(Callback callback);
    void setWanted(bool on); // on the owner's thread
    bool wanted() const { return m_wanted; }
    QStringList open() const;
    void rescan();

private:
    struct Listener {
        std::mutex mutex;
        Callback callback;
    };
    Input::Callback listener(const QString &name);
    void stopInputs();
    std::shared_ptr<Listener> m_listener = std::make_shared<Listener>();
    bool m_wanted = false;
    QTimer m_scan;
    std::vector<std::pair<std::shared_ptr<SharedInput>, int>> m_inputs;
    std::map<QString, std::pair<std::weak_ptr<SharedInput>, int>> m_virtualInputs;
    QStringList m_names, m_tried;
};

} // namespace pxs::midi
