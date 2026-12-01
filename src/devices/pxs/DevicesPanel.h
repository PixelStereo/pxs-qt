#pragma once
// The device manager, the same in every application. A device is what an application drives or reads (an OSC namespace, a MIDI
// instrument, a DMX fixture, a timecode); it is patched on ports, IN or OUT: a patch says the direction, the port does not. The ports
// are the transport: an OSC host and port, an OSCQuery server, a MIDI port, a DMX output, an audio device.
//
// The rail lists the devices, or the ports by kind with what is patched IN and OUT on each (switch with the Devices | Ports buttons).
// The page beside it shows the selected one:
//   - a device: its parameters, its inputs and its outputs; for a DMX fixture the universe its outputs send it in, on the 512 channels;
//     for a timecode its channel on the audio device
//   - a port: its address or settings, the devices patched on it IN and OUT, and for a DMX output its channels per universe
// Styling comes from the shared sheet (pxs::baseStyleSheet) through roles: nothing here sets a colour.
#include <QWidget>

#include <functional>

class QUndoStack;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QVBoxLayout;
class QHBoxLayout;

namespace pxs {
class UniverseMap;
}
namespace pxs::dmx {
class OutputsPanel;
}

namespace pxs::devices {

class Devices;

class DevicesPanel : public QWidget
{
    Q_OBJECT
public:
    // `hint`: what the devices are for in this application ("What the tracks of the timelines can drive.")
    explicit DevicesPanel(Devices *devices, const QString &hint = {}, QWidget *parent = nullptr);

    quint64 selected() const { return m_selected; } // the selected device or port, 0: none
    QWidget *inspector() const;                     // the selected item's page, to show beside the list
    void setCompactList();                          // the list only: the page is taken by the host through inspector()
    void select(quint64 id);                        // a device or a port, by its id
    // Every edit goes on this stack, one undo step each: a device or a port made, edited, unpatched or removed, the DMX outputs. Without
    // one they apply at once
    void setUndoStack(QUndoStack *stack);

signals:
    void deviceSelected(quint64 id);

private:
    void refresh();      // the rail, from the devices and ports of the current mode
    void showSelected(); // the page of the selected item
    void showPort(quint64 id);
    void showDevice(quint64 id);
    void setMode(bool ports);
    void addPort(int kind);
    void addDmxOutput(); // a new DMX output, off until it is set up: undone as a whole
    void showOutputs();   // no port selected in the Ports: the DMX outputs, as the Ports list them
    void addDevice(int kind);
    void addOscQuery();
    void removeSelected();
    void applyPort();
    void applyDevice();
    void addAddressRow(const QStringList &values);
    // One undo step: what `change` did to the devices and the ports, named `what` ("Edit Device")
    void edit(const QString &what, const std::function<void()> &change);
    void unpatchRow(QTableWidget *table, int direction); // the selected input or output of the device
    void unpatchFromPort();                             // the selected patch of the port's devices
    void addPatchRow(QTableWidget *table, quint64 endpoint, int universe, int start, int channel, int direction);
    void fillDeviceTables(quint64 id);
    void fillDeviceMap(quint64 id);
    void fillPortMap(quint64 port);
    void selectUniverse(int universe);

    Devices *m_d;
    QString m_hint;
    quint64 m_selected = 0;
    bool m_filling = false;
    bool m_ports = false;
    QVBoxLayout *m_portLayout = nullptr;    // the Ports page: the DMX outputs card moves onto it for a DMX port
    QVBoxLayout *m_outputsLayout = nullptr; // the outputs page (Ports, nothing selected)
    int m_universe = 0;          // the universe shown by the DMX map of the page
    quint64 m_mapOutput = 0;     // the DMX output the map shows (a port, or a device's output)
    QPushButton *m_modeDevices, *m_modePorts;
    QListWidget *m_list;
    QStackedWidget *m_pages;
    QWidget *m_inspector;
    QPushButton *m_add, *m_remove;

    // the page of a port
    QLabel *m_portKinds, *m_portTitle, *m_portState, *m_portNote, *m_portProblem;
    QHBoxLayout *m_portChips;
    QWidget *m_portSettings, *m_portDmx, *m_portSettingsCard, *m_portChannelsCard;
    QLineEdit *m_portName, *m_portHost;
    QSpinBox *m_portPort;
    QComboBox *m_portMidi, *m_portAudio;
    QPushButton *m_portApply;
    QHBoxLayout *m_portTabs;
    pxs::UniverseMap *m_portMap;
    QLabel *m_portCount;
    QTableWidget *m_portTable;

    // the page of a device
    QLabel *m_deviceKinds, *m_deviceTitle, *m_deviceState, *m_deviceNote, *m_deviceProblem;
    QHBoxLayout *m_deviceChips;
    QLineEdit *m_deviceName;
    QTableWidget *m_addresses, *m_inputs, *m_patches;
    QPushButton *m_deviceApply, *m_deviceRemove, *m_addAddress, *m_removeAddress, *m_addInput, *m_addPatch;
    QPushButton *m_unpatchInput, *m_unpatchOutput, *m_unpatchPort;
    QWidget *m_deviceUniverse;
    QHBoxLayout *m_deviceTabs;
    pxs::UniverseMap *m_deviceMap;
    QLabel *m_deviceCount;
    QLabel *m_inputsNote;
    QWidget *m_inputsCard, *m_parametersCard;
    pxs::dmx::OutputsPanel *m_dmxEditor = nullptr;
    QWidget *m_dmxEditorCard = nullptr;
    QUndoStack *m_undo = nullptr;
};

} // namespace pxs::devices
