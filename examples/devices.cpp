// The pxs device manager as an application: what is on the network is found, and what is made is kept from one run to the next
#include <pxs/App.h>
#include <pxs/Theme.h>
#include <pxs/devicemanager/DeviceManager.h>

#include <QApplication>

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

    pxs::devicemanager::DeviceManager manager(devices, qt.applicationName());
    manager.keepInSettings();
    manager.show();
    return qt.exec();
}
