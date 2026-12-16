// The pxs device manager in a window of its own application: what is on the network is found, and OSC, OSCQuery, MIDI and DMX
// devices are added, patched and driven. Every change is one step of undo
#include <pxs/App.h>
#include <pxs/Devices.h>
#include <pxs/Theme.h>
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/RailIcons.h>

#include <QApplication>

using namespace pxs::devicemanager;

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    pxs::apply(qt, pxs::graphite());
    pxs::App app("Devices");
    app.serve();
    pxs::devices::Devices devices(app.core().loop(), "Devices", app.httpPort()); // never offered to itself
    devices.setOwnOscPort(app.oscPort());
    devices.setApplicationMidi("Devices");
    devices.startDiscovery();

    Context context(devices, "Devices");
    Manager manager(context);
    manager.addPage({"OSC", {}, railicons::osc, new OscPage(context), Kind::Osc, "Nothing is sent over OSC.", {}, {}});
    manager.addPage({"OSCQuery", {}, railicons::oscquery, new OscQueryPage(context), Kind::OscQuery, "Nothing is sent to servers.", {}, {}});
    manager.addPage({"MIDI", {}, railicons::midi, new MidiPage(context), Kind::Midi, "No MIDI is sent.", {}, {}});
    manager.addPage({"DMX", {}, railicons::dmx, new DmxPage(context), Kind::Dmx, "No DMX is sent.", {}, {}});
    manager.setWindowTitle("Devices — pxs example");
    manager.resize(1000, 640);
    manager.show();
    return qt.exec();
}
