// The set-up of a show: its devices, the parameters a preset captures, the presets.
#include "Rules.h"
#include "ViewKit.h"
#include <pxs/Popup.h>
#include <pxs/devicemanager/OscQueryView.h>

namespace pxs::scenario {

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
        const bool known = m_show.animParamValue(m_id, path, &value);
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

} // namespace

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
                view->setReadOnly(!outputsEnabled());
                connect(this, &Scenario::outputsChanged, view, [view](bool on) { view->setReadOnly(!on); });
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
            tell(panel, tr("OSCQuery"), tr("Enter a host and HTTP port."), QMessageBox::Warning);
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
        const auto chosen = std::make_shared<const core::scenario::CaptureScope>(*scope); // as it is now, whatever is ticked meanwhile
        QList<Address> targets;
        if (chosen->mode != Preset::Scope::Empty)
            for (const auto &target : presetScope())
                if (chosen->mode == Preset::Scope::Full || chosen->contains(coreAddress(target))) targets.append(target);
        const auto keep = [=, this](const QList<Address> &silent) {
            save->setEnabled(true);
            auto result = capture(*chosen);
            // One that did not answer has only what it held before: not a current value
            std::erase_if(result.entries, [&](const auto &entry) {
                if (!silent.contains(Address{entry.target.device, QString::fromStdString(entry.target.path)})) return false;
                result.missing.push_back(entry.target);
                return true;
            });
            if (chosen->mode != Preset::Scope::Empty && result.entries.empty()) {
                feedback->setText(tr("No values received. Check the connection and refresh parameters."));
                return;
            }
            Preset preset;
            preset.name = name->text().trimmed();
            preset.scope = chosen->mode;
            for (const auto &entry : result.entries)
                preset.entries.append({{entry.target.device, QString::fromStdString(entry.target.path)}, entry.value});
            if (!result.missing.empty() && ask(panel, tr("Incomplete capture"),
                tr("%1 unavailable. Save only the %2 received values?").arg(result.missing.size()).arg(result.entries.size())) != QMessageBox::Yes) return;
            auto list = presets();
            list.append(preset);
            setPresets(list);
            saved->selectRow(int(list.size()) - 1);
            name->clear();
            feedback->setText(tr("Saved %1 values").arg(result.entries.size()));
        };
        save->setEnabled(false);
        readValues(targets, [alive = QPointer<QWidget>(panel), keep](const QList<Address> &silent) { if (alive) keep(silent); });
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
        else feedback->setText(m_events.isEmpty() ? QString() : m_events.last().result);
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

} // namespace pxs::scenario
