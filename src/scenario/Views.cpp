#include <pxs/Scenario.h>

#include <pxs/DeviceTargetMenu.h>
#include <pxs/FlowLayout.h>
#include <pxs/Theme.h>
#include <pxs/TimelineEditor.h>

#include <QtWidgets>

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
    const auto name = show.context().devices.nameOf(address.device);
    return (name.isEmpty() ? tr("Missing device") : name) + "  " + address.path;
}

QPushButton *addressPicker(Scenario &show, const Address &address, bool source, QWidget *parent,
                           std::function<void(Address)> select)
{
    auto *button = new QPushButton(label(show, address), parent);
    auto value = std::make_shared<Address>(address);
    QObject::connect(&show.context().devices, &devices::Devices::changed, button,
                     [&show, button, value] { button->setText(label(show, *value)); });
    QObject::connect(button, &QPushButton::clicked, button, [&show, button, value, source, select] {
        QMenu menu(button);
        auto &devices = show.context().devices;
        const auto choose = [&show, button, value, select](quint64 id, const ParamInfo &param) {
            *value = {id, QString::fromStdString(param.path)};
            button->setText(label(show, *value));
            select(*value);
        };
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
            });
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
                : QUndoCommand(text), show(model), before(std::move(original)), after(std::move(replacement)), key(merge) {}
            int id() const override { return key.isEmpty() ? -1 : 0x514c; }
            bool mergeWith(const QUndoCommand *command) override
            {
                const auto *edit = dynamic_cast<const Edit *>(command);
                if (!edit || &edit->show != &show || edit->after.id != after.id || edit->key != key) return false;
                after = edit->after;
                return true;
            }
            void undo() override { show.setAnimation(before.id, before); }
            void redo() override { show.setAnimation(after.id, after); }
        private:
            Scenario &show;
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
    view->verticalHeader()->setDefaultSectionSize(24);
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
        if (item->text() != values[col]) item->setText(values[col]);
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
    dialog.setWindowTitle(tr("Interaction"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(rule.name, &dialog);
    auto *trigger = timelineChoice(show, &dialog, rule.timeline, tr("Relay the value"));
    auto *target = addressPicker(show, rule.target, false, &dialog, [&rule](Address a) { rule.target = a; });
    auto *completed = timelineChoice(show, &dialog, rule.completed, tr("Device input"));
    auto *other = timelineChoice(show, &dialog, rule.other, tr("Choose a timeline…"));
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

void editPreset(Scenario &show, QWidget *parent, int index)
{
    auto presets = show.presets();
    Preset preset = index < 0 ? Preset{} : presets.value(index);
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Preset"));
    auto *form = new QFormLayout(&dialog);
    auto *name = new QLineEdit(preset.name, &dialog);
    auto *value = new QDoubleSpinBox(&dialog);
    value->setRange(-1e9, 1e9);
    value->setDecimals(4);
    value->setValue(preset.value);
    form->addRow(tr("Name"), name);
    form->addRow(tr("Target"), addressPicker(show, preset.target, false, &dialog, [&preset](Address a) { preset.target = a; }));
    form->addRow(tr("Value"), value);
    auto *error = new QLabel(&dialog);
    form->addRow(error);
    auto *buttons = dialogButtons(dialog, *form);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        preset.name = name->text().trimmed();
        preset.value = value->value();
        if (preset.name.isEmpty() || !preset.target.device) {
            error->setText(tr("Enter a name and select a target."));
            return;
        }
        dialog.accept();
    });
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
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) return {};
        const auto &path = m_params->at(std::size_t(index.row())).path;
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
    // Qt asks the model for visible cells only. Never resize a column by probing the entire namespace.
    auto *timer = new QTimer(tree);
    connect(timer, &QTimer::timeout, tree, [tree] {
        if (tree->isVisible()) tree->viewport()->update();
    });
    timer->start(160);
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
    auto *inspector = new QCheckBox(tr("Track inspector"), panel);
    toolbar->addWidget(selector, 1);
    toolbar->addWidget(add);
    toolbar->addWidget(rename);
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

    const auto update = [this, selector, rename] {
        const QSignalBlocker blocker(selector);
        selector->clear();
        for (const auto &[id, name] : timelines()) selector->addItem(name, QVariant::fromValue<qulonglong>(id));
        selector->setCurrentIndex(selector->findData(QVariant::fromValue<qulonglong>(currentTimeline())));
        rename->setEnabled(currentTimeline() != 0);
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
    update();
    return panel;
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
        preset->setEnabled(index >= 0 && !m_presets.isEmpty());
        group->setEnabled(index >= 0 && m_animations.size() > 1);
        clock->setEnabled(index >= 0);
        const auto &sequence = m_seq.sequence(index);
        clock->setText(sequence.clockParam.empty() ? tr("Clock source") : QString::fromStdString(sequence.clockParam));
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
        devices::addDeviceSources(&menu, m_context.devices, clock, [configure](quint64 id, const ParamInfo &param) {
            configure(id, QString::fromStdString(param.path));
        }, sequence.clockLayer, QString::fromStdString(sequence.clockParam));
        menu.exec(clock->mapToGlobal(QPoint(0, clock->height())));
    });
    connect(loop, &QCheckBox::toggled, panel, [edit](bool on) {
        edit(tr("Change sequence loop"), [on](auto &seq) { seq.loop = on; });
    });
    connect(preset, &QPushButton::clicked, panel, [this, panel, edit] {
        QStringList names;
        for (int i = 0; i < m_presets.size(); ++i) names << QString("%1 · %2").arg(i + 1).arg(m_presets[i].name);
        const auto selected = QInputDialog::getItem(panel, tr("Preset cue"), tr("Preset"), names, 0, false);
        const auto index = names.indexOf(selected);
        if (index < 0) return;
        Sequencer::Step step;
        step.snapshot = quint64(index + 1);
        step.description = m_presets[index].name.toStdString();
        edit(tr("Add preset cue"), [step](auto &seq) { seq.steps.push_back(step); });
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
    auto *add = new QPushButton(tr("+ Interaction"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *simulate = new QPushButton(tr("Simulate input"), panel);
    for (auto *action : {add, edit, remove, simulate}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *rules = table(panel, {tr("Interaction"), tr("Source"), tr("Destination"), tr("Execution")});
    layout->addWidget(rules);
    const auto refresh = [this, rules] {
        rules->setRowCount(int(m_triggers.size()));
        for (int i = 0; i < m_triggers.size(); ++i) {
            const auto &t = m_triggers[i];
            const auto *a = animation(t.timeline);
            const QString mode[] = {tr("In parallel"), tr("Replace"), tr("After completion")};
            rowValues(rules, i, {t.name, label(*this, t.source),
                t.timeline ? (a ? QString::fromStdString(a->name) : tr("Missing timeline")) : label(*this, t.target),
                t.timeline ? mode[int(t.mode)] : tr("Relay value")});
        }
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
    simulate->setEnabled(m_simulation);
    connect(this, &Scenario::simulationChanged, simulate, &QWidget::setEnabled);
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

QWidget *Scenario::presetEditor(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Preset"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *recall = new QPushButton(tr("Recall"), panel);
    for (auto *action : {add, edit, recall}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *presets = table(panel, {tr("Preset"), tr("Target"), tr("Value")});
    layout->addWidget(presets);
    const auto refresh = [this, presets] {
        presets->setRowCount(int(m_presets.size()));
        for (int i = 0; i < m_presets.size(); ++i) {
            const auto &p = m_presets[i];
            rowValues(presets, i, {p.name, label(*this, p.target), QString::number(p.value)});
        }
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(&m_context.devices, &devices::Devices::changed, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [this, panel] { editPreset(*this, panel, -1); });
    connect(edit, &QPushButton::clicked, panel, [this, panel, presets] {
        if (presets->currentRow() >= 0) editPreset(*this, panel, presets->currentRow());
    });
    const auto fire = [this, presets] { this->recall(presets->currentRow()); };
    connect(recall, &QPushButton::clicked, panel, fire);
    connect(presets, &QTableWidget::cellDoubleClicked, panel, fire);
    refresh();
    return panel;
}

QWidget *Scenario::activityView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *play = new QPushButton(tr("Play selected"), panel);
    auto *stop = new QPushButton(tr("Stop selected"), panel);
    auto *all = new QPushButton(tr("Stop all"), panel);
    for (auto *action : {play, stop, all}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *view = table(panel, {tr("Timeline"), tr("State"), tr("Pass"), tr("Position"), tr("Progress")});
    layout->addWidget(view);
    const auto update = [this, view] {
        if (!view->isVisible()) return;
        view->setRowCount(int(m_animations.size()));
        int row = 0;
        for (const auto &[id, a] : m_animations) {
            const QString state[] = {tr("Stopped"), tr("Playing"), tr("Paused")};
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
    const auto selected = [view] {
        auto *item = view->item(view->currentRow(), 0);
        return item ? item->data(Qt::UserRole).toULongLong() : 0;
    };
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
    layout->addWidget(log);
    const auto update = [this, log, replay] {
        log->setRowCount(int(m_events.size()));
        for (int i = 0; i < m_events.size(); ++i) {
            const auto &event = m_events[i];
            rowValues(log, i, {QString("%1 s").arg(event.time, 0, 'f', 3), event.source, event.result});
        }
        replay->setEnabled(m_simulation && !recording() && !replaying() && m_lastTest.has_value());
        log->scrollToBottom();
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
    connect(this, &Scenario::eventAdded, panel, update);
    connect(this, &Scenario::simulationChanged, panel, update);
    connect(mode, &QCheckBox::toggled, this, &Scenario::setSimulation);
    connect(this, &Scenario::simulationChanged, mode, &QCheckBox::setChecked);
    connect(replay, &QPushButton::clicked, this, &Scenario::replay);
    update();
    session();
    return panel;
}

} // namespace pxs::scenario
