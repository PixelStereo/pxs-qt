// The whole pxs device manager: OSC, OSCQuery, MIDI, DMX, timecode, audio and the ports. What is made is kept from one run to the
// next, and every change is one step of undo
#include <pxs/App.h>
#include <pxs/Devices.h>
#include <pxs/Theme.h>
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/PortsPage.h>
#include <pxs/devicemanager/RailIcons.h>

#include <QApplication>
#include <QAudioDevice>
#include <QJsonArray>
#include <QJsonDocument>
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
    manager.addPage({"OSC", {}, railicons::osc, new OscPage(context), Kind::Osc, "Nothing is sent over OSC.", {}, {}});
    manager.addPage({"OSCQuery", {}, railicons::oscquery, new OscQueryPage(context), Kind::OscQuery, "Nothing is sent to servers.", {}, {}});
    manager.addPage({"MIDI", {}, railicons::midi, new MidiPage(context), Kind::Midi, "No MIDI is sent.", {}, {}});
    manager.addPage({"DMX", {}, railicons::dmx, dmx, Kind::Dmx, "No DMX is sent.", {}, {}});
    manager.addPage({"Timecode", {}, railicons::timecode, new TimecodePage(context, clocks), Kind::Timecode, "No timecode is sent.", {}, {}});
    manager.addPage({"Audio", {}, railicons::audio, new AudioPage(context), Kind::Audio, "No audio is sent.", {}, {}});
    manager.addPage({"Ports", {}, railicons::ports, new PortsPage(context), std::nullopt, {}, {}, {}});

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
