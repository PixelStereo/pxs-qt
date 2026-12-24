#include <QCoreApplication>
#include <pxs/Popup.h>
#include <pxs/DeviceTargetMenu.h>
#include <pxs/Devices.h>

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QListView>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QStringListModel>
#include <QVBoxLayout>
#include <QTimer>
#include <QSpinBox>
#include <QUndoCommand>
#include <QUndoStack>
#include <algorithm>
#include <optional>

namespace pxs::devices {

namespace {

using MidiKind = core::midi::Kind;
using Kind = pxs::devices::Kind;

QString text(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

// The name a MIDI message takes when none is typed: "/ch1/cc7", "/ch10/note36"
std::string midiName(const Address &a)
{
    const std::string channel = "/ch" + std::to_string(a.midiChannel);
    switch (a.message) {
    case MidiKind::ControlChange: return channel + (a.fine ? "/cc14bit" : "/cc") + std::to_string(a.number);
    case MidiKind::Note: return channel + "/note" + std::to_string(a.number);
    case MidiKind::PitchBend: return channel + "/pitch";
    case MidiKind::ProgramChange: return channel + "/program" + std::to_string(a.number);
    }
    return channel;
}

// Asks for one address of an OSC or a MIDI device: a path, a tag and a range; or a message. Nothing when cancelled. The dialog does not
// close on an address the device would refuse: it says why
std::optional<Address> askAddress(const Device &device, QWidget *parent)
{
    const bool osc = device.kind == Kind::Osc;
    const Popup<QDialog> popup(parent);
    QDialog &dialog = *popup;
    dialog.setWindowTitle(osc ? QStringLiteral("New address – %1").arg(text(device.name))
                              : QStringLiteral("New message – %1").arg(text(device.name)));
    auto *form = new QFormLayout(&dialog);

    auto *path = new QLineEdit;
    auto *type = new QComboBox;
    auto *low = new QDoubleSpinBox;
    auto *high = new QDoubleSpinBox;
    auto *channel = new QSpinBox;
    auto *message = new QComboBox;
    auto *number = new QSpinBox;
    if (osc) {
        path->setPlaceholderText(QCoreApplication::translate("pxs", "/layer1/opacity"));
        path->setText(QStringLiteral("/"));
        type->addItem(QStringLiteral("Float"), 'f');
        type->addItem(QStringLiteral("Double"), 'd');
        type->addItem(QStringLiteral("Integer"), 'i');
        type->addItem(QStringLiteral("Integer 64-bit"), 'h');
        type->addItem(QStringLiteral("On / off"), 'T');
        for (auto *spin : {low, high}) {
            spin->setRange(-1e9, 1e9);
            spin->setDecimals(3);
        }
        low->setValue(0);
        high->setValue(1);
        form->addRow(QCoreApplication::translate("pxs", "Address"), path);
        form->addRow(QCoreApplication::translate("pxs", "Type"), type);
        form->addRow(QCoreApplication::translate("pxs", "From"), low);
        form->addRow(QCoreApplication::translate("pxs", "To"), high);
    } else {
        path->setPlaceholderText(QCoreApplication::translate("pxs", "a name, or empty: /ch1/cc7"));
        channel->setRange(1, 16);
        message->addItem(QStringLiteral("Control change"), int(MidiKind::ControlChange));
        message->addItem(QStringLiteral("Control change, 14 bits"), -1);
        message->addItem(QStringLiteral("Note"), int(MidiKind::Note));
        message->addItem(QStringLiteral("Pitch bend"), int(MidiKind::PitchBend));
        message->addItem(QStringLiteral("Program change"), int(MidiKind::ProgramChange));
        number->setRange(0, 127);
        form->addRow(QCoreApplication::translate("pxs", "Name"), path);
        form->addRow(QCoreApplication::translate("pxs", "Channel"), channel);
        form->addRow(QCoreApplication::translate("pxs", "Message"), message);
        form->addRow(QCoreApplication::translate("pxs", "Number"), number);
        // A pitch bend has no number; a 14-bit controller is the first of the pair, 0..31
        const auto sync = [message, number] {
            const int kind = message->currentData().toInt();
            number->setEnabled(kind != int(MidiKind::PitchBend));
            number->setMaximum(kind == -1 ? 31 : 127);
        };
        QObject::connect(message, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, sync);
        sync();
    }
    auto *error = new QLabel;
    error->setWordWrap(true);
    error->setObjectName(QStringLiteral("newAddressError"));
    form->addRow(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    Address result;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        Address a;
        if (osc) {
            a.path = path->text().trimmed().toStdString();
            a.type = char(type->currentData().toInt());
            a.min = low->value();
            a.max = high->value();
        } else {
            const int kind = message->currentData().toInt();
            a.midiChannel = channel->value();
            a.fine = kind == -1;
            a.message = kind == -1 ? MidiKind::ControlChange : MidiKind(kind);
            a.number = a.message == MidiKind::PitchBend ? 0 : number->value();
            a.path = path->text().trimmed().toStdString();
            if (a.path.empty()) a.path = midiName(a);
            else if (a.path.front() != '/') a.path.insert(a.path.begin(), '/');
        }
        Device edited = device;
        edited.addresses.push_back(a);
        if (device.address(a.path)) {
            error->setText(QCoreApplication::translate("pxs", "The device already has this address."));
            return;
        }
        if (const std::string problem = edited.validate(); !problem.empty()) {
            error->setText(text(problem));
            return;
        }
        result = a;
        dialog.accept();
    });
    dialog.setMinimumWidth(360);
    path->setFocus();
    path->selectAll();
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return result;
}

// What the devices were before and after an address was declared, to undo it
class DeclareEdit : public QUndoCommand
{
public:
    DeclareEdit(Devices *devices, Devices::State before, Devices::State after)
        : QUndoCommand(QStringLiteral("New Address")), m_d(devices), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    void undo() override { m_d->restore(m_before); }
    void redo() override { m_d->restore(m_after); } // pushed once the edit is done: the same state, nothing changes

private:
    Devices *m_d;
    Devices::State m_before, m_after;
};

void addDeviceParameters(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath, bool input, const DeclareAddress &declare)
{
    using namespace pxs::core::device;
    for (const auto *device : devices.all()) {
        const auto receives = [](const Patch &p) { return p.direction == Direction::In; };
        if (input && ((device->kind != Kind::Midi && device->kind != Kind::Osc && device->kind != Kind::Dmx) ||
            std::none_of(device->patches.begin(), device->patches.end(), receives))) continue;
        const quint64 id = device->id;
        auto *sub = menu->addMenu(devices.nameOf(id));
        const bool online = !input ? devices.online(id) :
            std::any_of(device->patches.begin(), device->patches.end(), [&](const Patch &p) { return receives(p) && devices.patchOnline(p); });
        if (!online) sub->setTitle(sub->title() + QStringLiteral(" (offline)"));
        // An OSC or a MIDI device made by hand takes its addresses where they are chosen
        const bool declarable = declare && device->manual && (device->kind == Kind::Osc || device->kind == Kind::Midi);
        const auto addNew = [&] {
            if (!declarable) return;
            if (!sub->isEmpty()) sub->addSeparator();
            const QString title = device->kind == Kind::Osc ? QStringLiteral("New address…") : QStringLiteral("New message…");
            const Devices *registry = &devices;
            auto *action = sub->addAction(title, context, [registry, id, select, declare, asking = QPointer<QObject>(context)] {
                const Device *current = registry->find(id);
                if (!current) return;
                const auto address = askAddress(*current, QApplication::activeWindow());
                // Who asked may be gone: while the dialog was open, or as the declared address remakes the views
                if (!address || !asking || !declare(id, *address) || !asking) return;
                for (const ParamInfo &p : registry->params(id))
                    if (p.path == address->path) {
                        select(id, p);
                        return;
                    }
            });
            action->setObjectName(QStringLiteral("newAddress"));
        };
        const auto snapshot = devices.parameterSnapshot(id);
        const auto &params = *snapshot;
        if (device->kind == Kind::OscQuery && params.size() > 128) {
            // Search a model on demand instead of creating thousands of native menu actions.
            sub->addAction(QCoreApplication::translate("Devices", "Search parameters…"), context,
                           [snapshot, select, id, selectedDevice, selectedPath, asking = QPointer<QObject>(context)] {
                               const Popup<QDialog> popup(QApplication::activeWindow());
                               QDialog &dialog = *popup;
                               dialog.setWindowTitle(QCoreApplication::translate("Devices", "Choose a parameter"));
                               auto *layout = new QVBoxLayout(&dialog);
                               auto *search = new QLineEdit;
                               search->setPlaceholderText(QCoreApplication::translate("Devices", "Filter addresses"));
                               auto *list = new QListView;
                               list->setUniformItemSizes(true);
                               QStringList paths;
                               for (const auto &p : *snapshot) paths.append(text(p.path));
                               auto *model = new QStringListModel(paths, &dialog);
                               auto *filter = new QSortFilterProxyModel(&dialog);
                               filter->setSourceModel(model);
                               filter->setFilterCaseSensitivity(Qt::CaseInsensitive);
                               list->setModel(filter);
                               list->setEditTriggers(QAbstractItemView::NoEditTriggers);
                               if (selectedDevice == id) list->setCurrentIndex(filter->index(int(paths.indexOf(selectedPath)), 0));
                               auto *debounce = new QTimer(&dialog);
                               debounce->setSingleShot(true);
                               QObject::connect(search, &QLineEdit::textChanged, &dialog, [=] { debounce->start(120); });
                               const auto apply = [=] {
                                   debounce->stop();
                                   filter->setFilterFixedString(search->text());
                                   list->setCurrentIndex(filter->index(0, 0));
                               };
                               QObject::connect(debounce, &QTimer::timeout, &dialog, apply);
                               auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                               QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&dialog, debounce, apply] {
                                   if (debounce->isActive())
                                       apply(); // Return right after the last letter: what is typed, not what the list showed before
                                   dialog.accept();
                               });
                               QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                               QObject::connect(list, &QListView::activated, &dialog, &QDialog::accept);
                               layout->addWidget(search);
                               layout->addWidget(list);
                               layout->addWidget(buttons);
                               dialog.resize(520, 460);
                               if (dialog.exec() != QDialog::Accepted || !asking) return;
                               const int row = filter->mapToSource(list->currentIndex()).row();
                               if (row >= 0) select(id, snapshot->at(std::size_t(row)));
                           });
            continue;
        }
        if (params.empty()) {
            if (!declarable)
                sub->addAction(input ? QStringLiteral("No declared addresses") : QStringLiteral("No writable parameters"))->setEnabled(false);
            addNew();
            continue;
        }

