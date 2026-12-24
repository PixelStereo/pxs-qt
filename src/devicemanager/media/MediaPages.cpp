#include <pxs/devicemanager/RailIcons.h>

#include <QAudioDevice>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/PeakHold.h>

#include "../LogNames.h"
#include <pxs/core/device/routing.h>
#include <pxs/devicemanager/Absent.h>

#include <pxs/devicemanager/AudioGen.h>

#include <pxs/Midi.h>
#include <pxs/Theme.h>

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QMenu>
#include <QFrame>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>
#include <set>
#include <memory>
#include <vector>
#include <string>
#include <algorithm>

namespace pxs::devicemanager {

// ---- Timecode

namespace {

QString protocolOf(Kind kind)
{
    return kind == Kind::Midi ? QStringLiteral("MTC") : kind == Kind::Audio ? QStringLiteral("LTC") : QStringLiteral("Art-Net");
}

} // namespace

TimecodePage::TimecodePage(Context &context, Timecodes &timecodes)
    : TimecodeOutputsPage(context, tr("No timecode yet.\nPress + to make a clock, or to read one from MIDI (MTC), audio (LTC) or Art-Net.")), m_timecodes(timecodes)
{
    connect(&context.router, &Router::muteChanged, this, [this] { refresh(); });
}

std::vector<ListPage::Row> TimecodePage::list() const
{
    std::vector<Row> out;
    for (const Device *d : m_context.devices.all()) {
        if (d->kind != Kind::Timecode) continue;
        QString where =
            tr("%1 · generator").arg(QString::fromStdString(pxs::core::timecode::Timecode::rateName(m_timecodes.settings(d->id).rate)));
        int sends = 0;
        bool absent = false;
        for (const Patch &p : d->patches) {
            if (p.direction == Direction::Out) ++sends;
            else if (const Endpoint *e = m_context.devices.endpoint(p.endpoint)) {
                absent = ports::missing(m_context.devices, *e);
                where = tr("%1 · %2").arg(protocolOf(e->kind), ports::describe(m_context.devices, *e));
            } else {
                absent = true;
                where = m_timecodes.listening(d->id);
            }
        }
        if (sends) where += tr("  → %1").arg(sends);
        out.push_back({d->id, qs(d->name), where, m_timecodes.online(d->id), absent});
    }
    return out;
}

void TimecodePage::setSource(quint64 id, const std::optional<Endpoint> &from)
{
    m_context.history.edit(tr("Edit Timecode"), [&] {
        const Device *d = m_context.devices.find(id);
        if (!d) return;
        const std::vector<Patch> patches = d->patches;
        for (const Patch &p : patches)
            if (p.direction == Direction::In) ports::disconnect(m_context.devices, id, p);
        if (from) connectClock(id, *from, Direction::In);
        for (const Patch &p : patches)
            if (p.direction == Direction::In) forget(p.endpoint);
    });
    refresh();
}

QString TimecodePage::outputState(quint64 id, const Patch &p) const { return m_timecodes.status(id, p); }

QString TimecodePage::signature(quint64 id) const
{
    const Device *d = m_context.devices.find(id);
    if (!d) return {};
    QStringList parts;
    for (const Patch &p : d->patches) // what it is sent to is followed in place, so that the outputs stay open while they are switched
        if (p.direction == Direction::In)
            parts << QStringLiteral("%1/%2/%3/%4").arg(p.endpoint).arg(int(p.direction)).arg(p.channel).arg(m_context.devices.endpoint(p.endpoint) != nullptr);
    return parts.join(QLatin1Char(';'));
}

QString TimecodePage::offered(quint64 id) const
{
    QStringList parts{TimecodeOutputsPage::offered(id)};
    for (const Endpoint &e : m_timecodes.artNetInputs()) parts << qs(e.key());
    return parts.join(QLatin1Char(';'));
}

QWidget *TimecodePage::inspect(quint64 id)
{
    const Device *d = m_context.devices.find(id);
    if (!d) return nullptr;
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    auto *form = new QFormLayout;
    nameField(form, [this, id] { return m_context.devices.nameOf(id); }, [this, id](const QString &name) { renameDevice(id, name); });

    std::optional<Endpoint> in;
    bool removed = false; // it reads a DMX output that is no longer there
    for (const Patch &p : d->patches)
        if (p.direction == Direction::In) {
            if (const Endpoint *e = m_context.devices.endpoint(p.endpoint)) in = *e;
            else removed = true;
        }

    auto *source = new QComboBox;
    source->setObjectName(QStringLiteral("source"));
    auto choices = std::make_shared<std::vector<std::optional<Endpoint>>>();
    source->addItem(tr("Generator"));
    choices->push_back(std::nullopt);
    for (const Endpoint &e : midiPorts(true)) {
        source->addItem(tr("MTC · %1").arg(ports::describe(m_context.devices, e)));
        if (ports::missing(m_context.devices, e)) absent::mark(source, source->count() - 1);
        choices->push_back(e);
    }
    for (const Endpoint &e : audioPorts(true)) {
        source->addItem(tr("LTC · %1").arg(ports::label(e)));
        choices->push_back(e);
    }
    for (const Endpoint &e : m_timecodes.artNetInputs()) {
        source->addItem(tr("Art-Net · %1").arg(ports::label(e)));
        choices->push_back(e);
    }
    int current = 0;
    for (size_t i = 1; i < choices->size(); ++i)
        if (in && (*choices)[i]->kind == in->kind && (*choices)[i]->key() == in->key()) current = int(i);
    if (in && !current) { // the input it reads is not on this machine now
        source->addItem(tr("%1 · %2 (not here)").arg(protocolOf(in->kind), ports::label(*in)));
        choices->push_back(in);
        current = source->count() - 1;
        absent::mark(source, current);
    }
    if (removed) { // until another source is chosen
        source->addItem(m_timecodes.listening(id));
        current = source->count() - 1;
        absent::mark(source, current);
    }
    source->setCurrentIndex(current);
    absent::follow(source);
    form->addRow(tr("Source"), source);
    connect(source, &QComboBox::activated, page, [this, id, choices](int i) {
        if (i >= 0 && size_t(i) < choices->size()) setSource(id, (*choices)[size_t(i)]);
    });

    QLabel *listening = nullptr;
    if (in || removed) {
        listening = new QLabel(m_timecodes.listening(id));
        form->addRow(tr("Listening to"), listening);
    } else {
        const auto s = m_timecodes.settings(id);
        auto *rate = new QComboBox;
        rate->setObjectName(QStringLiteral("rate"));
        for (int r = 0; r < 4; ++r)
            rate->addItem(QString::fromStdString(pxs::core::timecode::Timecode::rateName(pxs::core::timecode::TcRate(r))));
        rate->setCurrentIndex(int(s.rate));
        auto *start = new QLineEdit(s.start);
        start->setObjectName(QStringLiteral("start"));
        auto *run = new QCheckBox(tr("Run"));
        run->setObjectName(QStringLiteral("run"));
        run->setChecked(s.run);
        auto *back = new QPushButton(tr("Back to start"));
        auto *row = new QHBoxLayout;
        row->addWidget(run);
        row->addWidget(back);
        row->addStretch(1);
        form->addRow(tr("Rate"), rate);
        form->addRow(tr("Start"), start);
        form->addRow(QString(), row);
        const auto apply = [this, id, rate, start, run] {
            auto edited = m_timecodes.settings(id);
            edited.rate = pxs::core::timecode::TcRate(rate->currentIndex());
            if (pxs::core::timecode::Timecode::parse(start->text().toStdString(), edited.rate)) edited.start = start->text();
            else start->setText(edited.start);
            start->setModified(false); // entered: no longer being typed
            edited.run = run->isChecked();
            m_context.history.edit(tr("Edit Timecode"), [&] { m_timecodes.setSettings(id, edited); });
            refresh();
        };
        connect(rate, &QComboBox::activated, page, apply);
        connect(start, &QLineEdit::editingFinished, page, apply);
        connect(run, &QCheckBox::toggled, page, apply);
        connect(back, &QPushButton::clicked, page, [this, id] { m_timecodes.locate(id); });
    }
    v->addLayout(form);

    auto *clock = new QLabel(m_timecodes.text(id));
    clock->setObjectName(QStringLiteral("clock"));
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSize(48);
    clock->setFont(f);
    clock->setAlignment(Qt::AlignCenter);
    v->addWidget(clock, 1);

    // Where it is sent: MTC on MIDI ports, LTC on a channel of audio outputs, and what the host adds
    QVBoxLayout *sends = nullptr;
    const auto follow = addOutputs(v, page, id, &sends);
    std::vector<std::pair<QString, QLabel *>> extraStates;
    for (const TimecodeExtra &extra : m_timecodes.extras()) {
        auto *box = new QCheckBox(extra.label);
        box->setObjectName(QStringLiteral("extraBox"));
        box->setChecked(m_timecodes.settings(id).extras.contains(extra.label));
        auto *state = new QLabel;
        extraStates.push_back({extra.label, state});
        auto *extraRow = new QHBoxLayout;
        extraRow->addWidget(box);
        extraRow->addWidget(state, 1);
        sends->addLayout(extraRow);
        connect(box, &QCheckBox::toggled, page, [this, id, label = extra.label](bool on) {
            auto s = m_timecodes.settings(id);
            s.extras.removeAll(label);
            if (on) s.extras << label;
            m_context.history.edit(tr("Edit Timecode"), [&] { m_timecodes.setSettings(id, s); });
        });
    }

    auto *beat = new QTimer(page);
    connect(beat, &QTimer::timeout, page, [this, id, clock, follow, listening, extraStates] {
        clock->setText(m_timecodes.text(id));
        if (listening) listening->setText(m_timecodes.listening(id));
        follow();
        for (const auto &[label, state] : extraStates) state->setText(m_timecodes.extraStatus(id, label));
    });
    beat->start(40);
    return page;
}

// ---- Audio: the rows are ports

AudioPage::AudioPage(Context &context)
    : ListPage(context, Kind::Audio, tr("No audio device yet.\nPress + to choose one of this machine: its level shows, and a timecode can be sent on it."))
{
    connect(&context.router, &Router::muteChanged, this, [this] { refresh(); });
    connect(&m_media, &QMediaDevices::audioInputsChanged, this, [this] { refresh(); });
    connect(&m_media, &QMediaDevices::audioOutputsChanged, this, [this] { refresh(); });
}

bool AudioPage::there(const Endpoint &e) const
{
    const QString name = qs(e.audioDevice);
    return name == QLatin1String("@default") || m_context.devices.audioDeviceNames(true).contains(name)
        || m_context.devices.audioDeviceNames(false).contains(name);
}

std::vector<ListPage::Row> AudioPage::list() const
{
    std::vector<Row> out;
    for (const Endpoint *e : m_context.devices.endpoints())
        if (e->kind == Kind::Audio) out.push_back({e->id, qs(e->name), ports::describe(m_context.devices, *e), there(*e), ports::missing(m_context.devices, *e)});
    return out;
}

quint64 AudioPage::create()
{
    // The first device of the machine that has no row yet
    QStringList names{QStringLiteral("@default")};
    for (const bool inputs : {true, false})
        for (const QString &name : m_context.devices.audioDeviceNames(inputs))
            if (!names.contains(name)) names << name;
    for (const QString &name : names) {
        if (ports::find(m_context.devices, ports::audio(name))) continue;
        quint64 id = 0;
        m_context.history.edit(tr("New Audio Port"), [&] { id = m_context.devices.addEndpoint(ports::audio(name)); });
        return id;
    }
    return 0;
}

bool AudioPage::removable(quint64 id) const
{
    return ports::users(m_context.devices, id).empty();
}

void AudioPage::destroy(quint64 id)
{
    m_context.history.edit(tr("Remove Audio Port"), [&] { m_context.devices.removeEndpoint(id); });
}

QString AudioPage::signature(quint64 id) const
{
    const Endpoint *e = m_context.devices.endpoint(id);
    if (!e) return {};
    QString users;
    for (const Device *d : ports::users(m_context.devices, id)) users += qs(d->name) + QLatin1Char(';');
    return users + qs(e->audioDevice) + (m_context.router.muted(Kind::Audio) ? QStringLiteral(";muted") : QString());
}

QString AudioPage::offered(quint64) const
{
    return m_context.devices.audioDeviceNames(true).join(QLatin1Char(',')) + QLatin1Char(';') + m_context.devices.audioDeviceNames(false).join(QLatin1Char(','));
}

QWidget *AudioPage::inspect(quint64 eid)
{
    const Endpoint *e = m_context.devices.endpoint(eid);
    // Muted: no input is read and no test signal plays
    if (!e || m_context.router.muted(Kind::Audio)) return nullptr;
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    auto *form = new QFormLayout;
    nameField(form, [this, eid] {
        const Endpoint *now = m_context.devices.endpoint(eid);
        return now ? qs(now->name) : QString();
    }, [this, eid](const QString &name) {
        const Endpoint *now = m_context.devices.endpoint(eid);
        if (!now) return;
        Endpoint copy = *now;
        copy.name = ss(name);
        m_context.history.edit(tr("Rename"), [&] { m_context.devices.setEndpoint(copy); });
    });
    // One line for each device of the machine, said to be an input, an output or both
    auto *device = new QComboBox;
    device->setObjectName(QStringLiteral("audioDevice"));
    device->addItem(tr("System default"), QStringLiteral("@default"));
    const QStringList inputs = m_context.devices.audioDeviceNames(true), outputs = m_context.devices.audioDeviceNames(false);
    QStringList names = inputs;
    for (const QString &n : outputs)
        if (!names.contains(n)) names << n;
    for (const QString &n : names)
        device->addItem(inputs.contains(n) && outputs.contains(n) ? tr("%1 (in/out)").arg(n) : inputs.contains(n) ? tr("%1 (in)").arg(n) : tr("%1 (out)").arg(n), n);
    const QString kept = qs(e->audioDevice);
    if (!kept.isEmpty() && device->findData(kept) < 0) {
        device->addItem(tr("%1 (not here)").arg(kept), kept);
        absent::mark(device, device->count() - 1);
    }
    device->setCurrentIndex(std::max(0, device->findData(kept)));
    absent::follow(device);
    form->addRow(tr("Device"), device);
    QStringList users;
    for (const Device *d : ports::users(m_context.devices, eid)) users << qs(d->name);
    if (!users.isEmpty()) {
        auto *used = new QLabel(tr("%1. Another device chosen here takes them along; to remove this port, disconnect them first.").arg(users.join(QStringLiteral(", "))));
        used->setObjectName(QStringLiteral("usedBy"));
        used->setWordWrap(true);
        form->addRow(tr("Used by"), used);
    }
    connect(device, &QComboBox::activated, page, [this, device, eid] {
        const QString name = device->currentData().toString();
        quint64 now = eid;
        m_context.history.edit(tr("Reconnect"), [&] { now = ports::retargetAudio(m_context.devices, eid, name); });
        QTimer::singleShot(0, this, [this, now] { refresh(); select(now); });
    });
    v->addLayout(form);

    const QString chosen = kept.isEmpty() ? QStringLiteral("@default") : kept;
    // The level of what comes in (in dB: the bar, the peak that is held a second, and a mark when it reached full scale)
    if (chosen == QLatin1String("@default") || inputs.contains(chosen)) {
        auto *level = new QProgressBar;
        level->setRange(0, 1000);
        level->setTextVisible(false);
        auto *reading = new QLabel(QStringLiteral("—"));
        v->addWidget(new QLabel(tr("Input level")));
        v->addWidget(level);
        v->addWidget(reading);
        auto *tap = new AudioTap(chosen, page);
        if (!tap->ok()) reading->setText(tap->error());
        QElapsedTimer clock;
        clock.start();
        tap->setCallback([level, reading, clock, peak = PeakHold()](const float *s, size_t n) mutable {
            double sum = 0, top = 0;
            for (size_t i = 0; i < n; ++i) {
                sum += double(s[i]) * s[i];
                top = std::max(top, double(std::fabs(s[i])));
            }
            const auto db = [](double x) { return x > 1e-6 ? 20 * std::log10(x) : -120.0; };
            const double rms = db(n ? std::sqrt(sum / double(n)) : 0);
            peak.hear(top, clock.elapsed());
            level->setValue(int(std::clamp((rms + 60) / 60, 0.0, 1.0) * 1000));
            reading->setText(tr("%1 dB   peak %2 dB%3")
                                 .arg(rms, 0, 'f', 1)
                                 .arg(db(peak.top), 0, 'f', 1)
                                 .arg(peak.clipped ? tr("   ● clip") : QString()));
            QPalette palette = reading->palette();
            palette.setColor(QPalette::WindowText, peak.clipped ? pxs::current().bad : QPalette().color(QPalette::WindowText));
            reading->setPalette(palette);
        });
    }

    // The signal to send: on the output of the device, on one channel or both. It starts low
    if (chosen == QLatin1String("@default") || outputs.contains(chosen)) {
        auto *test = new QGroupBox(tr("Test signal"));
        auto *tf = new QFormLayout(test);
        auto *signal = new QComboBox;
        signal->addItem(tr("Pink noise"), int(audiogen::Signal::Pink));
        signal->addItem(tr("White noise"), int(audiogen::Signal::White));
        signal->addItem(tr("Tone"), int(audiogen::Signal::Tone));
        signal->addItem(tr("Beep"), int(audiogen::Signal::Beep));
        auto *freq = new QSpinBox;
        freq->setRange(20, 20000);
        freq->setValue(1000);
        freq->setSuffix(tr(" Hz"));
        auto *gain = new QSpinBox;
        gain->setRange(-80, 0);
        gain->setValue(-30);
        gain->setSuffix(tr(" dB"));
        auto *chans = new QComboBox;
        chans->addItem(tr("Left and right"), int(audiogen::Channels::Both));
        chans->addItem(tr("Left"), int(audiogen::Channels::Left));
        chans->addItem(tr("Right"), int(audiogen::Channels::Right));
        auto *play = new QPushButton(tr("Play"));
        play->setCheckable(true);
        auto *fail = new QLabel;
        tf->addRow(tr("Signal"), signal);
        tf->addRow(tr("Frequency"), freq);
        tf->addRow(tr("Level"), gain);
        tf->addRow(tr("Channels"), chans);
        tf->addRow(play);
        tf->addRow(fail);
        v->addWidget(test);
        auto *player = new audiogen::Player(page);
        const auto apply = [=] {
            const auto sig = audiogen::Signal(signal->currentData().toInt());
            freq->setEnabled(sig == audiogen::Signal::Tone || sig == audiogen::Signal::Beep);
            player->configure(sig, freq->value(), gain->value(), audiogen::Channels(chans->currentData().toInt()));
        };
        apply();
        connect(signal, &QComboBox::currentIndexChanged, page, apply);
        connect(chans, &QComboBox::currentIndexChanged, page, apply);
        connect(freq, &QSpinBox::valueChanged, page, apply);
        connect(gain, &QSpinBox::valueChanged, page, apply);
        connect(play, &QPushButton::toggled, page, [=](bool on) {
            if (on) {
                if (!player->start(chosen, audiogen::Signal(signal->currentData().toInt()), freq->value(), gain->value(), audiogen::Channels(chans->currentData().toInt()))) {
                    fail->setText(player->error);
                    const QSignalBlocker b(play);
                    play->setChecked(false);
                    return;
                }
                fail->clear();
                apply();
            } else {
                player->stop();
            }
            play->setText(on ? QObject::tr("Stop") : QObject::tr("Play"));
        });
    }
    v->addStretch(1);
    return page;
}

namespace pages {

static QString standard(const char *source) { return QCoreApplication::translate("pxs", source); }

Manager::Page timecode(Context &context, Timecodes &timecodes)
{
    QString tip = standard("Clocks, read from MIDI, audio or Art-Net and sent as MTC and LTC");
    for (const TimecodeExtra &extra : timecodes.extras()) tip += QStringLiteral(", ") + extra.label; // the application's own outputs
    return {standard("Timecode"), tip, railicons::timecode,
            new TimecodePage(context, timecodes), Kind::Timecode,
            standard("No timecode is read or sent. The clocks and their settings are kept."), count(context, Kind::Timecode),
            [&context, &timecodes] {
                for (const auto *d : context.devices.all())
                    if (d->kind == Kind::Timecode && timecodes.online(d->id)) return true;
                return false;
            }};
}

Manager::Page audio(Context &context)
{
    auto &devices = context.devices;
    if (devices.audioDeviceNames(true).isEmpty() && devices.audioDeviceNames(false).isEmpty())
        devices.setAudioLister([](bool inputs) {
            QStringList names;
            for (const QAudioDevice &d : inputs ? QMediaDevices::audioInputs() : QMediaDevices::audioOutputs()) names << d.description();
            return names;
        });
    return {standard("Audio"), standard("The audio devices of the machine and their level"), railicons::audio, new AudioPage(context),
            Kind::Audio, standard("No input is listened to, no test signal is played, and no LTC is read or sent."),
            [&devices] {
                int n = 0;
                for (const auto *e : devices.endpoints()) n += e->kind == Kind::Audio;
                return n;
            },
            [&devices] {
                for (const auto *e : devices.endpoints())
                    if (e->kind == Kind::Audio && devices.endpointOnline(e->id)) return true;
                return false;
            }};
}

Manager::Page log(Context &context, DmxPage &dmx, Timecodes &timecodes)
{
    const Manager::Page page = log(context);
    EventLog *events = &static_cast<LogPage *>(page.widget)->log();
    dmx.heard = [events](const QString &line) { events->append(EventLog::DmxIn, line); };
    timecodes.heard = [events, &context](const QString &protocol, const QString &from, const pxs::core::timecode::Timecode &tc) {
        if (!events->wants(EventLog::TimecodeIn)) return;
        const auto who = devicesOn(context, Kind::Timecode, Direction::In, [&](const auto &e) { // the clocks that read this source
            return from == ports::label(e) || from == qs(e.midiPort) || from == qs(e.audioDevice)
                || (e.isVirtual() && from == qs(pxs::core::device::virtualPortName(e, Direction::In)));
        });
        events->append(EventLog::TimecodeIn, QStringLiteral("%1 \u00b7 %2 \u00b7 %3").arg(protocol, from, QString::fromStdString(tc.toString())), who);
    };
    return page;
}

} // namespace pages

QJsonObject save(const Context &context, const DmxPage &dmx, const Timecodes &timecodes)
{
    QJsonArray outputs, inputs;
    for (const auto &o : dmx.outputs()) outputs << pxs::dmx::outputToJson(o);
    for (const auto &i : dmx.inputs()) inputs << i.toJson();
    return {{"timecodes", timecodes.toJson()}, {"devices", context.devices.toJson()}, {"outputs", outputs}, {"inputs", inputs}};
}

void load(const QJsonObject &json, Context &context, DmxPage &dmx, Timecodes &timecodes)
{
    if (!json.contains("devices")) return; // nothing kept yet
    timecodes.fromJson(json["timecodes"].toObject()); // before the devices
    context.devices.fromJson(json["devices"].toObject());
    QList<pxs::dmx::Output> outputs;
    for (const auto &o : json["outputs"].toArray()) outputs << pxs::dmx::outputFromJson(o.toObject());
    dmx.setOutputs(outputs);
    const QJsonArray in = json["inputs"].toArray();
    if (in.size() == 2) dmx.setInputs({DmxInput::fromJson(in[0].toObject(), false), DmxInput::fromJson(in[1].toObject(), true)});
}

void keepInSettings(Context &context, DmxPage &dmx, Timecodes &timecodes, const QString &key)
{
    load(QJsonDocument::fromJson(QSettings().value(key).toByteArray()).object(), context, dmx, timecodes);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, &dmx, [&context, &dmx, &timecodes, key] {
        QSettings().setValue(key, QJsonDocument(save(context, dmx, timecodes)).toJson());
    });
}

} // namespace pxs::devicemanager
