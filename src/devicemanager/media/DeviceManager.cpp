#include <pxs/devicemanager/DeviceManager.h>

#include <pxs/devicemanager/Fixtures.h>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/PortsPage.h>
#include <pxs/devicemanager/RailIcons.h>

#include <QAudioDevice>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QPlainTextEdit>
#include <QSettings>
#include <QVBoxLayout>

namespace pxs::devicemanager {

DeviceManager::DeviceManager(dev::Devices &devices, const QString &appName, QWidget *parent)
    : QWidget(parent), m_context(devices, appName), m_clocks(m_context), m_manager(new Manager(m_context, this)),
      m_dmx(new DmxPage(m_context, m_sender))
{
    setWindowTitle(tr("Device Manager"));
    resize(1100, 700);
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(m_manager);
    devices.setAudioLister([](bool inputs) {
        QStringList names;
        for (const QAudioDevice &d : inputs ? QMediaDevices::audioInputs() : QMediaDevices::audioOutputs()) names << d.description();
        return names;
    });

    // The rail: each page with how many devices it has (its badge)
    const auto many = [&devices](Kind kind) {
        return [&devices, kind] { int n = 0; for (const auto *d : devices.all()) n += d->kind == kind; return n; };
    };
    const auto page = [this](const QString &name, auto icon, QWidget *widget, std::optional<Kind> kind, std::function<int()> count = {},
                             std::function<bool()> active = {}) {
        m_manager->addPage({name, {}, icon, widget, kind, tr("Muted: nothing of this kind is sent or heard."), count, active});
    };
    page(tr("OSC"), railicons::osc, new OscPage(m_context), Kind::Osc, many(Kind::Osc));
    page(tr("OSCQuery"), railicons::oscquery, new OscQueryPage(m_context), Kind::OscQuery, many(Kind::OscQuery));
    page(tr("MIDI"), railicons::midi, new MidiPage(m_context), Kind::Midi, many(Kind::Midi));
    page(tr("DMX"), railicons::dmx, m_dmx, Kind::Dmx);
    page(tr("Fixtures"), railicons::dmx, new FixturePage(m_context), std::nullopt, many(Kind::Dmx));
    page(tr("Timecode"), railicons::timecode, new TimecodePage(m_context, m_clocks), Kind::Timecode, many(Kind::Timecode),
         [this] { return m_clocks.midiRoutes() + m_clocks.audioRoutes() > 0; });
    page(tr("Audio"), railicons::audio, new AudioPage(m_context), Kind::Audio, many(Kind::Audio));
    page(tr("Ports"), railicons::ports, new PortsPage(m_context), std::nullopt);

    // What the manager says it does, line by line
    auto *log = new QPlainTextEdit;
    log->setReadOnly(true);
    log->setMaximumBlockCount(1000);
    const auto say = [log](const QString &line) { log->appendPlainText(line); };
    const auto values = [](const QJsonArray &v) { return QString::fromUtf8(QJsonDocument(v).toJson(QJsonDocument::Compact)); };
    m_context.remoteWrote = [=](const QString &server, const QString &path, const QJsonArray &v) { say(server + " ← " + path + " " + values(v)); };
    m_context.remoteReceived = [=](const QString &server, const QString &path, const QJsonArray &v) { say(server + " → " + path + " " + values(v)); };
    m_context.router.sentOsc = [say](const auto &, const QString &path, double v) { say("OSC ← " + path + " " + QString::number(v)); };
    m_context.router.sentMidi = [say](const QString &port, const std::vector<uint8_t> &m) {
        say(port + " ← " + QByteArray(reinterpret_cast<const char *>(m.data()), qsizetype(m.size())).toHex(' '));
    };
    m_dmx->heard = say;
    m_clocks.heard = [say](const QString &protocol, const QString &from, const auto &tc) {
        say(protocol + " " + from + " → " + QString::fromStdString(tc.toString()));
    };
    page(tr("Log"), railicons::log, log, std::nullopt);
}

DeviceManager::~DeviceManager()
{
    // The log goes with the pages: nothing is to be said to it any more
    m_context.remoteWrote = m_context.remoteReceived = nullptr;
    m_context.router.sentOsc = nullptr;
    m_context.router.sentMidi = nullptr;
    m_clocks.heard = nullptr;
    delete m_manager; // the pages before what they use
}

QJsonObject DeviceManager::toJson() const
{
    QJsonArray outputs, inputs;
    for (const auto &o : m_dmx->outputs()) outputs << o.toJson();
    for (const auto &i : m_dmx->inputs()) inputs << i.toJson();
    return {{"timecodes", m_clocks.toJson()}, {"devices", m_context.devices.toJson()}, {"outputs", outputs}, {"inputs", inputs}};
}

void DeviceManager::fromJson(const QJsonObject &json)
{
    if (!json.contains("devices")) return; // nothing kept yet
    m_clocks.fromJson(json["timecodes"].toObject()); // before the devices
    m_context.devices.fromJson(json["devices"].toObject());
    QList<pxs::dmx::Output> outputs;
    for (const auto &o : json["outputs"].toArray()) outputs << pxs::dmx::Output::fromJson(o.toObject());
    m_dmx->setOutputs(outputs);
    const QJsonArray in = json["inputs"].toArray();
    if (in.size() == 2) m_dmx->setInputs({DmxInput::fromJson(in[0].toObject(), false), DmxInput::fromJson(in[1].toObject(), true)});
}

void DeviceManager::keepInSettings(const QString &key)
{
    fromJson(QJsonDocument::fromJson(QSettings().value(key).toByteArray()).object());
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this, key] { QSettings().setValue(key, QJsonDocument(toJson()).toJson()); });
}

} // namespace pxs::devicemanager
