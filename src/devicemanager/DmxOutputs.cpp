#include <pxs/Theme.h>
#include <pxs/devicemanager/DmxOutputs.h>

#include <pxs/devicemanager/Ports.h>
#include <pxs/devicemanager/ProtocolColor.h>
#include <pxs/devicemanager/RowList.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkInterface>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace pxs::devicemanager {

using namespace pxs::dmx;

namespace {

QString protocolName(Protocol p) { return p == Protocol::ArtNet ? QStringLiteral("Art-Net") : QStringLiteral("sACN"); }

std::vector<std::string> parseAddresses(const QString &text)
{
    std::vector<std::string> out;
    for (const QString &ip : text.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) out.push_back(ip.toStdString());
    return out;
}

QString addressText(const Output &o)
{
    QStringList out;
    for (const std::string &ip : o.destinations) out << qs(ip);
    return out.join(QStringLiteral(", "));
}

QString delivery(const Output &o)
{
    if (o.delivery == Delivery::Unicast) return QObject::tr("Unicast");
    return o.protocol == Protocol::ArtNet ? QObject::tr("Broadcast") : QObject::tr("Multicast");
}

} // namespace

DmxOutputs::DmxOutputs(QObject *parent) : QObject(parent)
{
    // The column: what there is, and what to do with it
    m_side = new QWidget;
    auto *column = new QVBoxLayout(m_side);
    column->setContentsMargins(0, 0, 0, 0);
    m_list = new rows::List(tr("No DMX output yet.\nPress + to make one: it stays off until it is set up and switched on."));
    m_list->setObjectName(QStringLiteral("dmxOutputs"));
    m_list->setProperty("protocolColor", protocolColor(Kind::Dmx));
    m_add = new QPushButton(QStringLiteral("+"));
    m_add->setAccessibleName(tr("Add"));
    m_add->setObjectName(QStringLiteral("add"));
    m_remove = new QPushButton(QStringLiteral("−"));
    m_remove->setAccessibleName(tr("Remove"));
    m_remove->setObjectName(QStringLiteral("remove"));
    m_remove->setEnabled(false);
    m_off = new QPushButton(tr("All off"));
    m_off->setObjectName(QStringLiteral("stopDmxOutputs"));
    m_off->setToolTip(tr("Switch every output off: the sACN streams are ended"));
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(m_add);
    buttons->addWidget(m_remove);
    column->addWidget(m_list, 1);
    column->addLayout(buttons);
    column->addWidget(m_off);

    // The settings of the selected output
    m_form = new QWidget;
    auto *outer = new QVBoxLayout(m_form);
    outer->setContentsMargins(0, 0, 0, 0);
    m_none = new QLabel(tr("No output selected."));
    m_none->setEnabled(false);
    m_fields = new QWidget;
    m_layout = new QFormLayout(m_fields);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto spin = [](int low, int high, const char *name, const QString &tip) {
        auto *s = new QSpinBox;
        s->setRange(low, high);
        s->setKeyboardTracking(false);
        s->setObjectName(QString::fromLatin1(name));
        s->setToolTip(tip);
        return s;
    };
    const auto combo = [](const char *name, const QString &tip) {
        auto *c = new QComboBox;
        c->setObjectName(QString::fromLatin1(name));
        c->setToolTip(tip);
        return c;
    };
    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("name"));
    m_protocol = combo("dmxOutputProtocol", tr("Art-Net (UDP 6454) or sACN, E1.31 (UDP 5568)"));
    m_protocol->addItems({QStringLiteral("Art-Net"), QStringLiteral("sACN")});
    m_mode = combo("dmxOutputMode", QString());
    m_interface = combo("dmxOutputInterface", tr("The network card to send from: it picks the network of a broadcast and the group of a multicast"));
    m_addresses = new QLineEdit;
    m_addresses->setObjectName(QStringLiteral("dmxOutputAddresses"));
    m_addresses->setPlaceholderText(QStringLiteral("2.0.0.10, 2.0.0.11"));
    m_addresses->setToolTip(tr("One or more IPv4 addresses, separated by commas"));
    m_port = spin(0, 65535, "dmxOutputPort", tr("The UDP port to send to: the protocol's (Art-Net 6454, sACN 5568) unless a receiver listens elsewhere"));
    m_port->setSpecialValueText(tr("Protocol default"));
    m_rate = spin(1, 44, "dmxOutputRate", tr("Frames per second and universe, whatever the application's own frame rate. Art-Net stops at 44, sACN at 120"));
    m_rate->setSuffix(QStringLiteral(" Hz"));
    m_priority = spin(0, 200, "dmxOutputPriority", tr("sACN priority: a receiver takes the highest of the sources of a universe (100 by default)"));
    m_sourceNameEdit = new QLineEdit;
    m_sourceNameEdit->setObjectName(QStringLiteral("dmxOutputSourceName"));
    m_sourceNameEdit->setToolTip(tr("The name receivers show for this sACN source"));
    m_transmission = combo("dmxOutputTransmission", tr("Partial sends each universe only up to its last used channel: less traffic, for the receivers that take a short frame"));
    m_transmission->addItems({tr("Full (512 channels)"), tr("Partial (used channels)")});
    m_enabled = new QCheckBox(tr("On"));
    m_enabled->setObjectName(QStringLiteral("dmxOutputOn"));
    m_enabled->setToolTip(tr("An output that is off sends nothing, and its sACN streams are ended"));
    m_layout->addRow(QString(), m_enabled);
    m_layout->addRow(tr("Name"), m_name);
    m_layout->addRow(tr("Protocol"), m_protocol);
    m_layout->addRow(tr("Mode"), m_mode);
    m_layout->addRow(tr("Network card"), m_interface);
    m_layout->addRow(tr("Addresses"), m_addresses);
    m_layout->addRow(tr("Port"), m_port);
    m_layout->addRow(tr("Rate"), m_rate);
    m_layout->addRow(tr("Priority"), m_priority);
    m_layout->addRow(tr("Source name"), m_sourceNameEdit);
    m_layout->addRow(tr("Frames"), m_transmission);
    m_problem = new QLabel;
    m_problem->setObjectName(QStringLiteral("dmxOutputProblem"));
    m_problem->setWordWrap(true);
    m_problem->setStyleSheet(pxs::resolve(QStringLiteral("color:@warn;"), pxs::current()));
    m_layout->addRow(m_problem);
    outer->addWidget(m_none);
    outer->addWidget(m_fields);
    outer->addStretch(1);
    m_fields->hide();

    connect(m_add, &QPushButton::clicked, this, [this] {
        commitTyping();
        Output o;
        o.enabled = false; // a new output is off until it is set up and switched on
        o.sourceName = m_sourceName.toStdString();
        quint64 next = m_nextId ? std::max<quint64>(m_nextId(), 1) : 1;
        for (const Output &x : m_outputs) next = std::max(next, quint64(x.id) + 1);
        o.id = next;
        // The first number free, and no protocol in the name: the output can change it
        const auto named = [this](const std::string &name) { return std::any_of(m_outputs.begin(), m_outputs.end(), [&](const Output &x) { return x.name == name; }); };
        for (int n = 1; o.name.empty() || named(o.name); ++n) o.name = "DMX " + std::to_string(n);
        m_outputs.append(o);
        refreshList();
        m_list->setCurrentRow(int(m_outputs.size()) - 1);
        emit outputsChanged(m_outputs, QStringLiteral("New DMX Output"), {});
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        commitTyping();
        const int row = selectedRow();
        if (row < 0) return;
        m_outputs.removeAt(row);
        refreshList();
        if (!m_outputs.isEmpty()) m_list->setCurrentRow(std::min(row, int(m_outputs.size()) - 1));
        refreshForm();
        emit outputsChanged(m_outputs, QStringLiteral("Delete DMX Output"), {});
    });
    connect(m_off, &QPushButton::clicked, this, [this] {
        bool any = false;
        for (Output &o : m_outputs) {
            any |= o.enabled;
            o.enabled = false;
        }
        refreshList();
        refreshForm();
        if (any) emit outputsChanged(m_outputs, QStringLiteral("DMX Outputs Off"), {});
    });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        refreshForm();
        emit selectionChanged(row);
    });
    connect(m_enabled, &QCheckBox::toggled, this, [this](bool on) {
        edit(QStringLiteral("Edit DMX Output"), {}, [on](Output &o) { o.enabled = on; });
    });
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (m_updating) return;
        const QString name = m_name->text().trimmed();
        if (name.isEmpty()) return refreshForm();
        edit(QStringLiteral("Rename DMX Output"), {}, [name](Output &o) { o.name = name.toStdString(); });
    });
    connect(m_protocol, &QComboBox::activated, this, [this](int i) {
        edit(QStringLiteral("Output Protocol"), {}, [i](Output &o) {
            const Protocol p = i == 1 ? Protocol::Sacn : Protocol::ArtNet;
            if (p == o.protocol) return;
            o.protocol = p;
            o.rate = std::min(o.rate, o.maxRate());
        });
    });
    connect(m_mode, &QComboBox::activated, this, [this](int i) {
        edit(QStringLiteral("Output Mode"), {}, [i](Output &o) { o.delivery = i == 1 ? Delivery::Unicast : Delivery::Group; });
    });
    connect(m_interface, &QComboBox::activated, this, [this] {
        const QString ip = m_interface->currentData().toString();
        edit(QStringLiteral("Output Network Card"), {}, [ip](Output &o) { o.interfaceAddress = ip.toStdString(); });
    });
    connect(m_addresses, &QLineEdit::editingFinished, this, [this] {
        if (m_updating) return;
        const auto ips = parseAddresses(m_addresses->text());
        edit(QStringLiteral("Output Addresses"), {}, [ips](Output &o) { o.destinations = ips; });
    });
    connect(m_port, &QSpinBox::valueChanged, this, [this](int v) {
        edit(QStringLiteral("Output Port"), QStringLiteral("port"), [v](Output &o) { o.port = v; });
    });
    connect(m_rate, &QSpinBox::valueChanged, this, [this](int v) {
        edit(QStringLiteral("Output Rate"), QStringLiteral("rate"), [v](Output &o) { o.rate = v; });
    });
    connect(m_priority, &QSpinBox::valueChanged, this, [this](int v) {
        edit(QStringLiteral("Output Priority"), QStringLiteral("priority"), [v](Output &o) { o.priority = v; });
    });
    connect(m_sourceNameEdit, &QLineEdit::editingFinished, this, [this] {
        if (m_updating) return;
        const QString name = m_sourceNameEdit->text().trimmed();
        edit(QStringLiteral("Output Source Name"), {}, [this, name](Output &o) { o.sourceName = (name.isEmpty() ? m_sourceName : name).toStdString(); });
    });
    connect(m_transmission, &QComboBox::activated, this, [this](int i) {
        edit(QStringLiteral("Output Frames"), {}, [i](Output &o) { o.transmission = i == 1 ? Transmission::Partial : Transmission::Full; });
    });

    m_timer = new QTimer(this);
    m_timer->setInterval(400);
    connect(m_timer, &QTimer::timeout, this, [this] {
        if (m_side->isVisible()) refreshStates();
    });
    m_timer->start();
}

