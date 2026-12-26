#include <pxs/devicemanager/DmxPage.h>

#include <pxs/devicemanager/SideFrame.h>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <set>
#include <algorithm>

namespace pxs::devicemanager {

DmxPage::DmxPage(Context &context, pxs::dmx::Sender &sender) : m_context(context), m_sender(&sender) { build(); }
DmxPage::DmxPage(Context &context) : m_context(context) { build(); }

void DmxPage::build()
{
    auto &context = m_context;
    // As every page of the manager: the outputs in the column on the left, the selected one and what the network says on the right
    auto *page = new QSplitter(Qt::Vertical);
    m_panel = new DmxOutputs(this);
    m_panel->setDefaultSourceName(context.appName);
    m_panel->setIdSource([this] { return m_context.devices.nextDmxOutputId(); });
    m_panel->setStateSource([this](quint64 id) { return m_sender ? m_sender->state(id) : m_context.devices.dmxOutputState(id); });
    m_in = new DmxInputs(this);
    m_inputList = m_in->inputs();
    // The inputs over the outputs in the column; the settings of the one selected, an input or an output, on the right
    auto *column = sideFrame(this, page);
    column->addWidget(m_in->side());
    column->addWidget(m_panel->side(), 1);
    m_forms = new QStackedWidget;
    for (QWidget *form : {m_panel->form(), m_in->form()}) {
        auto *scroll = new QScrollArea;
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        scroll->setWidget(form);
        m_forms->addWidget(scroll);
    }
    auto *bottom = new QWidget;
    auto *v = new QVBoxLayout(bottom);
    v->setContentsMargins(0, 0, 0, 0);
    // What is looked at: the universe, as the network numbers it (Art-Net from 0, sACN from 1) of the protocol of what is selected
    auto *bar = new QHBoxLayout;
    m_universe = new QSpinBox;
    m_universe->setObjectName(QStringLiteral("dmxUniverse"));
    m_universe->setPrefix(tr("Universe "));
    m_universe->setRange(0, 32767);
    m_activeOnly = new QCheckBox(tr("Active channels only"));
    auto *releaseAll = new QPushButton(tr("Release overrides"));
    releaseAll->setVisible(m_sender != nullptr);
    releaseAll->setToolTip(tr("Every channel set here by hand follows the network again"));
    bar->addWidget(m_universe);
    m_view = new QButtonGroup(this);
    const struct { View view; QString text, name, tip; } views[] = {
        {Sent, tr("Output"), QStringLiteral("dmxViewOutput"), tr("What this application sends")},
        {Received, tr("Input"), QStringLiteral("dmxViewInput"), tr("What the network carries, as the inputs hear it")},
        {Both, tr("Both"), QStringLiteral("dmxViewBoth"), tr("The highest of what is sent and what is heard, channel by channel")}};
    for (const auto &view : views) {
        auto *button = new QPushButton(view.text);
        button->setObjectName(view.name);
        button->setToolTip(view.tip);
        button->setCheckable(true);
        m_view->addButton(button, view.view);
        bar->addWidget(button);
    }
    m_view->button(Received)->setChecked(true);
    connect(m_view, &QButtonGroup::idClicked, this, [this] {
        m_autoSelect = false;
        show_();
    });
    bar->addWidget(m_activeOnly);
    bar->addWidget(releaseAll);
    bar->addStretch(1);
    m_signal = new QLabel;
    bar->addWidget(m_signal);
    m_grid = new pxs::dmx::ChannelGrid;
    m_grid->setEditable(m_sender != nullptr);
    m_sources = new QListWidget;
    m_sources->setMaximumHeight(90);
    m_sources->setToolTip(tr("The universes heard: click one to look at it"));
    m_diag = new QLabel;
    m_diag->setWordWrap(true);
    v->addLayout(bar);
    v->addWidget(m_sources);
    v->addWidget(m_grid, 1);
    v->addWidget(m_diag);
    page->addWidget(m_forms);
    page->addWidget(bottom);
    page->setSizes({300, 400});

    if (m_sender) {
        m_context.devices.setDmxSender(m_sender);
        m_context.devices.setDmxStateSource([this](quint64 id) { return m_sender->state(id); });
    }
    for (auto &m : m_monitor) {
        m.setOwnSource([this](const pxs::dmx::Frame &f, const QHostAddress &a, quint16 p) {
            return m_sender ? pxs::dmx::ownsFrame(*m_sender, f, a, p) : m_context.devices.ownsDmxFrame(f, a, p);
        });
        m.setOwnLabel(tr("%1 output").arg(context.appName));
        connect(&m, &pxs::dmx::Monitor::logged, this, [this](const QString &line) { if (heard) heard(line); });
    }

    auto *looking = new QTimer(this);
    connect(looking, &QTimer::timeout, this, [this] { checkInterfaces(); });
    looking->start(3000);
    connect(m_universe, &QSpinBox::valueChanged, this, [this] { m_autoSelect = false; show_(); });
    connect(m_activeOnly, &QCheckBox::toggled, m_grid, &pxs::dmx::ChannelGrid::setActiveOnly);
    connect(m_sources, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int protocol = item->data(Qt::UserRole).toInt(), net = item->data(Qt::UserRole + 1).toInt();
        m_autoSelect = false;
        m_in->select(protocol);
        setView(Received);
        setProtocol(protocol);
        { const QSignalBlocker block(m_universe); m_universe->setValue(net); }
        show_();
    });
    // One thing is selected at a time, in the inputs or in the outputs: its settings are shown
    connect(m_in, &DmxInputs::selectionChanged, this, [this](int row) {
        if (row < 0) return;
        m_autoSelect = false;
        m_panel->clearSelection();
        m_forms->setCurrentIndex(1);
        setView(Received);
        show_();
    });
    connect(m_panel, &DmxOutputs::selectionChanged, this, [this](int row) {
        if (row < 0) return;
        m_autoSelect = false;
        m_in->clearSelection();
        m_forms->setCurrentIndex(0);
        setView(Sent);
        show_();
    });
    connect(m_in, &DmxInputs::inputsChanged, this, [this](const QList<DmxInput> &list, const QString &what) {
        const QList<DmxInput> before = m_inputList;
        m_inputList = list;
        m_context.history.step(what, [page = QPointer(this), before] { if (page) page->setInputs(before); },
                               [page = QPointer(this), after = list] { if (page) page->setInputs(after); });
        for (int i = 0; i < 2; ++i)
            if (before[i].enabled != list[i].enabled || before[i].interfaceAddress != list[i].interfaceAddress) startInput(i);
            else if (before[i].universes != list[i].universes) joinGroups();
        emit inputsEdited();
        show_();
    });
    connect(releaseAll, &QPushButton::clicked, this, [this] {
        m_hand.clear();
        m_grid->closeEditor();
        submit();
        show_();
    });
    connect(m_panel, &DmxOutputs::outputsChanged, this, [this](const QList<pxs::dmx::Output> &list) {
        if (m_setting) return;
        const QList<pxs::dmx::Output> before = m_outputs;
        m_outputs = list;
        if (before != m_outputs)
            m_context.history.step(tr("Edit DMX Outputs"), [page = QPointer(this), before] { if (page) page->setOutputs(before); },
                                   [page = QPointer(this), after = m_outputs] { if (page) page->setOutputs(after); });
        m_context.devices.setDmxOutputs({m_outputs.begin(), m_outputs.end()});
        submit();
    });
    connect(m_grid, &pxs::dmx::ChannelGrid::outputChosen, this, [this](const QVector<int> &channels, int value) {
        Layer &layer = m_hand[universe()];
        for (const int c : channels) {
            layer.levels[c - 1] = char(value);
            layer.held.setBit(c - 1);
        }
        submit();
        show_();
    });
    connect(m_grid, &pxs::dmx::ChannelGrid::releaseRequested, this, [this](const QVector<int> &channels) {
        Layer &layer = m_hand[universe()];
        for (const int c : channels) {
            layer.held.clearBit(c - 1);
            layer.levels[c - 1] = 0;
        }
        submit();
        show_();
    });
    // Muted: no output at all and the network is not heard
    connect(&m_context.router, &Router::muteChanged, this, [this, was = false]() mutable {
        const bool muted = m_context.router.muted(Kind::Dmx);
        if (muted == was) return;
        was = muted;
        startInput(0);
        startInput(1);
        submit();
    });
    auto *refresh = new QTimer(this);
    connect(refresh, &QTimer::timeout, this, [this] { for (auto &m : m_monitor) m.prune(); if (isVisible()) show_(); });
    refresh->start(100);
    startInput(0);
    startInput(1);
    m_in->select(0); // the first thing there is to look at
    m_autoSelect = true;
    // The outputs are the devices': read again whoever changes them (a project loaded, an undo of the host)
    connect(&m_context.devices, &dev::Devices::outputsChanged, this, [this] { follow(); });
    follow();
}

