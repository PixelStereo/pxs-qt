// The pxs device manager with every page of the toolkit: OSC, OSCQuery, MIDI, DMX outputs and fixtures, timecode, audio, the ports,
// and a log of what goes through. What is made is kept from one run to the next, and every change is one step of undo
#include <pxs/App.h>
#include <pxs/Devices.h>
#include <pxs/Theme.h>
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/Fixtures.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/PortsPage.h>
#include <pxs/devicemanager/RailIcons.h>

#include <QApplication>
#include <QAudioDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPlainTextEdit>
#include <QSettings>

using namespace pxs::devicemanager;

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    qt.setOrganizationName("pxs");
    qt.setApplicationName("pxs-example-devices");
    pxs::apply(qt, pxs::graphite());
    pxs::App app("Devices");
    app.serve();
    pxs::dmx::Sender sender; // streams the DMX outputs
    pxs::devices::Devices devices(app.core().loop(), "Devices", app.httpPort()); // never offered to itself
    devices.setOwnOscPort(app.oscPort());
    devices.setApplicationMidi("Devices");
    devices.setAudioLister([](bool inputs) {
        QStringList names;
        for (const QAudioDevice &d : inputs ? QMediaDevices::audioInputs() : QMediaDevices::audioOutputs()) names << d.description();
        return names;
    });
    devices.startDiscovery();

    Context context(devices, "Devices");
    Timecodes clocks(context);
    Manager manager(context);
    auto *dmx = new DmxPage(context, sender);
    // The rail: each page with how many devices it has (its badge)
    const auto many = [&devices](Kind kind) {
        return [&devices, kind] { int n = 0; for (const auto *d : devices.all()) n += d->kind == kind; return n; };
    };
    const auto page = [&manager](const char *name, auto icon, QWidget *widget, std::optional<Kind> kind, std::function<int()> count = {},
                                 std::function<bool()> active = {}) {
        manager.addPage({name, {}, icon, widget, kind, QStringLiteral("Muted: nothing of this kind is sent or heard."), count, active});
    };
    page("OSC", railicons::osc, new OscPage(context), Kind::Osc, many(Kind::Osc));
    page("OSCQuery", railicons::oscquery, new OscQueryPage(context), Kind::OscQuery, many(Kind::OscQuery));
    page("MIDI", railicons::midi, new MidiPage(context), Kind::Midi, many(Kind::Midi));
    page("DMX", railicons::dmx, dmx, Kind::Dmx);
    page("Fixtures", railicons::dmx, new FixturePage(context), std::nullopt, many(Kind::Dmx));
    page("Timecode", railicons::timecode, new TimecodePage(context, clocks), Kind::Timecode, many(Kind::Timecode),
         [&clocks] { return clocks.midiRoutes() + clocks.audioRoutes() > 0; });
    page("Audio", railicons::audio, new AudioPage(context), Kind::Audio, many(Kind::Audio));
    page("Ports", railicons::ports, new PortsPage(context), std::nullopt);

    // What the manager says it does, line by line
    auto *log = new QPlainTextEdit;
    log->setReadOnly(true);
    log->setMaximumBlockCount(1000);
    const auto say = [log](const QString &line) { log->appendPlainText(line); };
    const auto values = [](const QJsonArray &v) { return QString::fromUtf8(QJsonDocument(v).toJson(QJsonDocument::Compact)); };
    context.remoteWrote = [=](const QString &server, const QString &path, const QJsonArray &v) { say(server + " ← " + path + " " + values(v)); };
    context.remoteReceived = [=](const QString &server, const QString &path, const QJsonArray &v) { say(server + " → " + path + " " + values(v)); };
    context.router.sentOsc = [say](const auto &, const QString &path, double v) { say("OSC ← " + path + " " + QString::number(v)); };
    context.router.sentMidi = [say](const QString &port, const std::vector<uint8_t> &m) {
        say(port + " ← " + QByteArray(reinterpret_cast<const char *>(m.data()), qsizetype(m.size())).toHex(' '));
    };
    dmx->heard = say;
    clocks.heard = [say](const QString &protocol, const QString &from, const auto &tc) {
        say(protocol + " " + from + " → " + QString::fromStdString(tc.toString()));
    };
    page("Log", railicons::log, log, std::nullopt);

    // Kept from one run to the next: the clocks before the devices, then what the DMX page holds
    QSettings settings;
    const auto read = [&settings](const char *key) { return QJsonDocument::fromJson(settings.value(key).toByteArray()); };
    const auto write = [&settings](const char *key, const QJsonDocument &json) { settings.setValue(key, json.toJson()); };
    if (settings.contains("devices")) {
        clocks.fromJson(read("timecodes").object());
        devices.fromJson(read("devices").object());
        QList<pxs::dmx::Output> outputs;
        for (const auto &o : read("outputs").array()) outputs << pxs::dmx::Output::fromJson(o.toObject());
        dmx->setOutputs(outputs);
        const QJsonArray in = read("inputs").array();
        if (in.size() == 2) dmx->setInputs({DmxInput::fromJson(in[0].toObject(), false), DmxInput::fromJson(in[1].toObject(), true)});
    }
    QObject::connect(&qt, &QApplication::aboutToQuit, &manager, [&] {
        write("timecodes", QJsonDocument(clocks.toJson()));
        write("devices", QJsonDocument(devices.toJson()));
        QJsonArray outputs, inputs;
        for (const auto &o : dmx->outputs()) outputs << o.toJson();
        for (const auto &i : dmx->inputs()) inputs << i.toJson();
        write("outputs", QJsonDocument(outputs));
        write("inputs", QJsonDocument(inputs));
    });

    manager.setWindowTitle("Devices — pxs example");
    manager.resize(1100, 700);
    manager.show();
    return qt.exec();
}
