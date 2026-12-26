// DMX: the Art-Net and sACN outputs, and the 512 channels of a universe to monitor and to send. What is set by hand on the grid and what a
// host plays (its timeline) are two layers: letting go of one never lets go of the other.
#pragma once
#include <pxs/devicemanager/Context.h>

#include <pxs/ChannelGrid.h>
#include <pxs/DmxNet.h>
#include <pxs/DmxOut.h>
#include <pxs/devicemanager/DmxInputs.h>
#include <pxs/devicemanager/DmxOutputs.h>

#include <QBitArray>
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QWidget>
#include <map>
#include <functional>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QSpinBox;
class QStackedWidget;

namespace pxs::devicemanager {

class DmxPage : public QWidget
{
    Q_OBJECT
public:
    // With a sender: the page sends what is set by hand on the grid and what the host plays, through it. Without one the host sends its own DMX
    // (its devices keep the outputs: the page shows them, edits them and follows what changes them), and the grid only shows the network
    DmxPage(Context &context, pxs::dmx::Sender &sender);
    explicit DmxPage(Context &context);
    ~DmxPage() override;

    void selectOutput(quint64 id); // by its id
    QList<pxs::dmx::Output> outputs() const { return m_outputs; }
    void setOutputs(const QList<pxs::dmx::Output> &outputs); // loaded: not a step to undo
    QList<DmxInput> inputs() const { return m_inputList; }   // Art-Net, then sACN
    void setInputs(const QList<DmxInput> &inputs);           // loaded: not a step to undo

    // The host's layer, over what is set by hand: a channel is held, then flush() sends; released, the channel shows what is under it
    void play(int universe, int channel, int value);
    void release(int universe, int channel);
    void flush();
    int level(int universe, int channel) const; // what is sent there; -1: nothing is

    // A host that sends its own DMX says what is on an output's universe (512 levels; empty: nothing is), for the Output and Both views
    std::function<QByteArray(quint64 output, int universe)> sent;

    std::function<void(const QString &line)> heard; // what the monitor says, for the host's log

signals:
    void inputsEdited(); // the two inputs changed (edited, undone, or set): a host keeps them where it wants (they are the machine's, not the project's)

private:
    struct Layer {
        QByteArray levels = QByteArray(512, 0);
        QBitArray held = QBitArray(512);
    };
    Layer merged(int universe) const;
    void submit();
    enum View { Sent, Received, Both };
    const pxs::dmx::Output *viewedOutput() const; // the selected one, else the first that is on, of the protocol on screen
    QByteArray sentLevels(const pxs::dmx::Output &output) const;
    void setView(View view);
    void show_();
    void startInput(int row);                  // (re)starts what an input hears: 0 Art-Net, 1 sACN
    void joinGroups();                         // the universes the sACN input joins
    QNetworkInterface inputInterface(const QString &address, QString *error) const;
    void checkInterfaces();                    // a cable plugged in is offered, one unplugged is let go
    void setProtocol(int protocol);
    int viewProtocol();                        // the protocol of what is selected: an input, or an output
    pxs::dmx::Monitor &monitor(bool sacn) { return m_monitor[sacn ? 1 : 0]; }
    int universe() const; // the universe on screen (the protocol's number)
    QString netKey() const;

    void build();
    void follow(); // the outputs of the devices, when someone else changed them
    Context &m_context;
    pxs::dmx::Sender *m_sender = nullptr; // none: the host sends its own DMX
    pxs::dmx::Monitor m_monitor[2]{pxs::dmx::Monitor(m_context.devices.loop()), pxs::dmx::Monitor(m_context.devices.loop())}; // Art-Net, sACN: one per input, each on its own network card
    DmxOutputs *m_panel = nullptr;
    DmxInputs *m_in = nullptr;
    QStackedWidget *m_forms = nullptr;
    QList<DmxInput> m_inputList;
    pxs::dmx::ChannelGrid *m_grid = nullptr;
    QList<pxs::dmx::Output> m_outputs;
    std::map<int, Layer> m_hand, m_played;
    bool m_touched = false, m_setting = false;
    QSpinBox *m_universe = nullptr;
    QCheckBox *m_activeOnly = nullptr;
    QButtonGroup *m_view = nullptr; // the ids are View's
    QLabel *m_signal = nullptr, *m_diag = nullptr;
    QListWidget *m_sources = nullptr;
    QString m_error[2];
    int m_listening[2] = {-1, -1}; // the network card each input hears on (its index); -1: none
    int m_viewProtocol = 0, m_shownProtocol = -1;
    int m_universeOf[2] = {0, 1}; // the universe last looked at: Art-Net, sACN
    bool m_autoSelect = true, m_inShow = false;
    QMap<QString, QByteArray> m_held;
};

} // namespace pxs::devicemanager
