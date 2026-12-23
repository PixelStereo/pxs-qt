#include <pxs/devicemanager/Timecodes.h>

#include <QJsonArray>

#include <pxs/LtcOutput.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

namespace pxs::devicemanager {

namespace {

quint64 channelId(const pxs::core::device::Patch &p) { return p.endpoint * 1000 + quint64(p.channel); }

} // namespace

Timecodes::Timecodes(Context &context, std::vector<TimecodeExtra> extras)
    : m_context(context), m_extras(std::move(extras)), m_router(pxs::LtcOutput::make, pxs::LtcOutput::kRate)
{
    connect(&m_context.devices, &dev::Devices::changed, this, [this] { sync(); });
    connect(&m_context.devices, &dev::Devices::timecodeReceived, this, [this](quint64 endpoint, const pxs::core::timecode::Timecode &tc) {
        std::vector<quint64> readers; // first: who is told of the time may edit the clocks
        for (const auto &[id, t] : m_clocks)
            if (t.artNet == endpoint) readers.push_back(id);
        const auto *e = readers.empty() ? nullptr : m_context.devices.endpoint(endpoint);
        const QString from = e ? ports::label(*e) : QString();
        for (const quint64 id : readers) read(id, QStringLiteral("Art-Net"), from, tc);
    });
    connect(&m_context.router, &Router::muteChanged, this, [this] { sync(); });
    // An input pulled out is let go, one plugged back in is read again
    connect(&m_media, &QMediaDevices::audioInputsChanged, this, [this] { sync(); });
    m_context.history.addState({[this] { return snapshot(); }, [this](const QJsonObject &o) { restore(o); }});
}

Timecodes::~Timecodes()
{
    m_router.configure({}, {}, {});
    for (auto &[id, t] : m_clocks) closeInput(t);
}

Timecodes::Settings Timecodes::settings(quint64 id) const
{
    const auto i = m_settings.find(id);
    return i == m_settings.end() ? Settings() : i->second;
}

void Timecodes::setSettings(quint64 id, const Settings &s)
{
    m_settings[id] = s;
    sync();
    emit changed();
}

void Timecodes::locate(quint64 id)
{
    if (const auto i = m_clocks.find(id); i != m_clocks.end()) i->second.clock->locate();
}

QString Timecodes::text(quint64 id) const
{
    const auto i = m_clocks.find(id);
    if (i == m_clocks.end()) return QStringLiteral("--:--:--:--");
    const pxs::core::timecode::TcReading r = i->second.clock->shown();
    if (!i->second.inputKey.isEmpty() && !r.running) return i->second.last.isEmpty() ? QStringLiteral("--:--:--:--") : i->second.last;
    return QString::fromStdString(pxs::core::timecode::Timecode::fromFrames(int64_t(std::floor(r.frames + 1e-6)), r.rate).toString());
}

bool Timecodes::online(quint64 id) const
{
    if (m_context.router.muted(Kind::Timecode)) return false;
    const auto i = m_clocks.find(id);
    return i != m_clocks.end() && (i->second.inputKey.isEmpty() || i->second.midi || i->second.audio ||
                                    (i->second.artNet && m_context.devices.endpointOnline(i->second.artNet, Direction::In)));
}

QString Timecodes::listening(quint64 id) const
{
    const auto i = m_clocks.find(id);
    return i == m_clocks.end() ? QString() : i->second.listening;
}

QString Timecodes::status(quint64 id, const pxs::core::device::Patch &p) const
{
    const auto *e = m_context.devices.endpoint(p.endpoint);
    if (!e) return QString();
    if (m_context.router.muted(e->kind)) return tr("Muted");
    if (e->kind == Kind::Audio) return m_router.audioStatus(channelId(p));
    return loops(id, p.endpoint) ? tr("Not sent: the port the timecode is read from") : m_router.midiStatus(p.endpoint);
}

QString Timecodes::extraStatus(quint64 id, const QString &label) const
{
    const auto i = m_clocks.find(id);
    if (i == m_clocks.end()) return QString();
    const auto output = i->second.extras.find(label);
    return output == i->second.extras.end() ? QString() : output->second->status();
}

QJsonObject Timecodes::toJson() const
{
    QJsonObject all;
    for (const auto &[id, s] : m_settings) {
        const auto *d = m_context.devices.find(id);
        if (!d || d->kind != Kind::Timecode) continue; // what a removed clock was is not kept: a new one would take it
        all.insert(QString::number(id), QJsonObject{{"rate", int(s.rate)}, {"start", s.start}, {"run", s.run}, {"extras", QJsonArray::fromStringList(s.extras)}});
    }
    return all;
}

QJsonObject Timecodes::snapshot() const
{
    QJsonObject all = toJson();
    for (auto i = all.begin(); i != all.end(); ++i) {
        QJsonObject o = i->toObject();
        o.insert("run", false);
        *i = o;
    }
    return all;
}

void Timecodes::fromJson(const QJsonObject &all)
{
    m_settings.clear(); // a clock this project says nothing of does not take what the one before had
    for (auto i = all.begin(); i != all.end(); ++i) {
        const QJsonObject o = i->toObject();
        Settings s;
        s.rate = pxs::core::timecode::TcRate(std::clamp(o.value("rate").toInt(1), 0, 3));
        s.start = o.value("start").toString(s.start);
        s.run = o.value("run").toBool();
        for (const auto &v : o.value("extras").toArray()) s.extras << v.toString();
        m_settings[i.key().toULongLong()] = s;
    }
}

void Timecodes::restore(const QJsonObject &saved)
{
    std::map<quint64, Settings> was;
    was.swap(m_settings);
    fromJson(saved);
    for (auto &[id, s] : m_settings) s.run = was.count(id) && was[id].run;
    sync();
}

void Timecodes::sync()
{
    // The clocks that are gone first, with what was set for them: the id of a removed device is given again to one of its name
    for (auto i = m_clocks.begin(); i != m_clocks.end();) {
        const auto *d = m_context.devices.find(i->first);
        if (d && d->kind == Kind::Timecode) { ++i; continue; }
        closeInput(i->second);
        m_settings.erase(i->first);
        i = m_clocks.erase(i);
    }
    const bool off = m_context.router.muted(Kind::Timecode);
    std::vector<TimecodeRouter::Stream> streams;
    std::map<quint64, MidiOutput> midi;
    std::map<quint64, AudioChannelOutput> audio;
    for (const auto *d : m_context.devices.all()) {
        if (d->kind != Kind::Timecode) continue;
        const quint64 id = d->id;
        Clock &t = m_clocks[id];
        if (!t.clock) t.clock = std::make_shared<TcClock>();
        if (off) {
            closeInput(t);
            t.extras.clear();
            continue;
        }
        openInput(t, *d);
        const Settings s = settings(id);
        if (t.inputKey.isEmpty())
            t.clock->generate(s.rate,
                              pxs::core::timecode::Timecode::parse(s.start.toStdString(), s.rate)
                                  .value_or(pxs::core::timecode::Timecode{0, 0, 0, 0, s.rate}),
                              s.run);
        else t.clock->follow();

        TimecodeRouter::Stream stream;
        stream.output = id;
        stream.read = [clock = t.clock] { return clock->sent(); };
        for (const auto &p : d->patches) {
            if (p.direction != Direction::Out) continue;
            const auto *e = m_context.devices.endpoint(p.endpoint);
            if (!e || m_context.router.muted(e->kind)) continue;
            if (e->kind == Kind::Midi && !loops(id, p.endpoint)) {
                QString port = qs(e->midiPort); // "@virtual": the router takes the application's own port of that name
                if (port.isEmpty()) {           // the first port of the machine
                    const auto names = pxs::midi::outputNames();
                    if (!names.empty()) port = qs(names.front());
                }
                midi[p.endpoint] = MidiOutput{p.endpoint, qs(e->name), port};
                stream.routes << tcroute::midi(p.endpoint);
            } else if (e->kind == Kind::Audio) {
                audio[channelId(p)] = AudioChannelOutput{channelId(p), qs(e->name), qs(e->audioDevice), p.channel - 1};
                stream.routes << tcroute::audio(channelId(p));
            }
        }
        streams.push_back(std::move(stream));

        const QString name = m_context.appName + QLatin1Char(' ') + qs(d->name);
        if (t.extraName != name) t.extras.clear(); // renamed: its sources are made again under the new name
        t.extraName = name;
        for (const TimecodeExtra &extra : m_extras) {
            if (!s.extras.contains(extra.label) || !extra.make) t.extras.erase(extra.label);
            else if (!t.extras.count(extra.label)) t.extras[extra.label] = extra.make(name, [clock = t.clock] { return clock->shown(); });
        }
    }
    std::vector<MidiOutput> midiList;
    for (const auto &[key, m] : midi) midiList.push_back(m);
    std::vector<AudioChannelOutput> audioList;
    for (const auto &[key, a] : audio) audioList.push_back(a);
    m_midiRoutes = int(midiList.size());
    m_audioRoutes = int(audioList.size());
    m_router.configure(std::move(streams), std::move(midiList), std::move(audioList));
}

// Sending on the hardware port the timecode is read from would feed it back (the application's own ports are two: no loop)
bool Timecodes::loops(quint64 device, quint64 endpoint) const
{
    const auto *d = m_context.devices.find(device);
    const auto *out = m_context.devices.endpoint(endpoint);
    if (!d || !out || out->isVirtual()) return false;
    for (const auto &p : d->patches) {
        const auto *in = p.direction == Direction::In ? m_context.devices.endpoint(p.endpoint) : nullptr;
        if (in && in->kind == Kind::Midi && !in->isVirtual() && in->midiPort == out->midiPort) return true;
    }
    return false;
}

void Timecodes::closeInput(Clock &t)
{
    if (t.midi) t.midi->stop(t.token);
    t.midi.reset();
    t.audio.reset();
    t.artNet = 0;
    t.inputKey.clear();
    t.listening.clear();
    t.last.clear();
}

void Timecodes::openInput(Clock &t, const pxs::core::device::Device &d)
{
    const auto in = std::find_if(d.patches.begin(), d.patches.end(), [](const auto &p) { return p.direction == Direction::In; });
    if (in == d.patches.end()) return closeInput(t);
    const pxs::core::device::Endpoint *e = m_context.devices.endpoint(in->endpoint);
    if (!e) { // a DMX output that was removed, or is not loaded yet
        closeInput(t);
        t.inputKey = QStringLiteral("gone");
        t.listening = tr("Its input was removed");
        return;
    }
    const bool muted = m_context.router.muted(e->kind);
    // Part of the key: a port pulled out is let go, and opened again once it is back
    const bool there = e->kind == Kind::Audio
                           ? !AudioTap::input(qs(e->audioDevice)).isNull()
                           : e->isVirtual() || e->midiPort.empty() || pxs::midi::qtNames(pxs::midi::inputNames()).contains(qs(e->midiPort));
    const bool artNet = dmxProtocol(e->id) == pxs::dmx::Protocol::ArtNet;
    const QString key = QStringLiteral("%1/%2/%3/%4/%5/%6/%7").arg(e->id).arg(qs(e->name), qs(e->midiPort), qs(e->audioDevice)).arg(muted).arg(there).arg(artNet);
    if (key == t.inputKey && (t.midi || t.audio || t.artNet)) return;
    closeInput(t);
    t.inputKey = key; // read from there, whether it opens or not: never a clock made here instead
    if (muted) { t.listening = tr("Muted"); return; }
    const quint64 id = d.id;
    const auto got = [this, id](const QString &protocol, const QString &from, const pxs::core::timecode::Timecode &tc) { read(id, protocol, from, tc); };
    if (e->kind == Kind::Midi) {
        std::string error;
        // A virtual port is the one the devices hold already, by the same name
        t.midi = e->isVirtual() ? pxs::midi::virtualInput(pxs::core::device::virtualPortName(*e, Direction::In), &error)
                                : pxs::midi::openInput(e->midiPort, &error);
        if (!t.midi) {
            t.listening = qs(error);
            return;
        }
        t.listening = qs(t.midi->name());
        t.token = t.midi->listen([this, got, decoder = std::make_shared<pxs::core::timecode::mtc::Decoder>(),
                                  name = t.listening](const uint8_t *msg, size_t len) {
            if (!decoder->push(msg, len) || !decoder->current()) return;
            QMetaObject::invokeMethod(this, [got, name, tc = *decoder->current()] { got(QStringLiteral("MTC"), name, tc); }, Qt::QueuedConnection);
        });
    } else if (e->kind == Kind::Audio) {
        const QString device = qs(e->audioDevice);
        auto tap = std::make_unique<AudioTap>(device);
        if (!tap->ok()) { t.listening = tap->error(); return; }
        t.listening = ports::label(*e);
        auto decoder = std::make_shared<pxs::core::timecode::ltc::Decoder>(tap->sampleRate());
        // Pushed 10 ms at a time: the decoder keeps only the last frame between two takes
        const size_t step = size_t(std::max(100, tap->sampleRate() / 100));
        const QString name = qs(e->name);
        tap->setCallback([got, decoder, step, name](const float *samples, size_t n) {
            for (size_t i = 0; i < n; i += step) {
                decoder->push(samples + i, std::min(step, n - i));
                if (const auto tc = decoder->take()) got(QStringLiteral("LTC"), name, *tc);
            }
        });
        t.audio = std::move(tap);
    } else if (e->kind == Kind::Dmx) { // the devices listen: its levels come on the same port
        t.listening = artNet ? ports::label(*e) : tr("sACN carries no timecode");
        if (artNet) t.artNet = e->id;
    }
}

// On the owner's thread: the frame read
void Timecodes::read(quint64 id, const QString &protocol, const QString &from, const pxs::core::timecode::Timecode &tc)
{
    const auto i = m_clocks.find(id);
    if (i == m_clocks.end()) return;
    i->second.clock->received(tc);
    i->second.last = QString::fromStdString(tc.toString());
    if (heard) heard(protocol, from, tc);
}

std::vector<pxs::core::device::Endpoint> Timecodes::artNetInputs() const
{
    std::vector<pxs::core::device::Endpoint> out;
    for (const auto &output : m_context.devices.dmxOutputs())
        if (const auto *e = m_context.devices.endpoint(dev::Devices::dmxEndpointOf(output.id)); e && output.protocol == pxs::dmx::Protocol::ArtNet)
            out.push_back(*e);
    return out;
}

std::optional<pxs::dmx::Protocol> Timecodes::dmxProtocol(quint64 endpoint) const
{
    for (const auto &output : m_context.devices.dmxOutputs())
        if (dev::Devices::dmxEndpointOf(output.id) == endpoint) return output.protocol;
    return std::nullopt;
}

} // namespace pxs::devicemanager