DmxPage::~DmxPage()
{
    if (!m_sender) return;
    m_context.devices.setDmxSender(nullptr);
    m_context.devices.setDmxStateSource({});
}

void DmxPage::follow()
{
    const auto &held = m_context.devices.dmxOutputs();
    const QList<pxs::dmx::Output> now(held.begin(), held.end());
    if (m_setting || now == m_outputs) return;
    m_setting = true;
    m_outputs = now;
    m_panel->setOutputs(m_outputs);
    m_setting = false;
    submit();
}

void DmxPage::selectOutput(quint64 id)
{
    auto *list = m_panel->side()->findChild<QListWidget *>(QStringLiteral("dmxOutputs"));
    for (int i = 0; list && i < m_outputs.size(); ++i)
        if (m_outputs[i].id == id) {
            list->setCurrentRow(i);
            // Said again when it already was the current row: its list tells nothing then
            m_autoSelect = false;
            m_in->clearSelection();
            m_forms->setCurrentIndex(0);
            setView(Sent);
            show_();
        }
}

void DmxPage::setOutputs(const QList<pxs::dmx::Output> &outputs)
{
    m_setting = true;
    m_outputs = outputs;
    m_panel->setOutputs(m_outputs);
    m_context.devices.setDmxOutputs({m_outputs.begin(), m_outputs.end()});
    m_setting = false;
    submit();
}

