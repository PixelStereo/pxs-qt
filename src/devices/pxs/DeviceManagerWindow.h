#pragma once
// The Device Manager as a window of its own, the same in every application: it floats above the application's window (a tool window),
// opens from the Window menu (Ctrl/Cmd+D), and keeps its place and size between launches. One instance: showing it again raises it.
// Its content is the application's own: the devices (a DevicesPanel), the DMX outputs, anything else the application patches.
#include <QWidget>

namespace pxs::devices {

class DeviceManagerWindow : public QWidget
{
    Q_OBJECT
public:
    // `content`: what the window shows; it is reparented into the window and owned by it
    DeviceManagerWindow(QWidget *owner, QWidget *content);

    void openWindow(); // shown, raised and focused

protected:
    void closeEvent(QCloseEvent *event) override; // hides, and keeps its geometry
};

} // namespace pxs::devices