// What is being typed is the selected output's: taken before another one is shown in the same fields (a button need not take the keyboard)
void DmxOutputs::commitTyping()
{
    if (QWidget *focus = QApplication::focusWidget(); focus && m_fields->isAncestorOf(focus)) focus->clearFocus();
}

int DmxOutputs::selectedRow() const
{
    const int row = m_list->currentRow();
    return row >= 0 && row < m_outputs.size() ? row : -1;
}

void DmxOutputs::setOutputs(const QList<Output> &outputs)
{
    const int row = selectedRow();
    m_outputs = outputs;
    refreshList();
    if (!m_outputs.isEmpty() && row >= 0) m_list->setCurrentRow(std::clamp(row, 0, int(m_outputs.size()) - 1));
    refreshForm();
}

void DmxOutputs::clearSelection()
{
    const QSignalBlocker block(m_list);
    m_list->setCurrentRow(-1);
    m_list->clearSelection();
    refreshForm();
}

int DmxOutputs::selectedProtocol() const
{
    const int row = selectedRow();
    return row < 0 || row >= m_outputs.size() ? -1 : m_outputs[row].protocol == Protocol::Sacn ? 1 : 0;
}

void DmxOutputs::edit(const QString &what, const QString &field, const std::function<void(Output &)> &change)
{
    if (m_updating) return;
    const int row = selectedRow();
    if (row < 0) return;
    Output changed = m_outputs[row];
    change(changed);
    if (changed == m_outputs[row]) return;
    m_outputs[row] = changed;
    refreshList();
    refreshForm();
    emit outputsChanged(m_outputs, what, field);
}