        std::vector<std::string> paths;
        paths.reserve(params.size());
        for (const auto &p : params) paths.push_back(p.path);

        const auto addParameter = [&](QMenu *into, QString title, std::size_t index) {
            const auto &p = params[index];
            auto *action = into->addAction(title, context, [select, id, p] { select(id, p); });
            action->setCheckable(true);
            action->setChecked(id == selectedDevice && text(p.path) == selectedPath);
        };
        const auto addBranch = [&](const auto &self, QMenu *into, const ParameterNode &node) -> void {
            if (node.parameter) addParameter(into, text(params[*node.parameter].path), *node.parameter);
            for (const auto &[segment, child] : node.children) {
                const auto title = segment.empty() ? QStringLiteral("/") : QString::fromStdString(segment);
                if (child.children.empty() && child.parameter)
                    addParameter(into, title, *child.parameter);
                else
                    self(self, into->addMenu(title), child);
            }
        };
        addBranch(addBranch, sub, parameterTree(paths));
        addNew();
    }
    if (menu->isEmpty())
        menu->addAction(input ? QStringLiteral("Patch a device on an input") : QStringLiteral("Add a device in Devices"))->setEnabled(false);
}

} // namespace

DeclareAddress declareOnDevices(Devices *devices, QUndoStack *undo)
{
    return [devices, undo](quint64 id, const Address &address) {
        Devices::State before = devices->state();
        if (!devices->addAddress(id, address)) return false;
        if (undo) undo->push(new DeclareEdit(devices, std::move(before), devices->state()));
        return true;
    };
}

void addDeviceTargets(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath, const DeclareAddress &declare)
{
    addDeviceParameters(menu, devices, context, select, selectedDevice, selectedPath, false, declare);
}

void addDeviceSources(QMenu *menu, const Devices &devices, QObject *context,
                      const std::function<void(quint64, const ParamInfo &)> &select,
                      quint64 selectedDevice, const QString &selectedPath, const DeclareAddress &declare)
{
    addDeviceParameters(menu, devices, context, select, selectedDevice, selectedPath, true, declare);
}

} // namespace pxs::devices
