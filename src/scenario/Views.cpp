#include <pxs/devicemanager/OscQueryView.h>
#include <pxs/Scenario.h>
#include <pxs/PresetView.h>
#include <pxs/FadeBar.h>

#include <pxs/DeviceTargetMenu.h>
#include <pxs/FlowLayout.h>
#include <pxs/Theme.h>
#include <pxs/TimelineEditor.h>

#include <QtWidgets>
#include <set>

namespace pxs::scenario {
namespace tl = core::timeline;
namespace anim = core::animation;
namespace {

QString tr(const char *text) { return QCoreApplication::translate("pxs::scenario", text); }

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
                           std::function<void(Address)> select, bool devicesOnly = false, bool actions = true)
{
    auto *button = new QPushButton(label(show, address), parent);
    auto value = std::make_shared<Address>(address);
    QObject::connect(&show.context().devices, &devices::Devices::changed, button,
                     [&show, button, value] { button->setText(label(show, *value)); });
    QObject::connect(button, &QPushButton::clicked, button, [&show, button, value, source, select, devicesOnly, actions] {
        QMenu menu(button);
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

class SelectTrackTarget final : public timelineview::TrackRow
{
public:
    SelectTrackTarget(timelineview::AnimEditor *editor, int index, Scenario &show)
        : TrackRow(editor, index), m_show(show) {}

    void fill() override
    {
        TrackRow::fill();
        if (m_target) m_target->setText(label(m_show, {track().holder, QString::fromStdString(track().path)}));
    }

protected:
    void buildHeader(QGridLayout *layout) override
    {
        m_target = addressPicker(m_show, {track().holder, QString::fromStdString(track().path)}, false, this,
            [this](const Address &address) {
                track().holder = address.device;
                track().path = address.path.toStdString();
                changed(true);
            }, false, track().isEvents());
        layout->addWidget(m_target, layout->rowCount(), 0, 1, std::max(1, layout->columnCount()));
    }

private:
    Scenario &m_show;
    QPushButton *m_target = nullptr;
};

class TimelineEditor final : public timelineview::AnimEditor
{
public:
    TimelineEditor(Scenario &show, QUndoStack *undo, QWidget *parent)
        : AnimEditor(&show, undo, Layout::Side, true, parent), m_show(show)
    {
        auto *add = new QPushButton(tr("+ Track"), this);
        timelineTransportLayout()->addWidget(add);
        connect(add, &QPushButton::clicked, this, [this] {
            if (!m_show.animation(m_show.currentTimeline())) return;
            anim::Track track;
            track.name = tr("Track %1").arg(m_edit.tracks.size() + 1).toStdString();
            track.keys = {{}, {m_edit.duration, 1}};
            m_edit.tracks.push_back(track);
            commit(tr("Add track"));
            rebuildRows();
            selectTrack(int(m_edit.tracks.size()) - 1);
        });
        addOverlayControls();
        connect(&show, &Scenario::selectionChanged, this, [this] { forgetView(); reload(); });
        connect(&show, &Scenario::changed, this, [this] { if (!isCommitting()) reload(); });
        connect(&show, &Scenario::frame, this, &TimelineEditor::poll);
        connect(&show.context().devices, &devices::Devices::changed, this, [this] { forgetParams(); reload(); });
        reload();
    }

protected:
    bool fetch(anim::Animation *a) const override
    {
        const auto *selected = m_show.animation(m_show.currentTimeline());
        if (!selected) return false;
        *a = *selected;
        return true;
    }

    bool fetchPlayback(timeline::AnimationPlayback *playback) const override
    {
        const auto *a = m_show.animation(m_show.currentTimeline());
        if (!a) return false;
        *playback = {a->id, QString::fromStdString(a->name), a->state, a->loop, a->position(),
                     a->duration, a->clock, a->played(), a->speed, a->length(), a->backwardsAt(a->clock),
                     int(a->tracks.size()), a->pass(), {}, {}, {}};
        for (const auto &track : a->tracks) {
            playback->captured.push_back(track.captured);
            playback->capturedRgb.push_back(track.capturedRgb);
            playback->capturedXy.push_back(track.isPoint()
                ? std::array<double, 2>{track.axes[0].captured, track.axes[1].captured}
                : std::array<double, 2>{NAN, NAN});
        }
        return true;
    }

    void store(const anim::Animation &before, const anim::Animation &after, const QString &text,
               const QString &mergeKey) override
    {
        class Edit final : public QUndoCommand {
        public:
            Edit(Scenario &model, anim::Animation original, anim::Animation replacement, const QString &text, const QString &merge)
                : QUndoCommand(text), show(&model), revision(model.sequencer().documentRevision()), before(std::move(original)), after(std::move(replacement)), key(merge) {}
            int id() const override { return key.isEmpty() ? -1 : 0x514c; }
            bool mergeWith(const QUndoCommand *command) override
            {
                const auto *edit = dynamic_cast<const Edit *>(command);
                if (!edit || edit->show != show || edit->revision != revision || edit->after.id != after.id || edit->key != key) return false;
                after = edit->after;
                return true;
            }
            void undo() override { if (show && show->sequencer().documentRevision() == revision) show->setAnimation(before.id, before); }
            void redo() override { if (show && show->sequencer().documentRevision() == revision) show->setAnimation(after.id, after); }
        private:
            QPointer<Scenario> show;
            quint64 revision;
            anim::Animation before, after;
            QString key;
        };
        if (m_undo) m_undo->push(new Edit(m_show, before, after, text, mergeKey));
        else m_show.setAnimation(after.id, after);
    }

    void control(tl::Action action, double value) override { m_show.transport(m_show.currentTimeline(), action, value); }
    timelineview::TrackRow *makeRow(int index) override { return new SelectTrackTarget(this, index, m_show); }

private:
    Scenario &m_show;
};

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

void editTrigger(Scenario &show, QWidget *parent, int index)
{
    auto rules = show.triggers();
    Trigger rule = index < 0 ? Trigger{} : rules.value(index);
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Rule"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(rule.name, &dialog);
    auto *trigger = timelineChoice(show, &dialog, rule.timeline, tr("Relay the value"));
    auto *target = addressPicker(show, rule.target, false, &dialog, [&rule](Address a) { rule.target = a; });
    auto *completed = timelineChoice(show, &dialog, rule.completed, tr("Device input"));
    auto *other = timelineChoice(show, &dialog, rule.other, tr("Choose a timeline…"));
    auto *scene = new QComboBox(&dialog);
    scene->setEditable(true);
    scene->addItem("");
    for (const auto &list : show.sequencer().document().sequences)
        for (const auto &step : list.steps) {
            const auto key = QString::fromStdString(step.scene);
            if (scene->findText(key) < 0) scene->addItem(key);
        }
    scene->setCurrentText(rule.scene);
    scene->lineEdit()->setPlaceholderText(tr("All cues"));
    form->addRow(tr("Cue scene"), scene);
    auto *onlyWhile = timelineChoice(show, &dialog, rule.onlyWhile, tr("Always"));
    auto *edge = new QComboBox(&dialog);
    edge->addItems({tr("Crosses upward"), tr("Crosses downward")});
    edge->setCurrentIndex(int(rule.edge));
    auto *mode = new QComboBox(&dialog);
    mode->addItems({tr("Launch in parallel"), tr("Replace timeline"), tr("After timeline ends")});
    mode->setCurrentIndex(int(rule.mode));
    auto *retrigger = new QComboBox(&dialog);
    retrigger->addItems({tr("Ignore"), tr("Restart"), tr("Queue one launch")});
    retrigger->setCurrentIndex(int(rule.retrigger));
    auto *threshold = new QDoubleSpinBox(&dialog);
    threshold->setRange(-1e9, 1e9);
    threshold->setDecimals(4);
    threshold->setValue(rule.threshold);
    auto *debounce = new QSpinBox(&dialog);
    debounce->setRange(0, 60000);
    debounce->setSuffix(" ms");
    debounce->setValue(rule.debounce);
    form->addRow(tr("Name"), name);
    form->addRow(tr("After completion of"), completed);
    auto *source = addressPicker(show, rule.source, true, &dialog, [&rule](Address a) { rule.source = a; });
    form->addRow(tr("Source"), source);
    form->addRow(tr("Launch timeline"), trigger);
    form->addRow(tr("Target"), target);
    form->addRow(tr("Threshold"), threshold);
    form->addRow(tr("Trigger when"), edge);
    form->addRow(tr("Only while playing"), onlyWhile);
    form->addRow(tr("Minimum interval"), debounce);
    form->addRow(tr("Execution"), mode);
    form->addRow(tr("Other timeline"), other);
    form->addRow(tr("If already running"), retrigger);
    auto *error = new QLabel(&dialog);
    error->setWordWrap(true);
    form->addRow(error);
    const auto showRelevant = [=] {
        const bool launch = trigger->currentData().toULongLong() != 0;
        const bool finished = completed->currentData().toULongLong() != 0;
        form->setRowVisible(source, !finished);
        form->setRowVisible(threshold, launch && !finished);
        form->setRowVisible(edge, launch && !finished);
        form->setRowVisible(target, !launch && !finished);
        for (auto *field : QList<QWidget *>{onlyWhile, debounce, mode, retrigger})
            form->setRowVisible(field, launch);
        form->setRowVisible(other, launch && mode->currentIndex() != 0);
    };
    QObject::connect(completed, &QComboBox::currentIndexChanged, &dialog, showRelevant);
    QObject::connect(trigger, &QComboBox::currentIndexChanged, &dialog, showRelevant);
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, showRelevant);
    showRelevant();
    auto *buttons = dialogButtons(dialog, *form);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        rule.name = name->text().trimmed();
        rule.timeline = trigger->currentData().toULongLong();
        rule.completed = completed->currentData().toULongLong();
        rule.other = other->currentData().toULongLong();
        rule.mode = Trigger::Mode(mode->currentIndex());
        rule.retrigger = Trigger::Retrigger(retrigger->currentIndex());
        rule.threshold = threshold->value();
        rule.scene = scene->currentText().trimmed();
        rule.onlyWhile = onlyWhile->currentData().toULongLong();
        rule.edge = Trigger::Edge(edge->currentIndex());
        rule.debounce = debounce->value();
        if (rule.name.isEmpty() || (!rule.completed && !rule.source.device) || (!rule.timeline && (rule.completed || !rule.target.device))) {
            error->setText(tr("Enter a name and select the source and destination."));
            return;
        }
        if (rule.timeline && rule.mode != Trigger::Mode::Parallel
            && (!rule.other || rule.other == rule.timeline)) {
            error->setText(tr("Select a different timeline to replace or wait for."));
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted) return;
    if (index < 0) rules.append(rule);
    else rules[index] = rule;
    show.setTriggers(std::move(rules));
}

QDoubleSpinBox *numberField(QWidget *parent, double number)
{
    auto *field = new QDoubleSpinBox(parent);
    field->setRange(-1e9, 1e9);
    field->setDecimals(6);
    field->setValue(number);
    return field;
}

void editVariable(Scenario &show, QWidget *parent, Variable variable)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Variable"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(variable.name, &dialog);
    form->addRow(tr("Name"), name);
    auto *source = addressPicker(show, variable.source, true, &dialog,
        [&variable](Address address) { variable.source = address; }, true);
    auto *disconnect = new QPushButton(tr("Clear source"), &dialog);
    QObject::connect(disconnect, &QPushButton::clicked, &dialog, [&] {
        variable.source = {};
        source->setText(label(show, {}));
    });
    form->addRow(tr("OSC / MIDI / DMX source"), source);
    form->addRow(QString(), disconnect);
    auto *mapping = new QCheckBox(tr("Remap range"), &dialog);
    auto *clamp = new QCheckBox(tr("Clamp to output range"), &dialog);
    mapping->setChecked(variable.mapping);
    clamp->setChecked(variable.clamp);
    auto *inLow = numberField(&dialog, variable.inputLow);
    auto *inHigh = numberField(&dialog, variable.inputHigh);
    auto *outLow = numberField(&dialog, variable.outputLow);
    auto *outHigh = numberField(&dialog, variable.outputHigh);
    auto *smooth = new QSpinBox(&dialog);
    smooth->setRange(0, 60000);
    smooth->setSuffix(" ms");
    smooth->setValue(variable.smoothing);
    form->addRow(mapping);
    form->addRow(tr("Input start"), inLow);
    form->addRow(tr("Input end"), inHigh);
    form->addRow(tr("Output start"), outLow);
    form->addRow(tr("Output end"), outHigh);
    form->addRow(clamp);
    form->addRow(tr("Smoothing"), smooth);
    const auto update = [=](bool enabled) {
        for (auto *field : QList<QWidget *>{inLow, inHigh, outLow, outHigh, clamp})
            form->setRowVisible(field, enabled);
    };
    QObject::connect(mapping, &QCheckBox::toggled, &dialog, update);
    update(mapping->isChecked());
    auto *error = new QLabel(&dialog);
    form->addRow(error);
    QObject::connect(dialogButtons(dialog, *form), &QDialogButtonBox::accepted, &dialog, [&] {
        variable.name = name->text().trimmed();
        if (variable.name.isEmpty() || (mapping->isChecked() && inLow->value() == inHigh->value())) {
            error->setText(tr("Enter a name and use two distinct input endpoints."));
            return;
        }
        if (std::ranges::any_of(show.variables(), [&](const Variable &v) {
            return v.id != variable.id && v.name.compare(variable.name, Qt::CaseInsensitive) == 0;
        })) {
            error->setText(tr("A variable already uses this name."));
            return;
        }
        variable.mapping = mapping->isChecked();
        variable.clamp = clamp->isChecked();
        variable.inputLow = inLow->value();
        variable.inputHigh = inHigh->value();
        variable.outputLow = outLow->value();
        variable.outputHigh = outHigh->value();
        variable.smoothing = smooth->value();
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted) show.saveVariable(std::move(variable));
}

void editPreset(Scenario &show, QWidget *parent, int index)
{
    auto presets = show.presets();
    Preset preset = index < 0 ? Preset{} : presets.value(index);
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Preset"));
    dialog.resize(860, 540);
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(preset.name, &dialog);
    auto *scope = new QComboBox(&dialog);
    scope->addItems({tr("Empty"), tr("Full"), tr("Custom")});
    scope->setCurrentIndex(int(preset.scope));
    form->addRow(tr("Name"), name);
    form->addRow(tr("Scope"), scope);
    auto *fade = new QDoubleSpinBox;
    fade->setRange(0, 3600);
    fade->setDecimals(3);
    fade->setSingleStep(.1);
    fade->setValue(preset.timing.fade);
    fade->setObjectName("presetFade");
    form->addRow(tr("Default fade (s)"), fade);
    auto *entries = new QTreeWidget;
    entries->setObjectName("presetParameters");
    entries->setRootIsDecorated(false);
    entries->setHeaderLabels({tr("Target"), tr("Value"), tr("Time (s)"), tr("Delay (s)"), tr("Curve")});
    entries->header()->setStretchLastSection(false);
    entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    entries->setColumnWidth(2, 130);
    entries->setColumnWidth(3, 130);
    entries->setColumnWidth(4, 180);
    const auto selectedRow = [entries] { return entries->indexOfTopLevelItem(entries->currentItem()); };
    form->addRow(entries);
    auto *controls = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add target"), &dialog);
    auto *edit = new QPushButton(tr("Edit value"), &dialog);
    auto *remove = new QPushButton(tr("Remove target"), &dialog);
    auto *capture = new QPushButton(tr("Capture current values"), &dialog);
    for (auto *button : {add, edit, remove, capture}) controls->addWidget(button);
    form->addRow(controls);
    const auto refresh = [&] {
        entries->clear();
        preset.syncValues();
        // What a cleared field falls back to: the preset without its per-row timing.
        auto inherited = preset.timing;
        inherited.times.clear();
        inherited.delays.clear();
        inherited.curves.clear();
        for (const auto &entry : std::as_const(preset.entries)) {
            const auto key = Preset::key(entry.target);
            auto *item = new QTreeWidgetItem(entries, {label(show, entry.target), QString::number(entry.value, 'g', 8)});
            presetview::addParameterEditors(*entries, *item, key, inherited, [&preset] { return &preset.timing; },
                -1, false, [] {}, nullptr, false);
        }
        const bool custom = preset.scope == Preset::Scope::Custom;
        add->setEnabled(custom);
        remove->setEnabled(custom);
        edit->setEnabled(preset.scope != Preset::Scope::Empty);
        capture->setEnabled(preset.scope != Preset::Scope::Empty);
    };
    QObject::connect(fade, &QDoubleSpinBox::valueChanged, &dialog, [&](double seconds) { preset.timing.fade = seconds; });
    QObject::connect(fade, &QDoubleSpinBox::editingFinished, &dialog, refresh);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    form->addRow(status);
    const auto captureValues = [&] {
        if (preset.scope == Preset::Scope::Full) preset.entries.clear();
        int unavailable = 0;
        if (preset.scope == Preset::Scope::Full) {
            for (const auto &target : show.presetScope()) {
                if (const auto current = show.captureValue(target)) preset.entries.append({target, *current});
                else ++unavailable;
            }
        } else {
            for (auto &entry : preset.entries) {
                if (const auto current = show.captureValue(entry.target)) entry.value = *current;
                else ++unavailable;
            }
        }
        status->setText(unavailable ? tr("%1 targets have no current value.").arg(unavailable) : QString());
        refresh();
    };
    QObject::connect(scope, &QComboBox::currentIndexChanged, &dialog, [&](int selection) {
        preset.scope = Preset::Scope(selection);
        status->clear();
        if (preset.scope == Preset::Scope::Empty) preset.entries.clear();
        if (preset.scope == Preset::Scope::Full) captureValues();
        refresh();
    });
    QObject::connect(capture, &QPushButton::clicked, &dialog, captureValues);
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        QDialog targetDialog(&dialog);
        targetDialog.setWindowTitle(tr("Preset target"));
        auto *targetForm = new QFormLayout(&targetDialog);
        Address address;
        auto *value = numberField(&targetDialog, 0);
        targetForm->addRow(tr("Target"), addressPicker(show, {}, false, &targetDialog, [&](Address chosen) {
            address = chosen;
            const auto action = chosen.path.section('/', 1);
            const bool command = chosen.device == TimelineHolder && (action == "play" || action == "pause" || action == "stop" || action == "rewind");
            value->setValue(show.value(chosen).value_or(command ? 1 : 0));
        }));
        targetForm->addRow(tr("Value"), value);
        QObject::connect(dialogButtons(targetDialog, *targetForm), &QDialogButtonBox::accepted, &targetDialog, [&] {
            if (address.device) targetDialog.accept();
        });
        if (targetDialog.exec() != QDialog::Accepted) return;
        const auto found = std::ranges::find(preset.entries, address, &Preset::Entry::target);
        if (found == preset.entries.end()) preset.entries.append({address, value->value()});
        else found->value = value->value();
        refresh();
    });
    const auto editValue = [&] {
        const int row = selectedRow();
        if (row < 0) return;
        bool accepted;
        const double value = QInputDialog::getDouble(&dialog, tr("Preset value"), tr("Value"),
            preset.entries[row].value, -1e9, 1e9, 6, &accepted);
        if (accepted) preset.entries[row].value = value;
        refresh();
    };
    QObject::connect(entries, &QTreeWidget::itemDoubleClicked, &dialog, editValue);
    QObject::connect(edit, &QPushButton::clicked, &dialog, editValue);
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (selectedRow() < 0) return;
        preset.timing.removeParameter(Preset::key(preset.entries.at(selectedRow()).target));
        preset.entries.removeAt(selectedRow());
        refresh();
    });
    QObject::connect(dialogButtons(dialog, *form), &QDialogButtonBox::accepted, &dialog, [&] {
        preset.name = name->text().trimmed();
        if (!preset.name.isEmpty()) dialog.accept();
        else status->setText(tr("Enter a preset name."));
    });
    refresh();
    if (dialog.exec() != QDialog::Accepted) return;
    if (index < 0) presets.append(preset);
    else presets[index] = preset;
    show.setPresets(std::move(presets));
}

} // namespace