void DmxOutputs::refreshList()
{
    const int keep = selectedRow();
    const QSignalBlocker block(m_list);
    m_list->clear();
    for (const Output &o : m_outputs) {
        auto *item = new QListWidgetItem(o.name.empty() ? tr("Output %1").arg(o.id) : qs(o.name), m_list);
        item->setData(rows::Id, qulonglong(o.id));
    }
    if (keep >= 0 && keep < m_outputs.size()) m_list->setCurrentRow(keep);
    refreshStates();
}

// What each output is doing: a dot, and under its name its protocol and how it sends
void DmxOutputs::refreshStates()
{
    for (int i = 0; i < m_list->count() && i < m_outputs.size(); ++i) {
        const Output &o = m_outputs[i];
        QString state;
        bool online = false, error = false;
        if (!o.enabled) {
            state = tr("Off");
        } else if (!m_state) {
            state = tr("On");
            online = true;
        } else {
            const OutputState s = m_state(o.id);
            error = s.level == OutputState::Level::Error;
            online = s.level == OutputState::Level::Ok;
            state = error ? tr("Error: %1").arg(qs(s.error))
                          : s.level == OutputState::Level::Off ? tr("Starting")
                          : s.packets ? tr("Sending · %1 packets").arg(s.packets) : tr("Waiting for a frame");
        }
        QListWidgetItem *item = m_list->item(i);
        item->setData(rows::Online, online);
        item->setData(rows::Absent, error); // a problem says so in red italic, as a port that is not here does
        item->setData(rows::Subtitle, QStringLiteral("%1 · %2 · %3").arg(protocolName(o.protocol), delivery(o), state));
        item->setToolTip(state);
    }
    m_list->viewport()->update();
}

