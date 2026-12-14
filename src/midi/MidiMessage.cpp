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

std::vector<uint8_t> controlChange(int channel, int controller, double value) { return core::midi::controlChange(channel, controller, value); }
std::vector<uint8_t> noteOn(int channel, int note, double velocity) { return core::midi::noteOn(channel, note, velocity); }
std::vector<uint8_t> noteOff(int channel, int note) { return core::midi::noteOff(channel, note); }
std::vector<uint8_t> pitchBend(int channel, double value) { return core::midi::pitchBend(channel, value); }
std::vector<uint8_t> programChange(int channel, int program) { return core::midi::programChange(channel, program); }

void learn(Interaction &it, const InteractionEvent &e)
{
    it.source = InteractionSource::Midi;
    it.midiPort = pxs::convert::fromUtf8(e.port);
    it.midiChannel = e.channel;
    it.midiMessage = e.message;
    it.midiNumber = e.message == MidiMessageKind::PitchBend ? 0 : e.number;
}

Inputs::Inputs(QObject *parent) : QObject(parent)
{
    m_scan.setInterval(2000);
    connect(&m_scan, &QTimer::timeout, this, &Inputs::rescan);
}

Inputs::~Inputs()
{
    setCallback({});
    stopInputs();
}

void Inputs::setCallback(Callback callback)
{
    std::lock_guard<std::mutex> lock(m_listener->mutex);
    m_listener->callback = std::move(callback);
}

void Inputs::stopInputs()
{
    for (const auto &[input, token] : m_inputs) input->stop(token);
    m_inputs.clear();
    for (const auto &[name, subscription] : m_virtualInputs)
        if (auto input = subscription.first.lock()) input->stop(subscription.second);
    m_virtualInputs.clear();
}

void Inputs::setWanted(bool on)
{
    if (on == m_wanted) return;
    m_wanted = on;
    if (!on) {
        m_scan.stop();
        stopInputs();
        m_names.clear();
        m_tried.clear();
        return;
    }
    m_scan.start();
    rescan();
}

Input::Callback Inputs::listener(const QString &name)
{
    return [listener = m_listener, name](const uint8_t *m, size_t n) {
        InteractionEvent e;
        e.port = pxs::convert::toUtf8(name);
        if (!parse(m, n, e)) return;
        std::lock_guard<std::mutex> lock(listener->mutex);
        if (!listener->callback) return;
        listener->callback(e);
        if (e.message == MidiMessageKind::ProgramChange) {
            e.value = 0.0;
            listener->callback(e);
        }
    };
}

QStringList Inputs::open() const
{
    QStringList names = m_names;
    for (const auto &[name, subscription] : m_virtualInputs)
        if (!subscription.first.expired()) names << name;
    return names;
}

void Inputs::rescan()
{
    if (!m_wanted) return;
    for (auto it = m_virtualInputs.begin(); it != m_virtualInputs.end();) {
        if (it->second.first.expired()) it = m_virtualInputs.erase(it);
        else ++it;
    }
    for (const auto &input : openVirtualInputs()) {
        const auto name = input->name();
        if (!m_virtualInputs.count(name))
            m_virtualInputs.emplace(name, std::make_pair(input, input->listen(listener(name))));
    }
    const QStringList names = inputNames();
    // A port that failed to open is not tried again every scan (that would close and reopen all the others, losing their
    // messages), only when the list of devices changes
    if (names == m_tried) return;
    for (const auto &[input, token] : m_inputs) input->stop(token);
    m_inputs.clear();
    m_names.clear();
    for (const QString &name : names) {
        auto in = openInput(name, nullptr);
        if (!in) continue;
        const int subscription = in->listen(listener(name));
        m_inputs.emplace_back(std::move(in), subscription);
        m_names << name;
    }
    m_tried = names;
}

} // namespace pxs::midi
