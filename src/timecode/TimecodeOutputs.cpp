#include <pxs/TimecodeOutputs.h>

#include <pxs/Midi.h>

// The Qt face of pxs-core's routes and router: the logic (patch, MTC, LTC, threads) is there. Here: QString at the edge, the MIDI
// ports of pxs::midi and the host's audio devices.
namespace core = pxs::core::timecode;

namespace {

std::string utf8(const QString &s) { return s.toStdString(); }

core::tcroute::Kind toCore(tcroute::Kind k) { return core::tcroute::Kind(int(k)); }

class Port : public core::TimecodeRouter::MidiPort
{
public:
    explicit Port(std::shared_ptr<pxs::midi::Output> out) : m_out(std::move(out)) {}
    void send(const std::vector<uint8_t> &message) override { m_out->send(message); }
    bool connected() override { return m_out->connected(); }

private:
    std::shared_ptr<pxs::midi::Output> m_out;
};

std::shared_ptr<core::TimecodeRouter::MidiPort> openPort(const core::MidiOutput &m, std::string *error)
{
    std::shared_ptr<pxs::midi::Output> out;
    std::string why;
    if (m.port == core::MidiOutput::kVirtualPort) {
        // The output of the application's own ports, shared with the devices patched on them (one port for others to see)
        out = pxs::midi::virtualOutput(MidiOutput::virtualPortName(QString::fromStdString(m.name)).toStdString(), &why);
    } else {
        out = std::make_shared<pxs::midi::Output>();
        if (!out->open(m.port, &why)) out.reset();
    }
    if (!out) {
        *error = why;
        return nullptr;
    }
    return std::make_shared<Port>(std::move(out));
}

class Audio : public core::TimecodeRouter::AudioDevice
{
public:
    explicit Audio(std::unique_ptr<::TimecodeRouter::AudioDevice> device) : m_device(std::move(device)) {}
    bool openPlayback(const std::string &name, Playback cb, std::string *error) override
    {
        QString why;
        const bool ok = m_device->openPlayback(QString::fromStdString(name), std::move(cb), &why);
        if (!ok && error) *error = utf8(why);
        return ok;
    }
    std::string name() const override { return utf8(m_device->name()); }
    int channels() const override { return m_device->channels(); }
    bool connected() override { return m_device->connected(); }

private:
    std::unique_ptr<::TimecodeRouter::AudioDevice> m_device;
};

} // namespace

namespace tcroute {

QString make(Kind k, quint64 id) { return QString::fromStdString(core::tcroute::make(toCore(k), id)); }
Kind kind(const QString &route) { return Kind(int(core::tcroute::kind(utf8(route)))); }
quint64 id(const QString &route) { return core::tcroute::id(utf8(route)); }
QString protocol(Kind k) { return QString::fromStdString(core::tcroute::protocol(toCore(k))); }

void claim(QStringList &routes, std::set<QString> &taken, const std::function<bool(const QString &)> &exists)
{
    std::vector<std::string> list;
    for (const QString &r : std::as_const(routes)) list.push_back(utf8(r));
    std::set<std::string> held;
    for (const QString &r : taken) held.insert(utf8(r));
    core::tcroute::claim(list, held, [&exists](const std::string &r) { return exists(QString::fromStdString(r)); });
    routes.clear();
    for (const std::string &r : list) routes << QString::fromStdString(r);
    for (const std::string &r : held) taken.insert(QString::fromStdString(r));
}

} // namespace tcroute

TimecodeRouter::TimecodeRouter(AudioFactory audioFactory, int audioRate)
{
    core::TimecodeRouter::AudioFactory audio;
    if (audioFactory)
        audio = [make = std::move(audioFactory)]() -> std::unique_ptr<core::TimecodeRouter::AudioDevice> {
            auto device = make();
            if (!device) return nullptr;
            return std::make_unique<Audio>(std::move(device));
        };
    m_router = std::make_unique<core::TimecodeRouter>(std::move(audio), audioRate, openPort);
}

TimecodeRouter::~TimecodeRouter() = default;

TimecodeRouter::AtcPatch TimecodeRouter::configure(std::vector<Stream> streams, std::vector<MidiOutput> midi,
                                                  std::vector<AudioChannelOutput> audio)
{
    std::vector<core::TimecodeRouter::Stream> to;
    for (Stream &s : streams) {
        core::TimecodeRouter::Stream t;
        t.output = s.output;
        if (s.read) t.read = std::move(s.read);
        if (s.atc) t.atc = std::move(s.atc);
        for (const QString &r : std::as_const(s.routes)) t.routes.push_back(utf8(r));
        to.push_back(std::move(t));
    }
    std::vector<core::MidiOutput> ports;
    for (const MidiOutput &m : midi) ports.push_back({m.id, utf8(m.name), utf8(m.port)});
    std::vector<core::AudioChannelOutput> channels;
    for (const AudioChannelOutput &a : audio) channels.push_back({a.id, utf8(a.name), utf8(a.device), a.channel});
    AtcPatch atc;
    for (auto &[destination, read] : m_router->configure(std::move(to), std::move(ports), std::move(channels)))
        atc.emplace(destination, std::move(read));
    return atc;
}

QString TimecodeRouter::midiStatus(quint64 midiOutput) const { return QString::fromStdString(m_router->midiStatus(midiOutput)); }
QString TimecodeRouter::audioStatus(quint64 audioOutput) const { return QString::fromStdString(m_router->audioStatus(audioOutput)); }

void TimecodeRouter::setTestSink(Sink sink)
{
    core::TimecodeRouter::Sink to;
    if (sink) to = [sink](std::uint64_t output, const std::vector<std::uint8_t> &msg) { sink(output, msg); };
    m_router->setTestSink(std::move(to));
}

void TimecodeRouter::sendMidi(quint64 output, MtcSender::Message message) { m_router->sendMidi(output, std::move(message)); }