void DmxOutputs::refreshForm()
{
    const int row = selectedRow();
    m_remove->setEnabled(row >= 0);
    m_fields->setVisible(row >= 0);
    m_none->setVisible(row < 0);
    if (row < 0) return;
    const Output &o = m_outputs[row];
    const bool same = std::exchange(m_formId, o.id) == o.id; // what is typed stays, but not into another output
    const bool art = o.protocol == Protocol::ArtNet, unicast = o.delivery == Delivery::Unicast;
    m_updating = true;
    const QSignalBlocker b0(m_enabled), b1(m_protocol), b2(m_mode), b3(m_interface), b4(m_port), b5(m_rate), b6(m_priority), b7(m_transmission);
    m_enabled->setChecked(o.enabled);
    if (!same || !m_name->hasFocus()) m_name->setText(qs(o.name));
    m_protocol->setCurrentIndex(art ? 0 : 1);
    m_mode->clear();
    m_mode->addItems({art ? tr("Broadcast") : tr("Multicast"), tr("Unicast")});
    m_mode->setCurrentIndex(unicast ? 1 : 0);
    m_mode->setToolTip(art ? tr("Broadcast: to every node of the card's network; unicast: to the addresses given")
                           : tr("Multicast: each universe to its group (239.255.x.y); unicast: to the addresses given"));
    // This machine's network cards (up, with an IPv4 address), and the one chosen if it is not here
    m_interface->clear();
    m_interface->addItem(tr("Any (the system's choice)"), QString());
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces()) {
        if (!(i.flags() & QNetworkInterface::IsUp)) continue;
        for (const QNetworkAddressEntry &e : i.addressEntries())
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                m_interface->addItem(QStringLiteral("%1 · %2").arg(i.humanReadableName(), e.ip().toString()), e.ip().toString());
    }
    const QString card = qs(o.interfaceAddress);
    int at = m_interface->findData(card);
    if (at < 0) {
        m_interface->addItem(tr("%1 (not on this machine)").arg(card), card);
        at = m_interface->count() - 1;
    }
    m_interface->setCurrentIndex(at);
    if (!same || !m_addresses->hasFocus()) m_addresses->setText(addressText(o));
    m_port->setValue(o.port);
    m_rate->setRange(1, int(o.maxRate()));
    m_rate->setValue(int(std::lround(o.rate)));
    m_priority->setValue(o.priority);
    if (!same || !m_sourceNameEdit->hasFocus()) m_sourceNameEdit->setText(qs(o.sourceName));
    m_transmission->setCurrentIndex(o.transmission == Transmission::Partial ? 1 : 0);
    m_layout->setRowVisible(m_addresses, unicast);
    m_layout->setRowVisible(m_priority, !art);
    m_layout->setRowVisible(m_sourceNameEdit, !art);
    const QString problem = qs(o.validate());
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_updating = false;
}

} // namespace pxs::devicemanager