void Scenario::editRule(QWidget *parent, int rule) { editTrigger(*this, parent, rule); }

namespace {
class ParameterRows final : public QAbstractTableModel {
public:
    std::shared_ptr<core::scenario::CaptureScope> scope;
    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        auto result = QAbstractTableModel::flags(index);
        if (scope && scope->mode == Preset::Scope::Custom && index.isValid() && !index.column()
            && Scenario::capturable(m_params->at(std::size_t(index.row()))))
            result |= Qt::ItemIsUserCheckable;
        return result;
    }
    bool setData(const QModelIndex &index, const QVariant &value, int role) override
    {
        if (role != Qt::CheckStateRole || !(flags(index) & Qt::ItemIsUserCheckable)) return false;
        scope->select({m_id, m_params->at(std::size_t(index.row())).path}, value.toInt() == Qt::Checked);
        emit dataChanged(index, index, {role});
        return true;
    }
    explicit ParameterRows(Scenario &scenario, QObject *parent) : QAbstractTableModel(parent), m_show(scenario) {}
    void select(quint64 id)
    {
        auto snapshot = m_show.context().devices.parameterSnapshot(id);
        if (m_id == id && m_params == snapshot) return;
        beginResetModel();
        m_id = id;
        m_params = std::move(snapshot);
        endResetModel();
    }
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() || !m_params ? 0 : int(m_params->size()); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : 2; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
        return section == 0 ? tr("Parameter") : tr("Value");
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid()) return {};
        const auto &param = m_params->at(std::size_t(index.row()));
        const auto &path = param.path;
        if (scope && !index.column() && role == Qt::CheckStateRole && Scenario::capturable(param))
            return scope->contains({m_id, path}) ? Qt::Checked : Qt::Unchecked;
        if (role != Qt::DisplayRole && role != Qt::ToolTipRole) return {};
        if (scope && index.column() && role == Qt::DisplayRole) {
            const auto v = m_show.captureValue({m_id, QString::fromStdString(path)});
            return v ? QString::number(*v, 'g', 6) : QStringLiteral("—");
        }
        if (!index.column() || role == Qt::ToolTipRole) return QString::fromStdString(path);
        double value = 0;
        const bool known = m_show.animParamValue(m_id, path, &value)
            || m_show.context().devices.value(m_id, QString::fromStdString(path), &value);
        return known ? QString::number(value, 'g', 4) : QStringLiteral("—");
    }
private:
    Scenario &m_show;
    quint64 m_id = 0;
    std::shared_ptr<const std::vector<ParamInfo>> m_params;
};

QSortFilterProxyModel *parameterBrowser(QTreeView *tree, ParameterRows *rows)
{
    auto *proxy = new QSortFilterProxyModel(tree);
    proxy->setSourceModel(rows);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    tree->setModel(proxy);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    // Only visible cells need live values, even in a very large namespace.
    auto *timer = new QTimer(tree);
    QObject::connect(timer, &QTimer::timeout, tree, [tree] {
        if (tree->isVisible()) tree->viewport()->update();
    });
    timer->start(160);
    return proxy;
}
}

