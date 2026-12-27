// The dialogs that edit a rule, a variable and a preset.
#include "ViewKit.h"
#include <pxs/Popup.h>
#include <pxs/PresetView.h>

namespace pxs::scenario {

namespace {

QDoubleSpinBox *numberField(QWidget *parent, double number)
{
    auto *field = new QDoubleSpinBox(parent);
    field->setRange(-1e9, 1e9);
    field->setDecimals(6);
    field->setValue(number);
    return field;
}

} // namespace

void editTrigger(Scenario &show, QWidget *parent, int index)
{
    const Trigger original = index < 0 ? Trigger{} : show.triggers().value(index);
    Trigger rule = original;
    const Popup<QDialog> popup(parent);
    QDialog &dialog = *popup;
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
        for (auto *field : QList<QWidget *>{debounce, mode, retrigger}) // onlyWhile holds a relay too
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
    // The rules as they are now: others may have come, gone or changed while the dialog was open
    auto rules = show.triggers();
    if (index >= 0 && rules.value(index) != original) {
        const auto moved = rules.indexOf(original);
        if (moved >= 0) index = int(moved);
        else if (index >= rules.size() || rules[index].name != original.name) index = -1; // removed: what was typed is kept, as a new one
    }
    if (index < 0) rules.append(rule);
    else rules[index] = rule;
    show.setTriggers(std::move(rules));
}

void editVariable(Scenario &show, QWidget *parent, Variable variable)
{
    const Popup<QDialog> popup(parent);
    QDialog &dialog = *popup;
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
    Preset preset = index < 0 ? Preset{} : show.presets().value(index);
    const Popup<QDialog> popup(parent);
    QDialog &dialog = *popup;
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
    const auto keepValues = [&](const QList<Address> &silent) {
        // One that did not answer has only what it held before: not a current value
        const auto now = [&](const Address &target) { return silent.contains(target) ? std::nullopt : show.captureValue(target); };
        int unavailable = 0;
        if (preset.scope == Preset::Scope::Full) {
            preset.entries.clear();
            for (const auto &target : show.presetScope()) {
                if (const auto current = now(target)) preset.entries.append({target, *current});
                else ++unavailable;
            }
        } else {
            for (auto &entry : preset.entries) {
                if (const auto current = now(entry.target)) entry.value = *current;
                else ++unavailable;
            }
        }
        status->setText(unavailable ? tr("%1 targets have no current value.").arg(unavailable) : QString());
        refresh();
    };
    const auto captureValues = [&] {
        QList<Address> targets;
        if (preset.scope == Preset::Scope::Full) targets = show.presetScope();
        else for (const auto &entry : std::as_const(preset.entries)) targets.append(entry.target);
        status->setText(tr("Reading the devices…"));
        // Not accepted before the values are there
        auto *box = dialog.findChild<QDialogButtonBox *>();
        if (box) box->setEnabled(false);
        show.readValues(targets, [open = QPointer<QDialog>(&dialog), box, &keepValues](const QList<Address> &silent) {
            if (!open || !open->isVisible()) return;
            if (box) box->setEnabled(true);
            keepValues(silent);
        });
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
        const Popup<QDialog> targetDialogPopup(&dialog);
        QDialog &targetDialog = *targetDialogPopup;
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
        if (!accepted) return;
        preset.entries[row].value = value;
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
    auto presets = show.presets(); // as they are now, as for the rules
    const auto held = preset.id ? std::ranges::find(presets, preset.id, &Preset::id) : presets.end();
    if (held == presets.end()) presets.append(preset);
    else *held = preset;
    show.setPresets(std::move(presets));
}

void Scenario::editRule(QWidget *parent, int rule) { editTrigger(*this, parent, rule); }

} // namespace pxs::scenario