void DmxPage::setInputs(const QList<DmxInput> &inputs)
{
    if (inputs.size() != 2) return;
    m_inputList = inputs;
    m_inputList[0].sacn = false;
    m_inputList[1].sacn = true;
    m_in->setInputs(m_inputList);
    startInput(0);
    startInput(1);
    emit inputsEdited();
}

// The network card an input asks for: the one with that address, or without one the first that is not the machine itself
QNetworkInterface DmxPage::inputInterface(const QString &address, QString *error) const
{
    QNetworkInterface first, loopback;
    for (const auto &n : QNetworkInterface::allInterfaces()) {
        if (!n.flags().testFlag(QNetworkInterface::IsUp)) continue;
        for (const auto &e : n.addressEntries()) {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            if (!address.isEmpty() && e.ip().toString() == address) return n;
            if (e.ip() == QHostAddress::LocalHost) { if (!loopback.isValid()) loopback = n; }
            else if (!first.isValid()) first = n;
        }
    }
    if (!address.isEmpty()) {
        if (error) *error = tr("%1 is not on this machine").arg(address);
        return {};
    }
    if (first.isValid()) return first;
    if (!loopback.isValid() && error) *error = tr("No network interface");
    return loopback;
}

void DmxPage::startInput(int row)
{
    auto &m = m_monitor[row];
    m.stop();
    m_listening[row] = -1;
    m_error[row].clear();
    const DmxInput &in = m_inputList[row];
    if (!in.enabled) return;
    if (m_context.router.muted(Kind::Dmx)) { m_error[row] = tr("Muted"); return; }
    QString error;
    const auto net = inputInterface(in.interfaceAddress, &error);
    if (!net.isValid() || !m.start(net, &error, row == 0, row == 1)) { m_error[row] = error.isEmpty() ? tr("No network interface") : error; return; }
    m_listening[row] = net.index();
    if (row == 1) joinGroups();
}

void DmxPage::joinGroups()
{
    if (m_listening[1] < 0) return;
    QString error;
    if (!m_monitor[1].listenToUniverses(m_inputList[1].universeSet(), &error)) m_error[1] = error;
    else m_error[1].clear();
}

// A cable plugged in is offered, one unplugged is let go
void DmxPage::checkInterfaces()
{
    for (int i = 0; i < 2; ++i) {
        if (!m_inputList[i].enabled || m_context.router.muted(Kind::Dmx)) continue;
        QString ignored;
        const auto net = inputInterface(m_inputList[i].interfaceAddress, &ignored);
        if ((net.isValid() ? net.index() : -1) != m_listening[i]) startInput(i);
    }
}