QWidget *Scenario::parameterView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *device = new QComboBox(panel);
    device->setPlaceholderText(tr("Choose a device"));
    auto *filter = new QLineEdit(panel);
    filter->setPlaceholderText(tr("Filter addresses"));
    filter->setClearButtonEnabled(true);
    auto *tree = new QTreeView(panel);
    auto *rows = new ParameterRows(*this, tree);
    auto *proxy = parameterBrowser(tree, rows);
    layout->addWidget(device);
    layout->addWidget(filter);
    layout->addWidget(tree, 1);
    auto *delay = new QTimer(panel);
    delay->setSingleShot(true);
    connect(filter, &QLineEdit::textChanged, delay, [delay] { delay->start(120); });
    connect(delay, &QTimer::timeout, proxy, [proxy, filter] { proxy->setFilterFixedString(filter->text()); });
    const auto select = [device, rows] { rows->select(device->currentData().toULongLong()); };
    connect(device, &QComboBox::currentIndexChanged, rows, select);
    auto *refresh = new QTimer(panel);
    refresh->setSingleShot(true);
    connect(&m_context.devices, &devices::Devices::changed, refresh, [refresh] { refresh->start(50); });
    connect(refresh, &QTimer::timeout, panel, [this, device, select] {
        const auto previous = device->currentData();
        const QSignalBlocker block(device);
        device->clear();
        for (const auto *d : m_context.devices.all())
            device->addItem(QString::fromStdString(d->name), QVariant::fromValue<qulonglong>(d->id));
        device->setCurrentIndex(previous.isValid() ? device->findData(previous) : -1);
        select();
    });
    refresh->start(0);
    return panel;
}

void Scenario::confirmRemoveTimeline(QWidget *parent, quint64 id, QUndoStack *undo)
{
    const auto *selected = animation(id);
    if (!selected) return;
    if (QMessageBox::question(parent, tr("Delete timeline"),
            tr("Delete “%1” and clear its references in rules, presets, tracks and cues? This clears the undo history.")
                .arg(QString::fromStdString(selected->name)), QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel) != QMessageBox::Yes) return;
    if (undo) undo->clear();
    removeTimeline(id);
}

QWidget *Scenario::timelineList(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *filter = new QLineEdit(panel);
    filter->setPlaceholderText(tr("Find a timeline"));
    filter->setClearButtonEnabled(true);
    layout->addWidget(filter);
    auto *list = new QListWidget(panel);
    list->setObjectName("timelineBrowser");
    list->setTextElideMode(Qt::ElideRight);
    layout->addWidget(list, 1);
    auto *remove = new QPushButton(tr("Delete timeline"), panel);
    layout->addWidget(remove);
    const auto select = [=, this] {
        const QSignalBlocker blocker(list);
        int current = -1;
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            item->setHidden(!item->text().contains(filter->text().trimmed(), Qt::CaseInsensitive));
            if (!item->isHidden() && item->data(Qt::UserRole).toULongLong() == currentTimeline()) current = i;
        }
        list->setCurrentRow(current);
        remove->setEnabled(current >= 0);
    };
    const auto refresh = [=, this] {
        const QSignalBlocker blocker(list);
        int row = 0;
        for (const auto &[id, name] : timelines()) {
            auto *item = list->item(row++);
            if (!item) item = new QListWidgetItem(list);
            item->setText(name);
            item->setToolTip(name);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        }
        while (list->count() > row) delete list->takeItem(row);
        select();
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(this, &Scenario::selectionChanged, panel, select);
    connect(filter, &QLineEdit::textChanged, panel, select);
    connect(list, &QListWidget::currentRowChanged, panel, [this, list] {
        if (const auto *item = list->currentItem()) setCurrentTimeline(item->data(Qt::UserRole).toULongLong());
    });
    connect(list, &QListWidget::itemActivated, panel, [this] { emit timelineEditorRequested(); });
    connect(remove, &QPushButton::clicked, panel, [=, this] { confirmRemoveTimeline(panel, currentTimeline(), undo); });
    refresh();
    return panel;
}

