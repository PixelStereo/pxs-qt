#include <pxs/Convert.h>
#include "pxs/Midi.h"

#include <pxs/core/midi/message.h>

using namespace pxs;
using namespace pxs::interaction;

namespace pxs::midi {

// The bytes of the messages, and how they are read, are pxs-core's (pxs::core::midi); this layer only fills the
// interaction's event. The kinds have the same values on both sides.
static_assert(int(MidiMessageKind::ControlChange) == int(core::midi::Kind::ControlChange) &&
              int(MidiMessageKind::Note) == int(core::midi::Kind::Note) &&
              int(MidiMessageKind::PitchBend) == int(core::midi::Kind::PitchBend) &&
              int(MidiMessageKind::ProgramChange) == int(core::midi::Kind::ProgramChange));

QStringList qtNames(const std::vector<std::string> &names)
{
    QStringList out;
    out.reserve(qsizetype(names.size()));
    for (const std::string &name : names) out << QString::fromStdString(name);
    return out;
}

bool parse(const uint8_t *m, size_t n, InteractionEvent &e)
{
    core::midi::Message message;
    if (!core::midi::parse(m, n, message)) return false;
    e.message = static_cast<MidiMessageKind>(message.kind);
    e.number = message.number;
    e.value = message.value;
    e.source = InteractionSource::Midi;
    e.channel = message.channel;
    return true;
}

void learn(Interaction &it, const InteractionEvent &e)
{
    it.source = InteractionSource::Midi;
    it.midiPort = e.port;
    it.midiChannel = e.channel;
    it.midiMessage = e.message;
    it.midiNumber = e.message == MidiMessageKind::PitchBend ? 0 : e.number;
}

Inputs::Inputs(QObject *parent) : QObject(parent)
{
    m_scan.setInterval(2000);
    connect(&m_scan, &QTimer::timeout, this, &Inputs::rescan);
}

Inputs::~Inputs() = default;

void Inputs::setCallback(Callback callback)
{
    if (!callback) {
        m_listener.setCallback({});
        return;
    }
    m_listener.setCallback([callback = std::move(callback)](const std::string &port, const uint8_t *m, size_t n) {
        InteractionEvent e;
        e.port = port;
        if (!parse(m, n, e)) return;
        callback(e);
        if (e.message == MidiMessageKind::ProgramChange) {
            e.value = 0.0;
            callback(e);
        }
    });
}

void Inputs::setWanted(bool on)
{
    if (on == m_listener.wanted()) return;
    m_listener.setWanted(on);
    if (on) m_scan.start();
    else m_scan.stop();
}

QStringList Inputs::open() const
{
    return qtNames(m_listener.open());
}

void Inputs::rescan()
{
    m_listener.rescan();
}

} // namespace pxs::midi