void DmxPage::setProtocol(int protocol)
{
    const QSignalBlocker block(m_universe);
    if (m_shownProtocol >= 0) m_universeOf[m_shownProtocol] = m_universe->value(); // each protocol keeps the one looked at
    m_shownProtocol = protocol;
    m_universe->setRange(protocol ? 1 : 0, protocol ? 63999 : 32767);
    m_universe->setValue(m_universeOf[protocol]);
}

// What is looked at follows what is selected: an input, or an output, each of a protocol
int DmxPage::viewProtocol()
{
    if (const int row = m_in->selected(); row >= 0) m_viewProtocol = row;
    else if (const int p = m_panel->selectedProtocol(); p >= 0) m_viewProtocol = p;
    if (m_viewProtocol != m_shownProtocol) setProtocol(m_viewProtocol);
    return m_viewProtocol;
}

DmxPage::Layer DmxPage::merged(int u) const
{
    Layer out;
    for (const auto *layers : {&m_hand, &m_played}) { // the played one over the one set by hand
        const auto it = layers->find(u);
        if (it == layers->end()) continue;
        for (int i = 0; i < 512; ++i)
            if (it->second.held.testBit(i)) {
                out.levels[i] = it->second.levels[i];
                out.held.setBit(i);
            }
    }
    return out;
}

int DmxPage::level(int u, int channel) const
{
    if (channel < 1 || channel > 512) return -1;
    const Layer layer = merged(u);
    return layer.held.testBit(channel - 1) ? int(quint8(layer.levels[channel - 1])) : -1;
}

void DmxPage::play(int u, int channel, int value)
{
    if (channel < 1 || channel > 512) return;
    Layer &layer = m_played[u];
    layer.levels[channel - 1] = char(value);
    layer.held.setBit(channel - 1);
    m_touched = true;
}

void DmxPage::release(int u, int channel)
{
    const auto it = m_played.find(u);
    if (it == m_played.end() || channel < 1 || channel > 512) return;
    it->second.held.clearBit(channel - 1);
    it->second.levels[channel - 1] = 0;
    m_touched = true;
}

void DmxPage::flush()
{
    if (!m_touched) return;
    m_touched = false;
    submit();
}

// The universes onto the outputs: the levels, and the channels that are ours (an sACN source's per-channel priority)
void DmxPage::submit()
{
    if (!m_sender) return; // the host sends its own DMX
    if (m_context.router.muted(Kind::Dmx)) return m_sender->setOutputs({}); // no output at all: they are let go
    pxs::dmx::Universes frame, owned;
    std::set<int> universes;
    for (const auto &[u, layer] : m_hand) universes.insert(u);
    for (const auto &[u, layer] : m_played) universes.insert(u);
    for (const int u : universes) {
        const Layer layer = merged(u);
        if (layer.held.count(true) == 0) continue;
        pxs::core::dmx::Bytes own(512, 0);
        for (int i = 0; i < 512; ++i) own[size_t(i)] = layer.held.testBit(i) ? 1 : 0;
        for (const auto &o : m_outputs) {
            if (!o.wireUniverse(u)) continue; // Art-Net's universe 0 is none of sACN's
            frame[{o.id, u}].assign(layer.levels.cbegin(), layer.levels.cend());
            owned[{o.id, u}] = own;
        }
    }
    m_sender->setOutputs({m_outputs.begin(), m_outputs.end()});
    m_sender->submit(std::move(frame), std::move(owned));
}

int DmxPage::universe() const { return m_universe->value(); }

void DmxPage::setView(View view) { m_view->button(view)->setChecked(true); }

const pxs::dmx::Output *DmxPage::viewedOutput() const
{
    const int selected = m_panel->selectedProtocol() == m_viewProtocol && m_in->selected() < 0 ? 1 : 0;
    if (selected) {
        const auto *list = m_panel->side()->findChild<QListWidget *>(QStringLiteral("dmxOutputs"));
        if (list && list->currentRow() >= 0 && list->currentRow() < m_outputs.size()) return &m_outputs[list->currentRow()];
    }
    for (const auto &o : m_outputs)
        if (o.enabled && int(o.sacn()) == m_viewProtocol) return &o;
    return nullptr;
}