QWidget *Scenario::variablesView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *controls = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Variable"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    for (auto *button : {add, edit, remove}) controls->addWidget(button);
    controls->addStretch();
    layout->addLayout(controls);
    auto *view = table(panel, {tr("Variable"), tr("Source"), tr("Input"), tr("Value")});
    layout->addWidget(view);
    const auto refresh = [=, this] {
        const QSignalBlocker blocker(view);
        view->setRowCount(int(m_variables.size()));
        const auto text = [this](const Address &address) {
            const auto current = value(address);
            return current ? QString::number(*current, 'g', 7) : QStringLiteral("—");
        };
        for (int row = 0; row < m_variables.size(); ++row) {
            const auto &variable = m_variables[row];
            rowValues(view, row, {variable.name, addressName(variable.source), text(variable.source),
                                  text({VariableHolder, QString::number(variable.id)})});
        }
        edit->setEnabled(view->currentRow() >= 0);
        remove->setEnabled(view->currentRow() >= 0);
    };
    auto *timer = new QTimer(panel);
    connect(timer, &QTimer::timeout, panel, [=] { if (view->isVisible()) refresh(); });
    timer->start(100);
    connect(this, &Scenario::changed, panel, refresh);
    connect(view, &QTableWidget::itemSelectionChanged, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [=, this] { editVariable(*this, panel, {}); });
    const auto open = [=, this] {
        if (view->currentRow() >= 0) editVariable(*this, panel, m_variables.value(view->currentRow()));
    };
    connect(edit, &QPushButton::clicked, panel, open);
    connect(view, &QTableWidget::cellDoubleClicked, panel, open);
    connect(remove, &QPushButton::clicked, panel, [=, this] {
        const auto variable = m_variables.value(view->currentRow());
        if (variable.id && QMessageBox::question(panel, tr("Delete variable"),
                tr("Delete “%1” and clear its references in rules, presets, tracks and clocks? Cues requiring this variable will stay blocked until reassigned.").arg(variable.name),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            removeVariable(variable.id);
    });
    refresh();
    return panel;
}

QWidget *Scenario::timelineEditor(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *toolbar = new QHBoxLayout;
    auto *selector = new QComboBox(panel);
    selector->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *add = new QPushButton(tr("+ Timeline"), panel);
    auto *rename = new QPushButton(tr("Rename"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *inspector = new QCheckBox(tr("Track inspector"), panel);
    toolbar->addWidget(selector, 1);
    toolbar->addWidget(add);
    toolbar->addWidget(rename);
    toolbar->addWidget(remove);
    toolbar->addWidget(inspector);
    layout->addLayout(toolbar);
    auto *split = new QSplitter(Qt::Horizontal, panel);
    auto *editor = new TimelineEditor(*this, undo, split);
    auto *filters = editor->filterPanel();
    split->addWidget(editor);
    split->addWidget(filters);
    split->setStretchFactor(0, 1);
    filters->hide();
    connect(inspector, &QCheckBox::toggled, filters, &QWidget::setVisible);
    layout->addWidget(split, 1);

    const auto update = [this, selector, rename, remove] {
        const QSignalBlocker blocker(selector);
        selector->clear();
        for (const auto &[id, name] : timelines()) selector->addItem(name, QVariant::fromValue<qulonglong>(id));
        selector->setCurrentIndex(selector->findData(QVariant::fromValue<qulonglong>(currentTimeline())));
        rename->setEnabled(currentTimeline() != 0);
        remove->setEnabled(currentTimeline() != 0);
    };
    connect(this, &Scenario::changed, panel, update);
    connect(this, &Scenario::selectionChanged, panel, update);
    connect(selector, &QComboBox::currentIndexChanged, panel,
            [this, selector] { setCurrentTimeline(selector->currentData().toULongLong()); });
    connect(add, &QPushButton::clicked, panel, [this, panel] {
        const auto name = QInputDialog::getText(panel, tr("New timeline"), tr("Name")).trimmed();
        if (!name.isEmpty()) addTimeline(name);
    });
    connect(rename, &QPushButton::clicked, panel, [this, panel] {
        const auto *current = animation(currentTimeline());
        if (!current) return;
        const auto copy = *current;
        const auto name = QInputDialog::getText(panel, tr("Rename timeline"), tr("Name"), QLineEdit::Normal,
                                               QString::fromStdString(copy.name)).trimmed();
        if (name.isEmpty()) return;
        auto edited = copy;
        edited.name = name.toStdString();
        setAnimation(edited.id, edited);
    });
    connect(remove, &QPushButton::clicked, panel, [this, panel, undo] {
        confirmRemoveTimeline(panel, currentTimeline(), undo);
    });
    update();
    return panel;
}

void Scenario::appendPresetCue(int preset, QUndoStack *undo)
{
    if (preset < 0 || preset >= m_presets.size()) return;
    if (m_seq.current() < 0) {
        Sequencer::Sequence sequence;
        sequence.name = tr("Preset sequence").toStdString();
        m_seq.setCurrent(m_seq.add(std::move(sequence)));
    }
    const int index = m_seq.current();
    if (index < 0) return;
    const auto before = m_seq.sequence(index);
    auto after = before;
    auto &step = after.steps.emplace_back();
    step.preset = m_presets.at(preset).id;
    if (undo) undo->push(new sequenceview::SetSequence(m_seq, index, before, after, tr("Add preset cue")));
    else m_seq.setSequence(index, after);
}

QWidget *Scenario::sequenceEditor(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *toolbar = new QHBoxLayout;
    auto *selector = new QComboBox(panel);
    toolbar->addWidget(selector, 1);
    auto *add = new QPushButton(tr("+ Sequence"), panel);
    auto *loop = new QCheckBox(tr("Wrap GO"), panel);
    auto *clock = new QPushButton(tr("Clock source"), panel);
    auto *preset = new QPushButton(tr("+ Preset cue"), panel);
    auto *group = new QPushButton(tr("+ Parallel cue"), panel);
    toolbar->addWidget(add);
    toolbar->addWidget(loop);
    toolbar->addWidget(preset);
    toolbar->addWidget(group);
    toolbar->addWidget(clock);
    layout->addLayout(toolbar);
    auto *view = new sequenceview::SequenceView(m_seq, this, undo, panel);
    view->fillStepColumn(true);
    layout->addWidget(view, 1);
    const auto update = [this, selector, view, loop, preset, group, clock] {
        QSignalBlocker selectBlock(selector), loopBlock(loop);
        selector->clear();
        for (int i = 0; i < m_seq.count(); ++i)
            selector->addItem(QString::fromStdString(m_seq.sequence(i).name));
        const int index = m_seq.current();
        selector->setCurrentIndex(index);
        loop->setChecked(index >= 0 && m_seq.sequence(index).loop);
        loop->setEnabled(index >= 0);
        preset->setEnabled(!m_presets.isEmpty());
        group->setEnabled(index >= 0 && m_animations.size() > 1);
        clock->setEnabled(index >= 0);
        const auto &sequence = m_seq.sequence(index);
        clock->setText(sequence.clockParam.empty() ? tr("Clock source")
            : label(*this, {sequence.clockLayer, QString::fromStdString(sequence.clockParam)}));
        view->rebuild();
    };
    connect(this, &Scenario::changed, panel, update);
    connect(&m_seq, &Sequencer::positionChanged, panel, [this, selector, update] {
        if (selector->currentIndex() != m_seq.current()) update();
    });
    connect(selector, &QComboBox::currentIndexChanged, panel, [this, update](int index) {
        m_seq.setCurrent(index);
        update();
    });
    connect(add, &QPushButton::clicked, panel, [this, panel, update] {
        const auto name = QInputDialog::getText(panel, tr("New sequence"), tr("Name")).trimmed();
        if (name.isEmpty()) return;
        Sequencer::Sequence sequence;
        sequence.name = name.toStdString();
        m_seq.setCurrent(m_seq.add(std::move(sequence)));
        update();
    });
    const auto edit = [this, undo](const QString &text, const std::function<void(Sequencer::Sequence &)> &apply) {
        const int index = m_seq.current();
        if (index < 0) return;
        const auto before = m_seq.sequence(index);
        auto after = before;
        apply(after);
        if (undo) undo->push(new sequenceview::SetSequence(m_seq, index, before, after, text));
        else m_seq.setSequence(index, after);
    };
    connect(clock, &QPushButton::clicked, panel, [this, clock, edit] {
        QMenu menu(clock);
        const auto &sequence = m_seq.sequence(m_seq.current());
        const auto configure = [edit](quint64 id, const QString &path) {
            edit(tr("Change clock source"), [=](auto &seq) {
                seq.clockLayer = id;
                seq.clockParam = path.toStdString();
            });
        };
        menu.addAction(tr("Clear clock"), clock, [configure] { configure(0, {}); });
        menu.addSeparator();
        addShowAddresses(menu, *this, true, false, [configure](Address address) { configure(address.device, address.path); });
        devices::addDeviceSources(&menu, m_context.devices, clock, [configure](quint64 id, const ParamInfo &param) {
            configure(id, QString::fromStdString(param.path));
        }, sequence.clockLayer, QString::fromStdString(sequence.clockParam));
        menu.exec(clock->mapToGlobal(QPoint(0, clock->height())));
    });
    connect(loop, &QCheckBox::toggled, panel, [edit](bool on) {
        edit(tr("Change sequence loop"), [on](auto &seq) { seq.loop = on; });
    });
    connect(preset, &QPushButton::clicked, panel, [this, panel, undo] {
        QStringList names;
        const auto choices = m_presets;
        for (int i = 0; i < choices.size(); ++i) names << QString("%1 · %2").arg(i + 1).arg(choices[i].name);
        const auto selected = QInputDialog::getItem(panel, tr("Preset cue"), tr("Preset"), names, 0, false);
        appendPresetCue(int(names.indexOf(selected)), undo);
    });
    connect(group, &QPushButton::clicked, panel, [this, panel, edit] {
        QDialog dialog(panel);
        dialog.setWindowTitle(tr("Parallel cue"));
        auto *dialogLayout = column(&dialog);
        auto *list = new QListWidget(&dialog);
        list->setSelectionMode(QAbstractItemView::MultiSelection);
        for (const auto &[id, name] : timelines()) {
            auto *item = new QListWidgetItem(name, list);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        }
        dialogLayout->addWidget(list);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        dialogLayout->addWidget(buttons);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
        connect(list, &QListWidget::itemSelectionChanged, &dialog, [=] {
            buttons->button(QDialogButtonBox::Ok)->setEnabled(list->selectedItems().size() > 1);
        });
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        Sequencer::Step step;
        step.description = tr("Parallel timelines").toStdString();
        for (auto *item : list->selectedItems()) {
            Sequencer::Step action;
            action.timeline = item->data(Qt::UserRole).toULongLong();
            action.description = item->text().toStdString();
            step.actions.push_back(action);
        }
        edit(tr("Add parallel cue"), [step](auto &seq) { seq.steps.push_back(step); });
    });
    update();
    return panel;
}

QWidget *Scenario::interactionEditor(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Rule"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *simulate = new QPushButton(tr("Simulate input"), panel);
    for (auto *action : {add, edit, remove, simulate}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *rules = table(panel, {tr("Rule"), tr("Source"), tr("Destination"), tr("Execution")});
    layout->addWidget(rules);
    const auto selection = [this, rules, simulate, edit, remove] {
        const int row = rules->currentRow();
        const bool valid = row >= 0 && row < m_triggers.size();
        edit->setEnabled(valid);
        remove->setEnabled(valid);
        simulate->setEnabled(valid && m_simulation && !m_triggers[row].completed);
    };
    connect(rules, &QTableWidget::currentCellChanged, panel, selection);
    connect(this, &Scenario::simulationChanged, panel, selection);
    const auto refresh = [this, rules, selection] {
        rules->setRowCount(int(m_triggers.size()));
        for (int i = 0; i < m_triggers.size(); ++i) {
            const auto &t = m_triggers[i];
            const auto *a = animation(t.timeline);
            const QString mode[] = {tr("In parallel"), tr("Replace"), tr("After completion")};
            const auto *completed = animation(t.completed);
            const auto source = t.completed
                ? (completed ? tr("End of %1").arg(QString::fromStdString(completed->name)) : tr("Missing timeline"))
                : label(*this, t.source);
            rowValues(rules, i, {t.name, source,
                t.timeline ? (a ? QString::fromStdString(a->name) : tr("Missing timeline")) : label(*this, t.target),
                t.timeline ? mode[int(t.mode)] : tr("Relay value")});
        }
        selection();
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(&m_context.devices, &devices::Devices::changed, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [this, panel] { editTrigger(*this, panel, -1); });
    const auto open = [this, panel, rules] { if (rules->currentRow() >= 0) editTrigger(*this, panel, rules->currentRow()); };
    connect(edit, &QPushButton::clicked, panel, open);
    connect(rules, &QTableWidget::cellDoubleClicked, panel, open);
    connect(remove, &QPushButton::clicked, panel, [this, rules] {
        if (rules->currentRow() < 0) return;
        auto updated = m_triggers;
        updated.removeAt(rules->currentRow());
        setTriggers(std::move(updated));
    });

    connect(simulate, &QPushButton::clicked, panel, [this, panel, rules] {
        const int row = rules->currentRow();
        if (row < 0) return;
        const auto rule = m_triggers[row];
        bool ok = false;
        const double value = QInputDialog::getDouble(panel, tr("Simulate input"), label(*this, rule.source),
            rule.edge == Trigger::Edge::Rising ? std::max(1.0, rule.threshold) : std::min(0.0, rule.threshold - 0.0001),
            -1e9, 1e9, 4, &ok);
        if (ok) this->simulate(rule.source, value);
    });
    refresh();
    return panel;
}

QWidget *Scenario::setupView(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QSplitter(Qt::Horizontal, parent);
    panel->setChildrenCollapsible(false);
    const auto pane = [panel](const QString &title) {
        auto *widget = new QWidget;
        panel->addWidget(widget);
        auto *layout = column(widget);
        auto *heading = new QLabel(title);
        auto font = heading->font();
        font.setBold(true);
        heading->setFont(font);
        layout->addWidget(heading);
        return layout;
    };
    auto *left = pane(tr("01   Devices"));
    auto *add = new QPushButton(tr("+ OSCQuery server…"));
    left->addWidget(add);
    auto *emptyList = new QLabel(tr("Discovered OSCQuery servers will appear here."));
    emptyList->setWordWrap(true);
    emptyList->setAlignment(Qt::AlignTop);
    left->addWidget(emptyList, 1);
    auto *devicesList = new QListWidget;
    devicesList->setObjectName("setupDevices");
    left->addWidget(devicesList, 1);
    auto *refresh = new QPushButton(tr("Refresh parameters"));
    auto *manage = new QPushButton(tr("Device manager…"));
    left->addWidget(refresh);
    left->addWidget(manage);
    connect(manage, &QPushButton::clicked, this, &Scenario::deviceManagerRequested);

    auto *center = pane(tr("02   Preset scope"));
    auto *tools = new QHBoxLayout;
    center->addLayout(tools);
    auto *mode = new QComboBox;
    mode->setObjectName("scopeMode");
    mode->addItems({tr("Empty"), tr("Full project"), tr("Custom")});
    mode->setCurrentIndex(int(Preset::Scope::Custom));
    auto *filter = new QLineEdit;
    filter->setObjectName("scopeFilter");
    filter->setPlaceholderText(tr("Filter paths on this device"));
    filter->setClearButtonEnabled(true);
    tools->addWidget(mode);
    tools->addWidget(filter, 1);
    auto *tree = new QTreeView;
    tree->setObjectName("scopeParameters");
    auto *rows = new ParameterRows(*this, tree);
    auto scope = std::make_shared<core::scenario::CaptureScope>();
    rows->scope = scope;
    auto *proxy = parameterBrowser(tree, rows);
    auto *stack = new QStackedWidget;
    stack->addWidget(tree);
    auto *hint = new QLabel;
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignCenter);
    auto *welcome = new QWidget;
    auto *guide = column(welcome);
    guide->addStretch();
    auto *title = new QLabel(tr("Connect your first device"));
    title->setObjectName("startTitle");
    guide->addWidget(title, 0, Qt::AlignCenter);
    guide->addWidget(hint);
    auto *connectServer = new QPushButton(tr("Add OSCQuery server…"));
    connectServer->setObjectName("startAction");
    guide->addWidget(connectServer, 0, Qt::AlignCenter);
    connect(connectServer, &QPushButton::clicked, add, &QPushButton::click);
    guide->addStretch();
    stack->addWidget(welcome);
    center->addWidget(stack, 1);
    auto *selection = new QHBoxLayout;
    auto *count = new QLabel;
    auto *select = new QPushButton(tr("Select filtered"));
    select->setObjectName("selectFiltered");
    auto *clear = new QPushButton(tr("Clear scope"));
    selection->addWidget(count, 1);
    selection->addWidget(select);
    selection->addWidget(clear);
    center->addLayout(selection);

    auto *right = pane(tr("03   Presets"));
    auto *name = new QLineEdit;
    name->setObjectName("captureName");
    name->setPlaceholderText(tr("Name your preset"));
    right->addWidget(name);
    auto *save = new QPushButton;
    save->setObjectName("capturePreset");
    right->addWidget(save);
    auto *feedback = new QLabel;
    feedback->setWordWrap(true);
    right->addWidget(feedback);
    auto *bank = presetEditor(right->parentWidget(), false);
    auto *saved = bank->findChild<QTableWidget *>();
    right->addWidget(bank, 1);
    auto *reuse = new QPushButton(tr("Use selected preset’s scope"));
    auto *create = new QPushButton(tr("Create timeline from preset →"));
    create->setObjectName("fromPreset");
    right->addWidget(reuse);
    auto *append = new QPushButton(tr("+ Add preset cue"));
    append->setObjectName("appendPresetCue");
    auto *openSequence = new QPushButton(tr("Open sequence →"));
    auto *cueActions = new QHBoxLayout;
    cueActions->addWidget(append);
    cueActions->addWidget(openSequence);
    right->addLayout(cueActions);
    right->addWidget(create);
    connect(append, &QPushButton::clicked, panel, [=, this] {
        const int row = saved->currentRow();
        if (row < 0) return;
        appendPresetCue(row, undo);
        const auto &sequence = m_seq.sequence(m_seq.current());
        feedback->setText(tr("%1 · Cue %2 · %3").arg(QString::fromStdString(sequence.name))
            .arg(sequence.steps.size()).arg(m_presets.at(row).name));
    });
    connect(openSequence, &QPushButton::clicked, this, &Scenario::sequenceEditorRequested);
    auto *emptyBank = new QLabel(tr("Check the parameters you want, then name and capture your preset. You can reuse its scope for the next look."));
    emptyBank->setWordWrap(true);
    emptyBank->setAlignment(Qt::AlignTop);
    right->addWidget(emptyBank, 1);
    panel->setSizes({235, 620, 340});
    panel->setStretchFactor(1, 1);

    struct RemoteScope {
        devicemanager::OscQueryView *view = nullptr;
        quint64 device = 0;
        std::weak_ptr<oscquery::Client> client;
        std::shared_ptr<const std::vector<core::tree::ParamInfo>> snapshot;
        QSet<QString> paths;
    };
    auto remote = std::make_shared<RemoteScope>();
    const auto updateScope = [=] {
        scope->mode = Preset::Scope(mode->currentIndex());
        const bool custom = scope->mode == Preset::Scope::Custom;
        const bool empty = scope->mode == Preset::Scope::Empty;
        count->setText(custom ? tr("%1 selected").arg(scope->size()) : empty ? tr("No values") : tr("All devices + show"));
        if (remote->view) remote->view->refreshChecks();
        select->setEnabled(custom && (remote->view ? !remote->paths.isEmpty() : proxy->rowCount() > 0));
        clear->setEnabled(custom && scope->size());
        save->setText(empty ? tr("Create empty preset") : tr("Capture preset"));
        save->setEnabled(!name->text().trimmed().isEmpty() && (!custom || scope->size()));
        feedback->clear();
        tree->viewport()->update();
    };
    connect(mode, &QComboBox::currentIndexChanged, panel, updateScope);
    connect(name, &QLineEdit::textChanged, panel, updateScope);
    connect(rows, &QAbstractItemModel::dataChanged, panel, updateScope);
    connect(clear, &QPushButton::clicked, panel, [=] { scope->clear(); updateScope(); });
    connect(select, &QPushButton::clicked, panel, [=] {
        if (remote->view) {
            const auto term = remote->view->searchText();
            for (const auto &path : remote->paths)
                if (path.contains(term, Qt::CaseInsensitive))
                    scope->select({remote->device, path.toStdString()}, true);
            updateScope();
            return;
        }
        const QSignalBlocker block(rows);
        for (int i = 0; i < proxy->rowCount(); ++i)
            rows->setData(proxy->mapToSource(proxy->index(i, 0)), Qt::Checked, Qt::CheckStateRole);
        updateScope();
    });
    const auto currentId = [devicesList] {
        auto *item = devicesList->currentItem();
        return item ? item->data(Qt::UserRole).toULongLong() : 0ULL;
    };
    const auto browse = [=, this] {
        const auto id = currentId();
        const auto *device = m_context.devices.find(id);
        const auto *endpoint = device && device->kind == devices::Kind::OscQuery && !device->patches.empty()
            ? m_context.devices.endpoint(device->patches.front().endpoint) : nullptr;
        const auto client = endpoint ? m_context.devices.queryClient(endpoint->id) : nullptr;
        if (remote->view && (!client || remote->device != id || remote->client.lock() != client)) {
            stack->removeWidget(remote->view);
            delete remote->view;
            *remote = {};
        }
        filter->setVisible(!client);
        refresh->setEnabled(id != 0);
        if (client) {
            if (!remote->view) {
                remote->device = id;
                remote->client = client;
                auto *view = new devicemanager::OscQueryView(m_context, QString::fromStdString(endpoint->host),
                                                            endpoint->port, stack, client);
                remote->view = view;
                view->setObjectName("scopeOscQuery");
                view->setReadOnly(simulation());
                connect(this, &Scenario::simulationChanged, view, &devicemanager::OscQueryView::setReadOnly);
                stack->addWidget(view);
                view->setCheckStateProvider([remote, scope, id](const QString &path) -> std::optional<bool> {
                    if (scope->mode != Preset::Scope::Custom || !remote->paths.contains(path)) return {};
                    return scope->contains({id, path.toStdString()});
                });
                connect(view, &devicemanager::OscQueryView::pathChecked, panel, [=](const QString &path, bool checked) {
                    scope->select({id, path.toStdString()}, checked);
                    updateScope();
                });
            }
            const auto snapshot = m_context.devices.parameterSnapshot(id);
            if (remote->snapshot != snapshot) {
                remote->snapshot = snapshot;
                remote->paths.clear();
                for (const auto &param : *snapshot)
                    if (capturable(param)) remote->paths.insert(QString::fromStdString(param.path));
                remote->view->refreshChecks();
            }
            stack->setCurrentWidget(remote->view);
            select->setEnabled(scope->mode == Preset::Scope::Custom && !remote->paths.isEmpty());
            return;
        }
        rows->select(id);
        filter->setEnabled(rows->rowCount() > 0 || !filter->text().isEmpty());
        stack->setCurrentIndex(proxy->rowCount() ? 0 : 1);
        title->setVisible(!id);
        connectServer->setVisible(!id);
        hint->setText(!id ? tr("Select a server on the left or enter its host and HTTP port.")
            : rows->rowCount() ? tr("No matching paths. Try a different filter.") : m_context.devices.status(id));
        select->setEnabled(scope->mode == Preset::Scope::Custom && proxy->rowCount());
    };
    const auto reload = [=, this](quint64 preferred) {
        const QSignalBlocker block(devicesList);
        devicesList->clear();
        int chosen = -1;
        for (const auto *d : m_context.devices.all()) {
            auto *item = new QListWidgetItem(QString::fromStdString(d->name) + "\n" + m_context.devices.status(d->id));
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(d->id));
            devicesList->addItem(item);
            if (d->id == preferred || (chosen < 0 && d->kind == devices::Kind::OscQuery))
                chosen = devicesList->row(item);
        }
        add->setVisible(devicesList->count() > 0);
        devicesList->setVisible(devicesList->count() > 0);
        emptyList->setVisible(!devicesList->count());
        refresh->setVisible(devicesList->count() > 0);
        devicesList->setCurrentRow(qMax(0, chosen));
        browse();
    };
    connect(devicesList, &QListWidget::currentRowChanged, panel, [=] { filter->clear(); browse(); });
    connect(filter, &QLineEdit::textChanged, panel, [=](const QString &text) {
        proxy->setFilterFixedString(text);
        browse();
    });
    connect(refresh, &QPushButton::clicked, panel, [=, this] { m_context.devices.refresh(currentId()); });
    connect(add, &QPushButton::clicked, panel, [=, this] {
        const auto text = QInputDialog::getText(panel, tr("Add OSCQuery server"), tr("Host and HTTP port (e.g. 127.0.0.1:5678)")).trimmed();
        if (text.isEmpty()) return;
        const QUrl url(text.contains("://") ? text : "http://" + text, QUrl::StrictMode);
        if (!url.isValid() || url.scheme() != "http" || url.host().isEmpty() || url.port() <= 0 ||
            !url.userInfo().isEmpty() || url.path().size() > 1 || url.hasQuery() || url.hasFragment()) {
            QMessageBox::warning(panel, tr("OSCQuery"), tr("Enter a host and HTTP port."));
            return;
        }
        quint64 id = 0;
        m_context.history.edit(tr("Add OSCQuery server"), [&] { id = m_context.devices.addOscQuery(url.host(), quint16(url.port())); });
        filter->clear();
        reload(id);
    });
    auto *delay = new QTimer(panel);
    delay->setSingleShot(true);
    connect(&m_context.devices, &devices::Devices::changed, delay, [delay] { if (!delay->isActive()) delay->start(60); });
    connect(delay, &QTimer::timeout, panel, [=] { reload(currentId()); });

    connect(save, &QPushButton::clicked, panel, [=, this] {
        const auto result = capture(*scope);
        if (scope->mode != Preset::Scope::Empty && result.entries.empty()) {
            feedback->setText(tr("No values received. Check the connection and refresh parameters."));
            return;
        }
        Preset preset;
        preset.name = name->text().trimmed();
        preset.scope = scope->mode;
        for (const auto &entry : result.entries)
            preset.entries.append({{entry.target.device, QString::fromStdString(entry.target.path)}, entry.value});
        if (!result.missing.empty() && QMessageBox::question(panel, tr("Incomplete capture"),
            tr("%1 unavailable. Save only the %2 received values?").arg(result.missing.size()).arg(result.entries.size())) != QMessageBox::Yes) return;
        auto list = presets();
        list.append(preset);
        setPresets(list);
        saved->selectRow(int(list.size()) - 1);
        name->clear();
        feedback->setText(tr("Saved %1 values").arg(result.entries.size()));
    });
    const auto selected = [=, this] {
        const int row = saved->currentRow();
        const bool valid = row >= 0 && row < m_presets.size();
        emptyBank->setVisible(m_presets.isEmpty());
        bank->setVisible(!m_presets.isEmpty());
        reuse->setVisible(!m_presets.isEmpty());
        create->setVisible(!m_presets.isEmpty());
        append->setVisible(!m_presets.isEmpty());
        append->setEnabled(valid);
        openSequence->setVisible(!m_presets.isEmpty());
        append->setToolTip(m_seq.current() < 0 ? tr("Start a new sequence with this preset")
            : tr("Append to %1").arg(QString::fromStdString(m_seq.sequence(m_seq.current()).name)));
        reuse->setEnabled(valid);
        create->setEnabled(valid && std::ranges::any_of(m_presets.at(row).entries,
            [](const Preset::Entry &entry) { return entry.target.device != TimelineHolder; }));
    };
    connect(saved, &QTableWidget::currentCellChanged, panel, selected);
    connect(this, &Scenario::changed, panel, selected);
    connect(reuse, &QPushButton::clicked, panel, [=, this] {
        const auto preset = m_presets.at(saved->currentRow());
        scope->clear();
        for (const auto &entry : preset.entries) scope->select({entry.target.device, entry.target.path.toStdString()}, true);
        mode->setCurrentIndex(int(preset.scope));
        updateScope();
        name->setFocus();
    });
    connect(create, &QPushButton::clicked, panel, [=, this] {
        const int row = saved->currentRow();
        if (timelineFromPreset(row, m_presets.at(row).name)) emit timelineEditorRequested();
    });
    connect(this, &Scenario::projectLoaded, panel, [=] {
        name->clear();
        filter->clear();
        scope->clear();
        mode->setCurrentIndex(int(Preset::Scope::Custom));
        saved->setCurrentCell(-1, -1);
        updateScope();
        reload(0);
    });
    selected();
    updateScope();
    reload(0);
    return panel;
}

QWidget *Scenario::presetEditor(QWidget *parent, bool allowAdd)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Preset"), panel);
    add->setVisible(allowAdd);
    auto *edit = new QPushButton(tr("Edit"), panel);
    edit->setObjectName("editPreset");
    auto *recall = new QPushButton(tr("Recall"), panel);
    for (auto *action : {add, edit, recall}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *presets = table(panel, {tr("Preset"), tr("Scope"), tr("Values")});
    presets->setObjectName("savedPresets");
    presets->horizontalHeader()->setStretchLastSection(false);
    presets->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int col : {1, 2}) presets->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    layout->addWidget(presets);
    const auto refresh = [this, presets] {
        presets->setRowCount(int(m_presets.size()));
        for (int i = 0; i < m_presets.size(); ++i) {
            const auto &p = m_presets[i];
            const QString scopes[] = {tr("Empty"), tr("Full"), tr("Custom")};
            rowValues(presets, i, {p.name, scopes[int(p.scope)], QString::number(p.entries.size())});
        }
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(&m_context.devices, &devices::Devices::changed, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [this, panel] { editPreset(*this, panel, -1); });
    connect(edit, &QPushButton::clicked, panel, [this, panel, presets] {
        if (presets->currentRow() >= 0) editPreset(*this, panel, presets->currentRow());
    });
    const auto selection = [edit, recall, presets] {
        edit->setEnabled(presets->currentRow() >= 0);
        recall->setEnabled(presets->currentRow() >= 0);
    };
    connect(presets, &QTableWidget::currentCellChanged, panel, selection);
    selection();
    const auto fire = [this, presets] { this->recall(presets->currentRow()); };
    connect(recall, &QPushButton::clicked, panel, fire);
    connect(presets, &QTableWidget::cellDoubleClicked, panel, fire);
    refresh();
    return panel;
}

namespace {
class CueStrip final : public QWidget {
public:
    using QWidget::QWidget;
    QVector<QColor> colors;
    QList<int> breaks;
    std::function<void(int)> select;
    int position = -1;
    void paintEvent(QPaintEvent *) override {
        if (colors.isEmpty()) return;
        QPainter painter(this);
        const double unit = double(width()) / double(colors.size());
        for (int i = 0; i < colors.size(); ++i)
            painter.fillRect(QRectF(i * unit, 5, qMax(1., unit - 2), 10), colors[i]);
        for (int i : breaks) painter.fillRect(QRectF(i * unit - 2, 1, 2, 18), palette().text());
        if (position >= 0) painter.fillRect(QRectF(position * unit, 17, qMax(2., unit - 2), 3), palette().text());
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (!colors.empty() && width()) select(qBound(0, int(event->position().x() * double(colors.size()) / width()), int(colors.size()) - 1));
    }
};

class Score final : public QWidget {
    Scenario &show;
    Sequencer &seq;
    QTreeWidget *tree = new QTreeWidget;
    QLineEdit *search = new QLineEdit;
    QComboBox *filter = new QComboBox;
    QPushButton *simulate = new QPushButton(tr("Simulate input…"));
    QLabel *detail = new QLabel;
    QLabel *status = new QLabel;
    CueStrip *strip = new CueStrip;
    QStackedWidget *pages = new QStackedWidget;
    QComboBox *target = new QComboBox;
    QTableWidget *flow = nullptr;
    QLabel *heading = new QLabel;
    int inspected() const {
        if (!pages->currentIndex() || target->currentIndex() == 2) return selected();
        return target->currentIndex() == 1 || seq.position() < 0 ? seq.next() : seq.position();
    }
    void updateFlow() {
        const int row = inspected();
        if (row < 0 || row >= rows.size()) {
            flow->setRowCount(0);
            heading->setText(tr("No cue"));
            return;
        }
        const auto &step = steps()[std::size_t(row)];
        heading->setText(QString::fromStdString(step.section + "   /   " + step.group) + "     " + rows[row]->text(0));
        const auto causes = show.causes(step, row == seq.position());
        flow->setRowCount(int(causes.size()));
        for (int i = 0; i < causes.size(); ++i) {
            const auto &cause = causes[i];
            rowValues(flow, i, {cause.input, cause.decision, cause.output});
            flow->item(i, 1)->setForeground(cause.waiting ? current().warn : current().live);
        }
    }
    QCheckBox *follow = new QCheckBox(tr("Follow"));
    QList<QTreeWidgetItem *> rows;
    int list = -2, previous = -2;
    const std::vector<Sequencer::Step> &steps() const { return seq.sequence(seq.current()).steps; }
    int selected() const {
        const auto item = tree->currentItem();
        return item ? item->data(0, Qt::UserRole).toInt() : -1;
    }
    QString variable(quint64 id) const {
        for (const auto &v : show.variables()) if (v.id == id) return v.name;
        return tr("Missing #%1").arg(id);
    }
    void focus(int row) {
        if (row < 0 || row >= rows.size()) return;
        auto item = rows[row];
        for (auto parent = item->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
        tree->setCurrentItem(item);
        tree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
    }
    void rebuild() {
        const int keep = list == seq.current() ? selected() : -1;
        QSet<int> open;
        if (keep >= 0)
            for (int i = 0; i < rows.size(); ++i)
                if (rows[i]->parent()->isExpanded() && (!rows[i]->parent()->parent() || rows[i]->parent()->parent()->isExpanded()))
                    open.insert(i);
        list = seq.current();
        tree->clear();
        rows.clear();
        strip->breaks.clear();
        QTreeWidgetItem *section = nullptr, *group = nullptr;
        for (const auto &step : steps()) {
            const int i = int(rows.size());
            const auto create = [&](QTreeWidgetItem *parent, QString title, bool isHeading) {
                auto item = new QTreeWidgetItem(parent);
                item->setText(0, title);
                item->setData(0, Qt::UserRole, i);
                if (isHeading) {
                    auto font = tree->font();
                    font.setBold(true);
                    item->setFont(0, font);
                    item->setExpanded(keep < 0 ? i < 5 : open.contains(i));
                }
                return item;
            };
            if (!i || steps()[std::size_t(i-1)].section != step.section) {
                if (i) strip->breaks.append(i);
                section = create(tree->invisibleRootItem(), step.section.empty() ? tr("Cues") : QString::fromStdString(step.section), true);
                group = nullptr;
            }
            if (!group || steps()[std::size_t(i-1)].group != step.group)
                group = step.group.empty() ? section : create(section, QString::fromStdString(step.group), true);
            const auto text = show.cueName(step, i);
            auto item = create(group, QString("%1    %2").arg(i+1, 3, 10, QChar('0')).arg(text), false);
            item->setText(3, QString::fromStdString(step.scene));
            rows.append(item);
        }
        previous = -2;
        refresh();
        if (!follow->isChecked()) focus(keep >= 0 ? keep : qMax(0, seq.next()));
    }
    void refresh() {
        if (list != seq.current() || rows.size() != qsizetype(steps().size())) return rebuild();
        const auto theme = current();
        const int next = seq.next(), pos = seq.position();
        strip->position = pos;
        strip->colors.resize(rows.size());
        simulate->setVisible(show.simulation());
        const int chosen = inspected();
        if (pages->currentIndex()) updateFlow();
        int blocked = 0;
        QStringList why;
        for (int i = 0; i < rows.size(); ++i) {
            const auto &step = steps()[std::size_t(i)];
            const auto &control = step.control;
            auto item = rows[i];
            QStringList holds;
            for (auto id : control.holds)
                if (id && !holds.contains(variable(id))) holds.append(variable(id));
            const bool ready = show.permits(control);
            if (!ready) ++blocked;
            QString weight;
            if (control.weight) {
                auto v = show.value({VariableHolder, QString::number(control.weight)});
                weight = variable(control.weight) + (v ? QString(" × %1").arg(control.factor(*v), 0, 'f', 2) : " · —");
            }
            item->setText(1, holds.join(" + "));
            item->setText(2, weight);
            const auto state = i == pos ? tr("CURRENT") : i == next ? tr("NEXT") : QString();
            item->setText(4, ready ? state : (state + tr("  HOLD")).trimmed());
            item->setForeground(4, ready ? theme.live : theme.warn);
            strip->colors[i] = !ready ? theme.warn : i == pos || i == next ? theme.live :
                control.weight ? palette().highlight().color() : palette().mid().color();
            const auto term = search->text().trimmed();
            const auto text = item->text(0) + " " + item->text(1) + " " + weight + " " + item->text(3)
                + " " + QString::fromStdString(step.section + " " + step.group);
            const int mode = filter->currentIndex();
            const bool match = !mode || (mode == 1 && !ready) || (mode == 2 && !holds.empty()) ||
                (mode == 3 && control.weight) || (mode == 4 && !step.scene.empty());
            item->setHidden(!match || !text.contains(term, Qt::CaseInsensitive));
            if (i == chosen) {
                for (int level = 0; level < 3; ++level) {
                    auto id = control.holds[std::size_t(level)];
                    if (!id) continue;
                    core::sequence::CueControl single;
                    single.holds[std::size_t(level)] = id;
                    why << QStringList{tr("Section"), tr("Group"), tr("Cue")}[level] + " · " + variable(id)
                        + (show.permits(single) ? tr(" held") : (show.simulation() ? tr(" needs ≥ 0.5") : tr(" needs ≥ 0.5 + heartbeat")));
                }
                if (control.weight) why << weight + tr("  (%1% depth)").arg(qRound(control.depth*100));
                for (const auto &rule : show.triggers())
                    if (!rule.scene.isEmpty() && rule.scene.toStdString() == step.scene)
                        why << QString("%1 %2 %3 → %4").arg(show.addressName(rule.source),
                            rule.edge == Trigger::Edge::Rising ? "↑" : "↓").arg(rule.threshold).arg(rule.name);
            }
        }
        std::function<void(QTreeWidgetItem *)> summarize = [&](QTreeWidgetItem *node) {
            const int start = node->data(0, Qt::UserRole).toInt();
            int end = start, count = 0;
            bool visible = false;
            for (int i = 0; i < node->childCount(); ++i) {
                auto child = node->child(i);
                if (child->childCount()) summarize(child);
                visible |= !child->isHidden();
                end = child->data(0, Qt::UserRole + 1).isValid() ? child->data(0, Qt::UserRole + 1).toInt() : child->data(0, Qt::UserRole).toInt();
            }
            for (int i = start; i <= end; ++i) count += !show.permits(steps()[std::size_t(i)].control);
            node->setData(0, Qt::UserRole + 1, end);
            node->setText(1, QString("%1 – %2").arg(start+1).arg(end+1));
            node->setText(2, count ? tr("%1 on hold").arg(count) : QString());
            node->setText(4, pos >= start && pos <= end ? tr("CURRENT") : next >= start && next <= end ? tr("NEXT") : QString());
            node->setForeground(4, theme.live);
            node->setHidden(!visible);
        };
        for (int i = 0; i < tree->topLevelItemCount(); ++i) summarize(tree->topLevelItem(i));
        status->setText(tr("%1 cues   ·   %2 on hold").arg(rows.size()).arg(blocked));
        detail->setText(rows.empty() ? tr("Add cues in Edit sequence to begin.") :
            why.empty() ? tr("No local conditions") : why.join("     /     "));
        strip->update();
        if (previous != next && follow->isChecked() && !(pages->currentIndex() && target->currentIndex() == 2)) {
            const int focusRow = next >= 0 ? next : pos;
            if (focusRow >= 0 && focusRow < rows.size()) {
                auto group = rows[focusRow]->parent();
                auto section = group->parent() ? group->parent() : group;
                if (search->text().isEmpty() && !filter->currentIndex()) {
                    for (int i = 0; i < tree->topLevelItemCount(); ++i)
                        tree->topLevelItem(i)->setExpanded(tree->topLevelItem(i) == section);
                    for (int i = 0; i < section->childCount(); ++i)
                        section->child(i)->setExpanded(section->child(i) == group);
                }
                focus(focusRow);
            }
        }
        previous = next;
    }
    void check() {
        QStringList messages;
        QSet<QString> scenes;
        QSet<quint64> variables;
        for (const auto &v : show.variables()) variables.insert(v.id);
        for (const auto &sequence : seq.document().sequences) {
            int row = 0;
            for (const auto &step : sequence.steps) {
                const auto where = QString::fromStdString(sequence.name) + " · " + QString::number(++row) + "   ";
                if (!step.scene.empty()) scenes.insert(QString::fromStdString(step.scene));
                auto verify = [&](quint64 id) {
                    if (id && !variables.contains(id)) messages << where + tr("Missing variable #%1").arg(id);
                };
                for (auto id : step.control.holds) verify(id);
                verify(step.control.weight);
                if (step.control.release.mode == core::sequence::CueRelease::Mode::Preset && !show.hasPreset(step.control.release.snapshot))
                    messages << where + tr("Missing release preset");
                std::set<std::pair<quint64, std::string>> writes;
                bool plays = false;
                auto inspect = [&](const Sequencer::Step &action) {
                    if (action.timeline) {
                        auto a = show.animation(action.timeline);
                        if (!a) messages << where + tr("Missing timeline");
                        else if (action.action == tl::Action::Play) {
                            plays = true;
                            for (const auto &track : a->tracks)
                                if (track.holder && !writes.emplace(track.holder, track.path).second)
                                    messages << where + tr("Shared target · %1").arg(QString::fromStdString(track.path));
                        }
                    } else if (action.preset && !show.hasPreset(action.preset)) messages << where + tr("Missing preset");
                    else if (!action.preset && !action.sequence) messages << where + tr("No action");
                };
                if (step.actions.empty()) inspect(step);
                else for (const auto &action : step.actions) inspect(action);
                if (!plays && step.control.weight) messages << where + tr("Weight requires a timeline Play action");
            }
        }
        QMultiMap<quint64, quint64> edges;
        for (const auto &rule : show.triggers()) {
            if (!rule.scene.isEmpty() && !scenes.contains(rule.scene)) messages << rule.name + tr(" · Unused scene ") + rule.scene;
            for (auto id : {rule.timeline, rule.other, rule.onlyWhile, rule.completed})
                if (id && !show.animation(id)) messages << rule.name + tr(" · Missing timeline");
            if (rule.completed && rule.timeline) edges.insert(rule.completed, rule.timeline);
        }
        for (auto start : edges.uniqueKeys()) {
            auto pending = edges.values(start);
            QSet<quint64> seen;
            while (!pending.empty()) {
                auto id = pending.takeLast();
                if (id == start) {
                    if (auto a = show.animation(start)) messages << tr("Completion cycle · ") + QString::fromStdString(a->name);
                    break;
                }
                if (seen.contains(id)) continue;
                seen.insert(id);
                pending.append(edges.values(id));
            }
        }
        QMessageBox report(this);
        report.setWindowTitle(tr("Check show"));
        report.setText(messages.empty() ? tr("No issues found in the checked cues and rules.") :
            tr("%1 items to review").arg(messages.size()));
        report.setInformativeText(tr("Checks cue references, parallel targets, weights, rule scenes and completion cycles."));
        if (!messages.empty()) report.setDetailedText(messages.join("\n"));
        report.exec();
    }
    void edit() {
        const int row = inspected();
        const int originalList = list;
        if (row < 0 || row >= int(steps().size())) return;
        auto sequence = seq.sequence(list);
        const auto &step = sequence.steps[std::size_t(row)];
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Cue properties"));
        auto *form = new QFormLayout(&dialog);
        auto *last = new QSpinBox;
        last->setRange(row+1, int(steps().size()));
        last->setValue(!pages->currentIndex() && tree->currentItem()->childCount() ? tree->currentItem()->data(0, Qt::UserRole+1).toInt()+1 : row+1);
        form->addRow(tr("From %1 through").arg(row+1), last);
        auto field = [&](QString title, std::string text) {
            auto line = new QLineEdit(QString::fromStdString(text));
            form->addRow(title, line);
            return line;
        };
        auto section = field(tr("Section"), step.section);
        auto group = field(tr("Group"), step.group);
        auto scene = field(tr("Rule scene"), step.scene);
        const auto choice = [&](QString title, quint64 id) {
            auto box = new QComboBox;
            box->addItem(tr("None"), quint64(0));
            for (const auto &v : show.variables()) box->addItem(v.name, v.id);
            if (box->findData(id) < 0) box->addItem(variable(id), id);
            box->setCurrentIndex(box->findData(id));
            form->addRow(title, box);
            return box;
        };
        auto scope = new QComboBox;
        scope->addItems({tr("Whole section"), tr("Whole group"), tr("Cue range")});
        scope->setCurrentIndex(2);
        form->addRow(tr("Hold applies to"), scope);
        auto hold = choice(tr("Hold ≥ 0.5"), step.control.holds[2]);
        connect(scope, &QComboBox::currentIndexChanged, &dialog, [&](int level) {
            hold->setCurrentIndex(hold->findData(quint64(step.control.holds[std::size_t(level)])));
        });
        using Release = core::sequence::CueRelease;
        const auto initial = step.control.release;
        auto *mode = new QComboBox;
        mode->addItems({tr("Stop"), tr("Pause"), tr("Fade to zero"), tr("Stop + recall preset")});
        mode->setCurrentIndex(int(initial.mode));
        form->addRow(tr("On hold loss · cue range"), mode);
        auto *seconds = new QDoubleSpinBox;
        seconds->setRange(.05, 120);
        seconds->setSuffix(" s");
        seconds->setValue(initial.seconds);
        form->addRow(tr("Fade duration"), seconds);
        auto *preset = new QComboBox;
        preset->addItem(tr("Choose a preset…"), quint64(0));
        for (const auto &item : show.presets()) preset->addItem(item.name, item.id);
        preset->setCurrentIndex(qMax(0, preset->findData(quint64(initial.snapshot))));
        form->addRow(tr("Release preset"), preset);
        const auto fields = [=] {
            form->setRowVisible(seconds, mode->currentIndex() == int(Release::Mode::Fade));
            form->setRowVisible(preset, mode->currentIndex() == int(Release::Mode::Preset));
        };
        connect(mode, &QComboBox::currentIndexChanged, &dialog, fields);
        fields();
        auto weight = choice(tr("Timeline weight"), step.control.weight);
        auto depth = new QSpinBox;
        depth->setRange(0,100);
        depth->setSuffix("%");
        depth->setValue(qRound(step.control.depth * 100));
        form->addRow(tr("Depth"), depth);
        form->addRow(new QLabel(tr("Only changed fields apply to the range.")));
        auto buttons = dialogButtons(dialog, *form);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
            if (mode->currentIndex() == int(Release::Mode::Preset) && preset->currentIndex() <= 0) {
                preset->showPopup();
                return;
            }
            dialog.accept();
        });
        connect(&seq, &Sequencer::changed, &dialog, &QDialog::reject);
        if (!dialog.exec() || seq.current() != originalList || list != originalList || seq.sequence(list).id != sequence.id) return;
        const int level = scope->currentIndex();
        const auto gate = hold->currentData().toULongLong();
        const auto mod = weight->currentData().toULongLong();
        const auto old = step.control;
        const Release release{Release::Mode(mode->currentIndex()), seconds->value(), preset->currentData().toULongLong()};
        for (int i = row; i < last->value(); ++i) {
            auto &cue = sequence.steps[std::size_t(i)];
            if (section->isModified()) cue.section = section->text().trimmed().toStdString();
            if (group->isModified()) cue.group = group->text().trimmed().toStdString();
            if (scene->isModified()) cue.scene = scene->text().trimmed().toStdString();
            if (release != initial) cue.control.release = release;
            if (mod != old.weight) cue.control.weight = mod;
            if (depth->value() != qRound(old.depth * 100)) cue.control.depth = depth->value()/100.;
        }
        if (gate != old.holds[std::size_t(level)]) sequence.assignHold(std::size_t(row), std::size_t(last->value()), std::size_t(level), gate);
        show.context().history.stack().push(new sequenceview::SetSequence(seq, list, seq.sequence(list), sequence, tr("Edit cue properties")));
    }
public:
    Score(Scenario &scenario, bool live, QWidget *parent) : QWidget(parent), show(scenario), seq(show.sequencer()) {
        auto layout = column(this);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        search->setPlaceholderText(tr("Find cue, section, variable or scene…"));
        filter->addItems({tr("All cues"), tr("On hold"), tr("Holds"), tr("Weighted"), tr("Scenes")});
        bar->addWidget(search, 1);
        bar->addWidget(filter);
        auto button = [&](QString title, auto fn) {
            auto *b = new QPushButton(title);
            bar->addWidget(b);
            connect(b, &QPushButton::clicked, this, fn);
        };
        auto *causal = new QPushButton(tr("Cause && effect"));
        causal->setObjectName("causalToggle");
        causal->setCheckable(true);
        bar->insertWidget(0, causal);
        auto *navigator = new QWidget;
        auto *nav = new QHBoxLayout(navigator);
        nav->setContentsMargins(0,0,0,0);
        bar->addWidget(navigator);
        auto *outer = bar;
        bar = nav;
        button(tr("Overview"), [this] { tree->collapseAll(); });
        button(tr("Groups"), [this] { tree->collapseAll(); tree->expandToDepth(0); });
        button(tr("All"), [this] { tree->expandAll(); });
        bar = outer;
        target->addItems({tr("Current cue"), tr("Next cue"), tr("Selected cue")});
        target->setCurrentIndex(live ? 0 : 2);
        target->hide();
        bar->addWidget(target);
        heading->setTextFormat(Qt::PlainText);
        heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        heading->hide();
        bar->addWidget(heading, 2);
        if (!live) button(tr("Properties…"), [this] { edit(); });
        button(tr("Load next"), [this] { if (inspected() >= 0) seq.loadAsNext(list, inspected()); });
        follow->setChecked(live);
        bar->addWidget(follow);
        bar->addWidget(status);
        layout->addWidget(strip);
        strip->setFixedHeight(22);
        strip->setCursor(Qt::PointingHandCursor);
        strip->setToolTip(tr("Jump to a cue without playing it · amber = on hold"));
        strip->select = [this](int i) {
            search->clear();
            filter->setCurrentIndex(0);
            follow->setChecked(false);
            focus(i);
            target->setCurrentIndex(2);
            refresh();
        };
        tree->setHeaderLabels({tr("Cue  /  action"), tr("Hold"), tr("Weight"), tr("Scene"), tr("State")});
        tree->setUniformRowHeights(true);
        tree->setIndentation(16);
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->setColumnWidth(1, 150);
        tree->setColumnWidth(2, 135);
        tree->setColumnWidth(3, 80);
        tree->setColumnWidth(4, 140);
        tree->setStyleSheet("QTreeView::item { height: 29px; }");
        pages->addWidget(tree);
        flow = table(this, {tr("Input   →"), tr("Condition / action   →"), tr("Output")});
        flow->setObjectName("causalFlow");
        flow->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        flow->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        flow->verticalHeader()->setDefaultSectionSize(34);
        pages->addWidget(flow);
        layout->addWidget(pages, 1);
        connect(causal, &QPushButton::toggled, this, [this, navigator](bool on) {
            pages->setCurrentIndex(on ? 1 : 0);
            navigator->setVisible(!on);
            search->setVisible(!on);
            filter->setVisible(!on);
            follow->setVisible(!on);
            heading->setVisible(on);
            target->setVisible(on);
            refresh();
        });
        connect(target, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (index == 2 && pages->currentIndex()) follow->setChecked(false);
            refresh();
        });
        detail->setTextFormat(Qt::PlainText);
        detail->setWordWrap(true);
        detail->setMinimumHeight(36);
        auto foot = new QHBoxLayout;
        foot->addWidget(detail, 1);
        foot->addWidget(simulate);
        if (!live) {
            auto *validate = new QPushButton(tr("Check show"));
            foot->addWidget(validate);
            connect(validate, &QPushButton::clicked, this, &Score::check);
        }
        layout->addLayout(foot);
        connect(simulate, &QPushButton::clicked, this, [this] {
            QMenu menu(this);
            for (const auto &v : show.variables()) {
                auto source = v.source;
                if (!source.device) continue;
                auto sub = menu.addMenu(v.name + "   ·   " + source.path);
                for (double fraction : {0., .25, .5, .75, 1.}) {
                    const double raw = v.mapping ? std::lerp(v.inputLow, v.inputHigh, fraction) : fraction;
                    sub->addAction(QString::number(raw), this, [this, source, raw] {
                        if (show.simulation()) show.simulate(source, raw);
                    });
                }
            }
            menu.exec(simulate->mapToGlobal(QPoint(0,0)));
        });
        auto *shortcut = new QShortcut(QKeySequence("Ctrl+K"), this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, search, [this] { search->setFocus(); search->selectAll(); });
        connect(search, &QLineEdit::textChanged, this, [this] { refresh(); tree->expandAll(); });
        connect(filter, &QComboBox::currentIndexChanged, this, [this] { refresh(); tree->expandAll(); });
        connect(follow, &QCheckBox::toggled, this, [this] { previous = -2; refresh(); });
        connect(&seq, &Sequencer::changed, this, &Score::rebuild);
        connect(&seq, &Sequencer::positionChanged, this, [this] { if (list != seq.current()) rebuild(); });
        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
        timer->start(200);
        rebuild();
    }
};
}

QWidget *Scenario::scoreView(bool live, QWidget *parent)
{
    return new Score(*this, live, parent);
}

QWidget *Scenario::activityView(QWidget *parent, bool showStopAll)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *play = new QPushButton(tr("Play selected"), panel);
    auto *stop = new QPushButton(tr("Stop selected"), panel);
    auto *running = new QCheckBox(tr("Active only"), panel);
    running->setChecked(!showStopAll);
    actions->addWidget(running);
    auto *all = new QPushButton(tr("Stop all"), panel);
    for (auto *action : {play, stop, all}) actions->addWidget(action);
    all->setVisible(showStopAll);
    actions->addStretch();
    layout->addLayout(actions);
    auto *view = table(panel, {tr("Timeline"), tr("State"), tr("Pass"), tr("Position"), tr("Progress")});
    auto *split = new QSplitter(Qt::Vertical, panel);
    split->setObjectName("activitySplit");
    split->setHandleWidth(7);
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    split->addWidget(view);
    auto *waiting = table(panel, {tr("Rule"), tr("Waiting for"), tr("Current value"), tr("Action")});
    split->addWidget(waiting);
    auto *cues = table(panel, {tr("Cue list"), tr("State"), tr("Next cue")});
    split->addWidget(cues);
    split->setSizes({360, 240, 150});
    view->setObjectName("playback");
    for (auto *grid : {view, waiting, cues}) {
        if (grid != view) grid->setObjectName("monitor");
        grid->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        grid->verticalHeader()->setDefaultSectionSize(38);
        grid->horizontalHeader()->setMinimumSectionSize(110);
        grid->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    for (auto *grid : {waiting, cues}) {
        grid->horizontalHeader()->setStretchLastSection(false);
        grid->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        grid->horizontalHeader()->setSectionResizeMode(grid->columnCount() - 1, QHeaderView::Stretch);
    }
    auto *progress = new QTableWidget(0, 3, panel);
    progress->setObjectName("presetTransitions");
    progress->setHorizontalHeaderLabels({tr("Preset"), tr("Fade progress"), tr("Remaining")});
    progress->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    progress->setColumnWidth(0, 230);
    progress->setColumnWidth(2, 170);
    progress->verticalHeader()->hide();
    progress->setEditTriggers(QAbstractItemView::NoEditTriggers);
    progress->setMaximumHeight(155);
    progress->hide();
    layout->insertWidget(0, progress);
    auto *lastPreset = new QLabel(panel);
    lastPreset->setTextFormat(Qt::PlainText);
    lastPreset->setWordWrap(true);
    layout->insertWidget(0, lastPreset);
    const auto update = [this, view, waiting, cues, lastPreset, split, running, play, stop, progress] {
        if (!split->isVisible()) return;
        const bool timelines = !m_animations.empty();
        view->setVisible(timelines);
        running->setVisible(timelines);
        play->setVisible(timelines);
        stop->setVisible(timelines);
        const int rowHeight = split->height() < 450 ? 28 : 38;
        for (auto *grid : {view, waiting, cues}) {
            if (grid->verticalHeader()->defaultSectionSize() != rowHeight)
                grid->verticalHeader()->setDefaultSectionSize(rowHeight);
        }
        const auto timelineName = [this](quint64 id) {
            const auto *a = animation(id);
            return a ? QString::fromStdString(a->name) : tr("Missing timeline");
        };
        QList<int> active;
        for (int i = 0; i < m_triggers.size(); ++i)
            if (armed(m_triggers[i])) active.append(i);
        waiting->setRowCount(int(active.size()));
        for (int row = 0; row < active.size(); ++row) {
            const int i = active[row];
            const auto &rule = m_triggers[i];
            QString readingText = QStringLiteral("—");
            bool rearm = false;
            if (!rule.completed) {
                if (const auto reading = value(rule.source)) {
                    readingText = QString::number(*reading, 'g', 5);
                    rearm = (*reading >= rule.threshold) == (rule.edge == Trigger::Edge::Rising);
                }
            }
            QString condition;
            if (m_waiting.contains(std::size_t(i))) {
                const auto dependency = rule.mode == Trigger::Mode::After &&
                    state(rule.other) != core::scenario::State::Stopped ? rule.other : rule.timeline;
                condition = tr("Queued · %1 to finish").arg(timelineName(dependency));
            } else if (rule.onlyWhile && state(rule.onlyWhile) != core::scenario::State::Playing) {
                condition = tr("%1 to play").arg(timelineName(rule.onlyWhile));
            } else if (rule.completed) {
                condition = tr("%1 to finish").arg(timelineName(rule.completed));
            } else if (rule.timeline) {
                const bool rising = rule.edge == Trigger::Edge::Rising;
                if (rearm)
                    condition = tr("Rearm · %1 %2 %3").arg(addressName(rule.source), rising ? "<" : "≥").arg(rule.threshold);
                else
                    condition = tr("%1 crosses %2 %3").arg(addressName(rule.source))
                        .arg(rule.threshold).arg(rising ? "↑" : "↓");
            } else {
                condition = tr("Value from %1").arg(addressName(rule.source));
            }
            rowValues(waiting, row, {rule.name, condition, readingText, rule.timeline
                ? tr("Play %1").arg(timelineName(rule.timeline)) : addressName(rule.target)});
            waiting->item(row, 1)->setForeground(current().warn);
        }
        waiting->setVisible(!active.isEmpty());
        cues->setRowCount(m_seq.count());
        for (int i = 0; i < m_seq.count(); ++i) {
            const auto &sequence = m_seq.sequence(i);
            const int position = m_seq.positionOf(i);
            int next = i == m_seq.current() ? m_seq.next() : position + 1;
            if (next >= int(sequence.steps.size())) next = sequence.loop && !sequence.steps.empty() ? 0 : -1;
            QString cue = tr("End of list");
            if (next >= 0 && next < int(sequence.steps.size())) {
                const auto &step = sequence.steps[std::size_t(next)];
                cue = cueName(step, next);
            }
            const auto status = next >= 0 && next < int(sequence.steps.size()) && !permits(sequence.steps[std::size_t(next)].control)
                ? waitingFor(sequence.steps[std::size_t(next)].control) : m_seq.active(i) ? tr("Cue in progress")
                : next < 0 || sequence.steps.empty() ? tr("Idle")
                : !sequence.clockParam.empty() && sequence.steps[std::size_t(next)].at >= 0
                    ? tr("Waiting for GO or timecode %1 s").arg(sequence.steps[std::size_t(next)].at) : tr("Waiting for GO");
            rowValues(cues, i, {QString::fromStdString(sequence.name), status, cue});
        }
        cues->setVisible(m_seq.count() > 0);
        const auto activePresets = m_ramps.progress();
        progress->setVisible(!activePresets.empty());
        progress->setRowCount(int(activePresets.size()));
        progress->setFixedHeight(progress->horizontalHeader()->height() + 2
            + std::min(4, int(activePresets.size())) * progress->verticalHeader()->defaultSectionSize());
        int line = 0;
        for (const auto &[id, summary] : activePresets) {
            const double age = elapsed() - summary.start;
            rowValues(progress, line, {QString::fromStdString(summary.name), {}, tr("%1 s · %2 active")
                .arg(std::max(0., summary.end - age), 0, 'f', 1).arg(summary.count)});
            auto *bar = static_cast<FadeBar *>(progress->cellWidget(line, 1));
            if (!bar) {
                bar = new FadeBar;
                progress->setCellWidget(line, 1, bar);
            }
            bar->setProgress(age, summary.delay, summary.end - summary.delay);
            ++line;
        }
        lastPreset->setText(m_lastPreset);
        lastPreset->setVisible(!m_lastPreset.isEmpty());
        view->setRowCount(int(m_animations.size()));
        int row = 0;
        for (const auto &[id, a] : m_animations) {
            view->setRowHidden(row, running->isChecked() && a.state == tl::State::Stopped);
            const QString state[] = {tr("Stopped"), tr("Playing"), m_fades.contains(id) ? tr("Fading") : tr("Paused")};
            const auto &history = runs();
            const auto last = std::find_if(history.crbegin(), history.crend(), [id](const RunSpan &run) { return run.timeline == id; });
            const bool completed = a.state == tl::State::Stopped && last != history.crend() && last->completed;
            const QString passes = a.loop == tl::Loop::Once ? "1" : a.repeat ? QString::number(a.repeat) : "∞";
            const int pass = completed ? last->passes : a.pass();
            rowValues(view, row, {QString::fromStdString(a.name), completed ? tr("Completed") : state[int(a.state)],
                QString("%1 / %2").arg(pass).arg(passes), QString("%1 s").arg(completed ? a.passDuration() : a.position(), 0, 'f', 2)});
            view->item(row, 0)->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
            view->item(row, 1)->setForeground(a.state == tl::State::Playing ? current().live : current().text);
            auto *bar = qobject_cast<QProgressBar *>(view->cellWidget(row, 4));
            if (!bar) {
                bar = new QProgressBar(view);
                bar->setTextVisible(false);
                view->setCellWidget(row, 4, bar);
            }
            bar->setValue(completed ? 100 : qBound(0, int(a.progress() * 100), 100));
            ++row;
        }
    };
    auto *refresh = new QTimer(panel);
    refresh->setInterval(100);
    connect(refresh, &QTimer::timeout, panel, update);
    refresh->start();
    connect(this, &Scenario::changed, panel, [view, update] {
        view->setCurrentCell(-1, -1);
        update();
    });
    const auto selected = [view] {
        auto *item = view->item(view->currentRow(), 0);
        return item ? item->data(Qt::UserRole).toULongLong() : 0;
    };
    const auto enableTransport = [=] {
        play->setEnabled(selected() != 0);
        stop->setEnabled(selected() != 0);
    };
    connect(view, &QTableWidget::currentCellChanged, panel, enableTransport);
    enableTransport();
    connect(play, &QPushButton::clicked, panel, [this, selected] { transport(selected(), tl::Action::Play); });
    connect(stop, &QPushButton::clicked, panel, [this, selected] { transport(selected(), tl::Action::Stop); });
    connect(all, &QPushButton::clicked, panel, [this] { stopAll(m_seq); });
    connect(view, &QTableWidget::cellDoubleClicked, panel, [this, selected] { setCurrentTimeline(selected()); });
    return panel;
}

QWidget *Scenario::eventView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *mode = new QCheckBox(tr("Simulated outputs"), panel);
    mode->setChecked(m_simulation);
    auto *replay = new QPushButton(tr("Replay last input"), panel);
    auto *record = new QPushButton(tr("Record session"), panel);
    auto *playSession = new QPushButton(tr("Replay session"), panel);
    auto *count = new QLabel(panel);
    actions->addWidget(record);
    actions->addWidget(playSession);
    actions->addWidget(count);
    actions->addWidget(mode);
    actions->addWidget(replay);
    actions->addStretch();
    layout->addLayout(actions);
    auto *log = table(panel, {tr("Time"), tr("Source"), tr("Result")});
    log->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    log->verticalHeader()->setDefaultSectionSize(24);
    log->setColumnWidth(0, 110);
    log->setColumnWidth(1, 245);
    layout->addWidget(log);
    const auto update = [this, log, replay] {
        auto *scroll = log->verticalScrollBar();
        const bool follow = scroll->value() == scroll->maximum();
        log->setRowCount(int(m_events.size()));
        for (int i = 0; i < m_events.size(); ++i) {
            const auto &event = m_events[i];
            rowValues(log, i, {QString("%1 s").arg(event.time, 0, 'f', 3), event.source, event.result});
        }
        replay->setEnabled(m_simulation && !recording() && !replaying() && m_lastTest.has_value());
        if (follow) log->scrollToBottom();
    };
    const auto session = [this, record, playSession, count, replay] {
        record->setText(recording() ? tr("Stop capture") : tr("Record session"));
        record->setEnabled(!replaying());
        playSession->setText(replaying() ? tr("Stop replay") : tr("Replay session"));
        playSession->setEnabled(!recording() && recordedSamples() > 0);
        replay->setEnabled(simulation() && !recording() && !replaying() && m_lastTest.has_value());
        count->setText(tr("%1 samples").arg(recordedSamples()));
    };
    connect(this, &Scenario::sessionChanged, panel, session);
    connect(record, &QPushButton::clicked, panel, [this] { recording() ? stopRecording() : startRecording(); });
    connect(playSession, &QPushButton::clicked, panel, [this] {
        if (replaying()) stopAll(m_seq);
        else replaySession();
    });
    auto *flush = new QTimer(panel);
    flush->setSingleShot(true);
    flush->setInterval(100);
    connect(flush, &QTimer::timeout, panel, update);
    connect(this, &Scenario::eventAdded, panel, [flush] {
        if (!flush->isActive()) flush->start();
    });
    connect(this, &Scenario::simulationChanged, panel, update);
    connect(mode, &QCheckBox::toggled, this, &Scenario::setSimulation);
    connect(this, &Scenario::simulationChanged, mode, &QCheckBox::setChecked);
    connect(replay, &QPushButton::clicked, this, &Scenario::replay);
    update();
    session();
    return panel;
}

} // namespace pxs::scenario
