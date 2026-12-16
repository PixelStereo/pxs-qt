// The whole device manager in one widget: every page of the toolkit on its rail with its badge, a log, one undo, and the DMX sender
// and the timecode clocks they need. The devices are the host's. A host that wants other pages, or fewer, builds a Manager itself.
#pragma once
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/Timecodes.h>

#include <QJsonObject>
#include <QWidget>

class QPlainTextEdit;

namespace pxs::devicemanager {

class DeviceManager : public QWidget
{
    Q_OBJECT
public:
    // `appName` names the DMX source; the virtual MIDI port is the devices' (setApplicationMidi). `devices` outlives the widget
    DeviceManager(dev::Devices &devices, const QString &appName, QWidget *parent = nullptr);
    ~DeviceManager() override;

    Context &context() { return m_context; }
    Manager &manager() { return *m_manager; } // to add the host's own pages
    Timecodes &timecodes() { return m_clocks; }
    DmxPage &dmx() { return *m_dmx; }

    QJsonObject toJson() const; // the devices, the clocks, the DMX outputs and inputs
    void fromJson(const QJsonObject &json);
    // Read now from the application's QSettings under `key`, and written there when the application quits
    void keepInSettings(const QString &key = QStringLiteral("devicemanager"));

private:
    pxs::dmx::Sender m_sender; // streams the DMX outputs
    Context m_context;
    Timecodes m_clocks;
    Manager *m_manager;
    DmxPage *m_dmx;
};

} // namespace pxs::devicemanager
