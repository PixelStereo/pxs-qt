#pragma once
// What the views of a scenario share: the pickers of an address and of a timeline, the tables, the dialogs' buttons. Not installed.
#include <pxs/Scenario.h>

#include <QtWidgets>

namespace pxs::scenario {

inline QString tr(const char *text) { return QCoreApplication::translate("pxs::scenario", text); }

QVBoxLayout *column(QWidget *widget);
QString label(const Scenario &show, Address address);
void addShowAddresses(QMenu &menu, const Scenario &show, bool source, bool actions,
                      const std::function<void(Address)> &select);
QPushButton *addressPicker(Scenario &show, const Address &address, bool source, QWidget *parent,
                           std::function<void(Address)> select, bool devicesOnly = false, bool actions = true);
QComboBox *timelineChoice(const Scenario &show, QWidget *parent, quint64 id, const QString &empty);
QTableWidget *table(QWidget *parent, const QStringList &headings);
void rowValues(QTableWidget *table, int row, const QStringList &values);
QDialogButtonBox *dialogButtons(QDialog &dialog, QFormLayout &form);

// The dialogs that edit one element of the show; an index of -1, or a variable without an id, adds one
void editTrigger(Scenario &show, QWidget *parent, int index);
void editVariable(Scenario &show, QWidget *parent, Variable variable);
void editPreset(Scenario &show, QWidget *parent, int index);

} // namespace pxs::scenario
