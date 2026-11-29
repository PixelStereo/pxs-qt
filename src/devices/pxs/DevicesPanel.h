#pragma once
// The devices and endpoints on screen, the same in every application. The list is in three groups: the inputs (IN endpoints), the
// outputs (OUT endpoints: OSC, OSCQuery, MIDI ports, the DMX outputs) and the devices (what is driven: OSC namespaces, MIDI instruments,
// DMX fixtures). The selected item is shown beside the list:
//   - an endpoint: its address or port, and for a DMX output its 512 channels per universe (the fixtures patched there, overlaps in red)
//   - a device: its name, its addresses (OSC path, type and range; MIDI channel, message and number; DMX circuit, channel and bits) and
//     its patches (the output it is connected to, and for DMX the universe and the start address).
// Made by hand, an item is edited in place; an OSCQuery server found on the network is read only. The DMX outputs themselves are
// made and set in the DMX Outputs panel: here they are shown, and their fixtures are patched on them.
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QSpinBox;
class QTableWidget;

namespace pxs::devices {

class Devices;

class DevicesPanel : public QWidget
{
    Q_OBJECT
public:
    // `hint`: what the devices are for in this application ("What the tracks of the timelines can drive.")
    explicit DevicesPanel(Devices *devices, const QString &hint = {}, QWidget *parent = nullptr);

    quint64 selected() const { return m_selected; } // the selected endpoint or device, 0: none
    QWidget *inspector() const;                     // the selected item's detail, to show beside the list
    void setCompactList();                          // only the list: the detail is shown elsewhere (see inspector)
    void select(quint64 id);                        // an endpoint or a device, by its id

signals:
    void deviceSelected(quint64 id);

private:
    void refresh();                 // the list, from the devices and endpoints
    void showSelected();            // the detail of the selected item
    void showEndpoint(quint64 id);
    void showDevice(quint64 id);
    void addEndpoint(int kind, int direction);
    void addDevice(int kind);
    void addOscQuery();
    void removeSelected();
    void applyEndpoint();
    void applyDevice();
    void addAddressRow(const QStringList &values);
    void addPatchRow(quint64 output, int universe, int start);

    Devices *m_d;
    QString m_hint;
    quint64 m_selected = 0;
    bool m_filling = false;
    QListWidget *m_list;
    QStackedWidget *m_pages;
    QWidget *m_inspector;
    QPushButton *m_add, *m_remove;

    // An endpoint
    QLabel *m_endpointTitle, *m_endpointStatus, *m_endpointNote;
    QWidget *m_endpointForm, *m_dmxPanel;
    QLineEdit *m_endpointName, *m_endpointHost;
    QSpinBox *m_endpointPort;
    QComboBox *m_endpointMidi, *m_universe;
    QLabel *m_chips;
    QTableWidget *m_endpointTable;
    QPushButton *m_endpointApply;
    QLabel *m_endpointProblem;

    // A device
    QLabel *m_deviceTitle, *m_deviceStatus, *m_deviceProblem;
    QLineEdit *m_deviceName;
    QTableWidget *m_addresses, *m_patches;
    QPushButton *m_deviceApply, *m_addAddress, *m_removeAddress, *m_addPatch, *m_removePatch;
};

} // namespace pxs::devices
