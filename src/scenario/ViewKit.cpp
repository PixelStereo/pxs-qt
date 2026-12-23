// What the views of a scenario share (ViewKit.h).
#include "ViewKit.h"
#include <pxs/DeviceTargetMenu.h>
#include <pxs/Theme.h>
#include <pxs/Popup.h>

namespace pxs::scenario {

QVBoxLayout *column(QWidget *widget)
{
    auto *layout = new QVBoxLayout(widget);
    layout->setContentsMargins(tokens::kSpaceS, tokens::kSpaceS, tokens::kSpaceS, tokens::kSpaceS);
    layout->setSpacing(tokens::kSpaceS);
    return layout;
}

QString label(const Scenario &show, Address address)
{
    if (!address.device) return tr("Choose a parameter…");
    return show.addressName(address);
}

void addShowAddresses(QMenu &menu, const Scenario &show, bool source, bool actions,
                      const std::function<void(Address)> &select)
{
    const auto add = [&](QMenu *submenu, const QString &title, Address address) {
        submenu->addAction(title, &menu, [select, address] { select(address); });
    };
    auto *variables = menu.addMenu(tr("Variables"));
    for (const auto &variable : show.variables())
        add(variables, variable.name, {VariableHolder, QString::number(variable.id)});
    variables->setEnabled(!variables->isEmpty());
    auto *timelines = menu.addMenu(tr("Timelines"));
    for (const auto &[id, name] : show.timelines()) {
        auto *timeline = timelines->addMenu(name);
        const auto prefix = QString::number(id) + '/';
        if (source) {
            add(timeline, tr("Position (s)"), {TimelineHolder, prefix + "position"});
            add(timeline, tr("Progress (0–1)"), {TimelineHolder, prefix + "progress"});
            add(timeline, tr("Playing (0 or 1)"), {TimelineHolder, prefix + "playing"});
        } else {
            add(timeline, tr("Seek position (s)"), {TimelineHolder, prefix + "seek"});
            add(timeline, tr("Speed"), {TimelineHolder, prefix + "speed"});
            if (actions) {
                add(timeline, tr("Play"), {TimelineHolder, prefix + "play"});
                add(timeline, tr("Pause"), {TimelineHolder, prefix + "pause"});
                add(timeline, tr("Stop"), {TimelineHolder, prefix + "stop"});
                add(timeline, tr("Rewind"), {TimelineHolder, prefix + "rewind"});
            }
        }
    }
    timelines->setEnabled(!timelines->isEmpty());
    menu.addSeparator();
}

QPushButton *addressPicker(Scenario &show, const Address &address, bool source, QWidget *parent,
                           std::function<void(Address)> select, bool devicesOnly, bool actions)
{
    auto *button = new QPushButton(label(show, address), parent);
    auto value = std::make_shared<Address>(address);
    QObject::connect(&show.context().devices, &devices::Devices::changed, button,
                     [&show, button, value] { button->setText(label(show, *value)); });
    QObject::connect(button, &QPushButton::clicked, button, [&show, button, value, source, select, devicesOnly, actions] {
        const Popup<QMenu> popup(button);
        QMenu &menu = *popup;
        auto &devices = show.context().devices;
        const auto choose = [&show, button, value, select](quint64 id, const ParamInfo &param) {
            *value = {id, QString::fromStdString(param.path)};
            button->setText(label(show, *value));
            select(*value);
        };
        if (!devicesOnly) addShowAddresses(menu, show, source, actions, [&show, button, value, select](Address picked) {
            *value = picked;
            button->setText(label(show, picked));
            select(picked);
        });
        const auto declare = devices::declareOnDevices(&devices, &show.context().history.stack());
        if (source)
            devices::addDeviceSources(&menu, devices, button, choose, value->device, value->path, declare);
        else
            devices::addDeviceTargets(&menu, devices, button, choose, value->device, value->path, declare);
        if (menu.isEmpty()) menu.addAction(tr("Add a device in Device Manager"))->setEnabled(false);
        menu.exec(button->mapToGlobal(QPoint(0, button->height())));
    });
    return button;
}

QComboBox *timelineChoice(const Scenario &show, QWidget *parent, quint64 id, const QString &empty)
{
    auto *choice = new QComboBox(parent);
    choice->addItem(empty, QVariant::fromValue<qulonglong>(0));
    for (const auto &[timeline, name] : show.timelines()) choice->addItem(name, QVariant::fromValue<qulonglong>(timeline));
    if (id && choice->findData(QVariant::fromValue<qulonglong>(id)) < 0)
        choice->addItem(tr("Missing timeline (%1)").arg(id), QVariant::fromValue<qulonglong>(id));
    choice->setCurrentIndex(choice->findData(QVariant::fromValue<qulonglong>(id)));
    return choice;
}

QTableWidget *table(QWidget *parent, const QStringList &headings)
{
    auto *view = new QTableWidget(0, int(headings.size()), parent);
    view->setHorizontalHeaderLabels(headings);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->horizontalHeader()->setStretchLastSection(true);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(30);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    view->setAlternatingRowColors(true);
    view->setShowGrid(false);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    return view;
}

void rowValues(QTableWidget *table, int row, const QStringList &values)
{
    for (int col = 0; col < values.size(); ++col) {
        auto *item = table->item(row, col);
        if (!item) {
            item = new QTableWidgetItem;
            table->setItem(row, col, item);
        }
        if (item->text() != values[col]) {
            item->setText(values[col]);
            item->setToolTip(values[col]);
        }
    }
}

QDialogButtonBox *dialogButtons(QDialog &dialog, QFormLayout &form)
{
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form.addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return buttons;
}

} // namespace pxs::scenario