QByteArray DmxPage::sentLevels(const pxs::dmx::Output &output) const
{
    if (!output.enabled || m_context.router.muted(Kind::Dmx)) return {};
    if (!m_sender) return sent ? sent(output.id, universe()) : QByteArray();
    const Layer layer = merged(universe());
    return layer.held.count(true) && output.wireUniverse(universe()) ? layer.levels : QByteArray();
}
QString DmxPage::netKey() const { return QStringLiteral("%1/%2").arg(m_viewProtocol).arg(m_universe->value()); }

void DmxPage::show_()
{
    if (m_inShow) return; // a selection made here shows again by itself
    m_inShow = true;
    struct Done { bool &flag; ~Done() { flag = false; } } done{m_inShow};
    // The universes heard, one line each, of both inputs
    QMap<QString, QList<const pxs::dmx::Stream *>> heardNow;
    for (int p = 0; p < 2; ++p)
        for (const auto &entry : m_monitor[p].streams())
            heardNow[QStringLiteral("%1/%2").arg(int(entry.second.frame.sacn)).arg(entry.second.frame.universe)] << &entry.second;
    const auto isLive = [this](const pxs::dmx::Stream *st) { return monitor(st->frame.sacn).live(*st); };
    const bool anyOn = m_inputList[0].enabled || m_inputList[1].enabled;
    if (m_autoSelect && anyOn) { // a single live universe is the one to look at
        const pxs::dmx::Stream *only = nullptr;
        int n = 0;
        for (const auto &group : heardNow)
            for (const auto *st : group)
                if (isLive(st)) { only = st; ++n; break; }
        if (n == 1) {
            m_autoSelect = false;
            const int protocol = only->frame.sacn ? 1 : 0;
            m_in->select(protocol);
            setProtocol(protocol);
            m_viewProtocol = protocol;
            { const QSignalBlocker b(m_universe); m_universe->setValue(only->frame.universe); }
        }
    }
    const bool sacn = viewProtocol() == 1;
    const DmxInput &input = m_inputList[sacn ? 1 : 0];
    const QString current = netKey();
    int liveUniverses[2] = {0, 0};
    {
        QStringList lines;
        for (auto i = heardNow.cbegin(); i != heardNow.cend(); ++i) {
            int live = 0;
            for (const auto *st : i.value())
                if (isLive(st)) ++live;
            const auto &f = i.value().first()->frame;
            if (live) ++liveUniverses[f.sacn ? 1 : 0];
            lines << tr("%1 · U%2  %3  %4 source(s), %5 live · %6").arg(QString::fromLatin1(f.sacn ? "sACN" : "Art-Net")).arg(f.universe)
                         .arg(QString::fromUtf8(live ? "●" : "○")).arg(i.value().size()).arg(live)
                         .arg(QString::fromLatin1(m_inputList[f.sacn ? 1 : 0].mode == pxs::dmx::MergeMode::LTP ? "LTP" : "HTP"));
        }
        QStringList shown;
        for (int i = 0; i < m_sources->count(); ++i) shown << m_sources->item(i)->text();
        if (lines != shown) { // made again only when it says something else: the scroll and the tooltip stay
            const QSignalBlocker b(m_sources);
            m_sources->clear();
            int row = 0;
            for (auto i = heardNow.cbegin(); i != heardNow.cend(); ++i, ++row) {
                QStringList origins;
                for (const auto *st : i.value())
                    origins << QString::fromStdString(st->ip) + QStringLiteral(" · ") + QString::fromStdString(st->frame.name);
                const auto &f = i.value().first()->frame;
                auto *item = new QListWidgetItem(lines[row], m_sources);
                item->setData(Qt::UserRole, int(f.sacn));
                item->setData(Qt::UserRole + 1, f.universe);
                item->setToolTip(origins.join(QLatin1Char('\n')));
                if (i.key() == current) item->setSelected(true);
            }
        }
    }
    // What each input is doing, under its name
    for (int i = 0; i < 2; ++i) {
        const DmxInput &in = m_inputList[i];
        QString text;
        if (!in.enabled) text = tr("Off");
        else if (!m_error[i].isEmpty()) text = tr("Error: %1").arg(m_error[i]);
        else if (m_listening[i] < 0) text = tr("Not listening");
        else if (!liveUniverses[i]) text = tr("Listening · nothing heard");
        else text = tr("Listening · %n universe(s) live", nullptr, liveUniverses[i]);
        m_in->setState(i, text, in.enabled && m_listening[i] >= 0 && liveUniverses[i], in.enabled && !m_error[i].isEmpty());
    }
    auto &mon = monitor(sacn);
    const auto stats = mon.stats();
    bool live = false;
    const QByteArray received = mon.merged(sacn, m_universe->value(), input.mode, false, &live);
    pxs::dmx::ChannelGrid::State state;
    if (!received.isEmpty()) m_held[current] = received;
    state.received = received.isEmpty() ? m_held.value(current) : received;
    const QByteArray others = mon.merged(sacn, m_universe->value(), input.mode, true);
    state.others = others.size() == 512 ? others : QByteArray();
    const Layer layer = merged(universe());
    state.output = layer.levels;
    state.overridden = layer.held;
    state.following = true;
    const View view = View(m_view->checkedId());
    const pxs::dmx::Output *output = viewedOutput();
    const QByteArray ours = output ? sentLevels(*output) : QByteArray();
    if (view == Sent) {
        state.received = ours;
        state.others.clear();
        state.label = tr("Sent");
        state.empty = tr("Nothing is sent on this universe.");
    } else if (view == Both) {
        // The others as they are now: neither what this application sends back, nor levels held from before
        const QByteArray now = input.enabled && state.others.size() == 512 ? state.others : QByteArray();
        QByteArray highest = ours.size() == 512 ? ours : now;
        if (ours.size() == 512 && now.size() == 512)
            for (int i = 0; i < 512; ++i)
                if (quint8(now[i]) > quint8(highest[i])) highest[i] = now[i];
        state.received = highest;
        state.label = tr("Highest of both");
        state.empty = tr("Nothing is sent or received on this universe.");
    }
    m_grid->setState(state);
    live = live && input.enabled;
    const bool has = state.received.size() == 512;
    QString sending = tr("○ No output");
    if (output) {
        const auto s = m_sender ? m_sender->state(output->id) : m_context.devices.dmxOutputState(output->id);
        using Level = pxs::dmx::Sender::State::Level;
        if (s.level == Level::Error) sending = tr("○ Output error");
        else if (s.level == Level::Ok && ours.size() == 512) sending = tr("● Sending · %1").arg(QString::fromStdString(output->name));
        else if (s.level == Level::Ok) sending = tr("● Sending · nothing on universe %1").arg(universe());
        else sending = tr("○ Not sending");
    }
    const QString hearing = live ? tr("● Live input") : m_held.contains(current) ? tr("○ Stale input") : tr("○ No signal");
    m_signal->setText(view == Sent ? sending : view == Received ? hearing : sending + QStringLiteral("   ") + hearing);
    if (view == Sent) { // the inputs' hints are not about what is sent
        m_diag->setText(output ? QString() : tr("Add a DMX output to send."));
        return;
    }
    QString hint = m_error[sacn ? 1 : 0];
    if (hint.isEmpty() && !input.enabled) hint = tr("This input is off: switch it on to hear the network.");
    else if (hint.isEmpty()) {
        if (sacn && !input.universeSet().contains(m_universe->value())) hint = tr("Universe %1 is not joined: add it to the sACN input.").arg(m_universe->value());
        else if (!stats.datagrams) hint = tr("No UDP packets. For local Art-Net choose 127.0.0.1, and check the sender's destination.");
        else if (!stats.received && stats.otherInterface) hint = tr("Traffic arrived on another interface: choose the sender's adapter.");
        else if (!stats.received) hint = tr("UDP traffic, but no DMX packets.");
        else if (!has) hint = tr("DMX sources heard: click a universe above to look at it.");
    }
    m_diag->setText(tr("UDP %1 · DMX %2 · other interface %3 · unsupported %4 · sequence drops %5 · active channels %6\n%7")
                        .arg(stats.datagrams).arg(stats.received).arg(stats.otherInterface).arg(stats.invalid).arg(stats.reordered).arg(m_grid->activeCount()).arg(hint));
}

} // namespace pxs::devicemanager
