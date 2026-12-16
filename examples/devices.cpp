// The pxs device manager as an application: the standard pages, one line each. An application takes those it wants and adds its own
#include <pxs/App.h>
#include <pxs/Theme.h>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/StandardPages.h>

#include <QApplication>

using namespace pxs::devicemanager;

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    qt.setOrganizationName("pxs");
    qt.setApplicationName("Device Manager");
    pxs::apply(qt, pxs::graphite());
    pxs::App app("Device Manager");
    app.serve();

    pxs::devices::Devices devices(app.core().loop(), qt.applicationName(), app.httpPort()); // never offered to itself
    devices.setOwnOscPort(app.oscPort());
    devices.setApplicationMidi(qt.applicationName());
    devices.startDiscovery();

    pxs::dmx::Sender sender; // streams the DMX outputs
    Context context(devices, qt.applicationName());
    Timecodes clocks(context); // pxs-core's clocks, read and sent
    Manager manager(context);
    const Manager::Page dmx = pages::dmx(context, sender);
    auto &dmxPage = *static_cast<DmxPage *>(dmx.widget);

    manager.addPage(pages::osc(context));
    manager.addPage(pages::oscQuery(context));
    manager.addPage(pages::midi(context));
    manager.addPage(dmx);
    manager.addPage(pages::fixtures(context));
    manager.addPage(pages::timecode(context, clocks));
    manager.addPage(pages::audio(context));
    manager.addPage(pages::ports(context));
    manager.addPage(pages::log(context, dmxPage, clocks));

    keepInSettings(context, dmxPage, clocks); // from one run to the next
    manager.setWindowTitle(qt.applicationName());
    manager.resize(1100, 700);
    manager.show();
    return qt.exec();
}
