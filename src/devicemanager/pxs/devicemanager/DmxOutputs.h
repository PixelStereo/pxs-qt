// The DMX outputs of the manager, in its own frame: the list of them (and +, −, All off) for the column on the left, and the settings of the
// selected one for the page on the right. It keeps no outputs of its own: the page hands them over (setOutputs) and is told each change
// (outputsChanged), with the text an undo step can carry.
#pragma once
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <functional>
#include <pxs/DmxOut.h>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTimer;
class QWidget;

namespace pxs::devicemanager {

// "DMX 1", "DMX 2"…: what the list names a new output ("Art-Net 1", "sACN 2") says a protocol that the output can change. True when renamed
bool numbered(QList<pxs::dmx::Output> &list);

class DmxOutputs : public QObject
{
    Q_OBJECT
public:
    explicit DmxOutputs(QObject *parent = nullptr);

    QWidget *side() const { return m_side; } // the list, +, − and All off
    QWidget *form() const { return m_form; } // the settings of the selected output

    void setOutputs(const QList<pxs::dmx::Output> &outputs);
    QList<pxs::dmx::Output> outputs() const { return m_outputs; }
    void setStateSource(std::function<pxs::dmx::OutputState(quint64)> source) { m_state = std::move(source); }
    // The id a new output takes, when the host knows more than the list (the outputs a patch still names): at least past this list's
    void setIdSource(std::function<quint64()> source) { m_nextId = std::move(source); }
    void clearSelection();            // nothing selected: the settings say so
    int selectedProtocol() const;     // 0 Art-Net, 1 sACN of the selected output; -1 when none
    void setDefaultSourceName(const QString &name) { m_sourceName = name; } // the sACN source name a new output gets

signals:
    void selectionChanged(int row); // -1 when none
    // The outputs as they are now, what was done ("New DMX Output"…), and the setting a run of edits keeps merging into one step ("rate"…)
    void outputsChanged(const QList<pxs::dmx::Output> &outputs, const QString &what, const QString &field);

private:
    void edit(const QString &what, const QString &field, const std::function<void(pxs::dmx::Output &)> &change);
    void refreshList();
    void refreshForm();
    void refreshStates();
    int selectedRow() const;

    QList<pxs::dmx::Output> m_outputs;
    std::function<pxs::dmx::OutputState(quint64)> m_state;
    std::function<quint64()> m_nextId;
    QString m_sourceName = QStringLiteral("pxs");
    bool m_updating = false;
    QWidget *m_side = nullptr, *m_form = nullptr, *m_fields = nullptr;
    QListWidget *m_list = nullptr;
    QFormLayout *m_layout = nullptr;
    QLineEdit *m_name = nullptr, *m_addresses = nullptr, *m_sourceNameEdit = nullptr;
    QComboBox *m_protocol = nullptr, *m_mode = nullptr, *m_interface = nullptr, *m_transmission = nullptr;
    QSpinBox *m_port = nullptr, *m_rate = nullptr, *m_priority = nullptr;
    QCheckBox *m_enabled = nullptr;
    QLabel *m_problem = nullptr, *m_none = nullptr;
    QPushButton *m_add = nullptr, *m_remove = nullptr, *m_off = nullptr;
    QTimer *m_timer = nullptr;
};

} // namespace pxs::devicemanager

Q_DECLARE_METATYPE(pxs::dmx::Output) // so that the list of outputs travels in a signal
