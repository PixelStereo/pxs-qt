#pragma once
// MIDI: the messages that come in as an interaction's event (and the ones that go out), and the inputs an application listens
// to while a MIDI interaction needs them or while it learns. The ports of the machine and their lists are pxs-core's
// (pxs/core/midi/ports.h), with UTF-8 names; they exist only when pxs-core was built with an RtMidi (`available()`), and
// without one everything about messages still works.
#include "Interactions.h"

#include <pxs/core/midi/message.h>
#include <pxs/core/midi/ports.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pxs::midi {

using pxs::core::midi::available;
using pxs::core::midi::Input;
using pxs::core::midi::inputNames;
using pxs::core::midi::isOwnPort;
using pxs::core::midi::openInput;
using pxs::core::midi::openVirtualInputs;
using pxs::core::midi::Output;
using pxs::core::midi::outputNames;
using pxs::core::midi::setClientName;
using pxs::core::midi::SharedInput;
using pxs::core::midi::virtualInput;
using pxs::core::midi::virtualOutput;
using pxs::core::midi::virtualPorts;

// The names of a port list, as a Qt list for a widget
QStringList qtNames(const std::vector<std::string> &names);

// A message as an interaction's event (source MIDI; channel 1..16; value 0..1): control change, note on and off (a note on at
// velocity 0 is an off), pitch bend, program change (value 1: a program chosen, then the caller sends 0). The port is the
// caller's to fill. False for anything else (clock, SysEx, aftertouch…) or a message too short.
bool parse(const uint8_t *msg, size_t len, interaction::InteractionEvent &event);
// The bytes of a message (channel 1..16, number 0..127, value 0..1) are pxs-core's
using pxs::core::midi::controlChange;
using pxs::core::midi::noteOff;
using pxs::core::midi::noteOn;
using pxs::core::midi::pitchBend;
using pxs::core::midi::programChange;
// MIDI learn: makes the interaction listen for what the event is (its port, channel, kind and number)
void learn(interaction::Interaction &interaction, const interaction::InteractionEvent &event);

// The machine's inputs and the application's virtual inputs (pxs-core's Listener), listened to while wanted and looked for again
// every few seconds so that a controller plugged in is heard. The callback runs on the port's thread; a program change comes as
// two events, up then down.
class Inputs : public QObject
{
public:
    using Callback = std::function<void(const interaction::InteractionEvent &)>;
    explicit Inputs(QObject *parent = nullptr);
    ~Inputs() override;
    void setCallback(Callback callback);
    void setWanted(bool on); // on the owner's thread
    bool wanted() const { return m_listener.wanted(); }
    QStringList open() const;
    void rescan();

private:
    pxs::core::midi::Listener m_listener;
    QTimer m_scan;
};

} // namespace pxs::midi
