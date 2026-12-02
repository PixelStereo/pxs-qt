#include <pxs/DevicesPanel.h>

#include <pxs/Devices.h>
#include <pxs/OutputsPanel.h>
#include <pxs/Midi.h>
#include <pxs/Status.h>
#include <pxs/Theme.h>

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPointF>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace pxs::devices {

namespace core = pxs::core::device;

namespace {

// An edit of the DMX outputs, undone as a whole: the outputs before and after it
class DmxOutputsEdit : public QUndoCommand
{
public:
    DmxOutputsEdit(Devices *devices, std::vector<pxs::dmx::Output> before, std::vector<pxs::dmx::Output> after, const QString &text)
        : QUndoCommand(text), m_d(devices), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    void undo() override { m_d->setDmxOutputs(m_before); }
    void redo() override { m_d->setDmxOutputs(m_after); }

private:
    Devices *m_d;
    std::vector<pxs::dmx::Output> m_before, m_after;
};

// An edit of the devices and the ports made by hand, undone as a whole: what they were before and after it
class DevicesEdit : public QUndoCommand
{
public:
    DevicesEdit(Devices *devices, Devices::State before, Devices::State after, const QString &text)
        : QUndoCommand(text), m_d(devices), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    void undo() override { m_d->restore(m_before); }
    void redo() override { m_d->restore(m_after); } // pushed after the edit is done: nothing to do then

private:
    Devices *m_d;
    Devices::State m_before, m_after;
};

} // namespace


namespace {

enum RowType { HeaderRow = 0, EndpointRow, DeviceRow };
enum Roles { TypeRole = Qt::UserRole, IdRole, TitleRole, SubtitleRole, StateRole, BadgeRole, DirRole };
enum RowState { Online = 0, Offline, Warning };
enum Page { EmptyPage = 0, PortPage, DevicePage, OutputsPage };
constexpr int kNewEndpoint = 0; // a patch menu entry that makes an endpoint: its data is 0

std::string utf8(const QString &s) { return s.toUtf8().toStdString(); }
QString text(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

const char *kindName(Kind kind) { return core::name(kind); }
QString directionName(Direction d) { return d == Direction::In ? QStringLiteral("IN") : QStringLiteral("OUT"); }
QString directionState(Direction d) { return d == Direction::In ? QStringLiteral("in") : QStringLiteral("out"); }

QString messageName(pxs::core::midi::Kind k)
{
    switch (k) {
    case pxs::core::midi::Kind::ControlChange: return QStringLiteral("CC");
    case pxs::core::midi::Kind::Note: return QStringLiteral("Note");
    case pxs::core::midi::Kind::PitchBend: return QStringLiteral("Pitch bend");
    case pxs::core::midi::Kind::ProgramChange: return QStringLiteral("Program");
    }
    return QStringLiteral("CC");
}

pxs::core::midi::Kind messageFrom(const QString &name)
{
    if (name == QLatin1String("Note")) return pxs::core::midi::Kind::Note;
    if (name == QLatin1String("Pitch bend")) return pxs::core::midi::Kind::PitchBend;
    if (name == QLatin1String("Program")) return pxs::core::midi::Kind::ProgramChange;
    return pxs::core::midi::Kind::ControlChange;
}

QFont monospace(const QWidget *w)
{
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSizeF(w->font().pointSizeF());
    return f;
}

QColor dotColor(int state, const QWidget *w)
{
    const Palette p = current();
    if (state == Online) return p.ok;
    if (state == Warning) return p.warn;
    return w->palette().color(QPalette::Mid);
}

// The rail's row: a badge (IN or OUT for a port, the kind for a device), the title, the subtitle, and a dot for the state
class RowDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
    {
        return index.data(TypeRole).toInt() == HeaderRow ? QSize(0, 26) : QSize(0, 52);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QWidget *w = option.widget;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect.adjusted(4, 2, -4, -2);
        if (index.data(TypeRole).toInt() == HeaderRow) {
            QFont f = option.font;
            f.setPointSizeF(f.pointSizeF() * 0.8);
            f.setBold(true);
            painter->setFont(f);
            painter->setPen(option.palette.color(QPalette::PlaceholderText));
            painter->drawText(r.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, index.data(TitleRole).toString().toUpper());
            painter->restore();
            return;
        }
        const bool selected = option.state & QStyle::State_Selected;
        if (selected || (option.state & QStyle::State_MouseOver)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(selected ? option.palette.color(QPalette::Midlight) : option.palette.color(QPalette::AlternateBase));
            painter->drawRoundedRect(r, 8, 8);
        }
        const Palette p = current();
        const bool isPort = index.data(TypeRole).toInt() == EndpointRow;
        QColor tint = option.palette.color(QPalette::PlaceholderText);
        if (isPort) tint = index.data(DirRole).toInt() == int(Direction::In) ? p.in : p.out;
        QFont badgeFont = option.font;
        badgeFont.setBold(true);
        badgeFont.setPointSizeF(option.font.pointSizeF() * 0.8);
        painter->setFont(badgeFont);
        const QString badge = index.data(BadgeRole).toString();
        QColor fill = tint;
        fill.setAlphaF(0.14);
        const int badgeWidth = std::max(44, painter->fontMetrics().horizontalAdvance(badge) + 14);
        const QRect b(r.left() + 8, r.top() + (r.height() - 20) / 2, badgeWidth, 20);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(b, 6, 6);
        painter->setPen(tint);
        painter->drawText(b, Qt::AlignCenter, badge);

        const int textLeft = b.right() + 10;
        QFont title = option.font;
        title.setBold(true);
        painter->setFont(title);
        painter->setPen(option.palette.color(QPalette::Text));
        const QRect titleRect(textLeft, r.top() + 8, r.right() - 26 - textLeft, 18);
        painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, painter->fontMetrics().elidedText(index.data(TitleRole).toString(), Qt::ElideRight, titleRect.width()));
        QFont sub = option.font;
        sub.setPointSizeF(option.font.pointSizeF() * 0.9);
        painter->setFont(sub);
        painter->setPen(option.palette.color(QPalette::PlaceholderText));
        const QRect subRect(textLeft, r.top() + 28, r.right() - 26 - textLeft, 16);
        painter->drawText(subRect, Qt::AlignVCenter | Qt::AlignLeft, painter->fontMetrics().elidedText(index.data(SubtitleRole).toString(), Qt::ElideRight, subRect.width()));

        painter->setPen(Qt::NoPen);
        painter->setBrush(dotColor(index.data(StateRole).toInt(), w));
        painter->drawEllipse(QPointF(r.right() - 12, r.center().y()), 4, 4);
        painter->restore();
    }
};

// A card: a frame with a kicker (its title, small capitals), and its content
QFrame *card(const QString &kicker, QWidget *content, QWidget *headRight = nullptr)
{
    auto *frame = new QFrame;
    setRole(frame, QStringLiteral("card"));
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(14, 12, 14, 14);
    layout->setSpacing(10);
    auto *head = new QHBoxLayout;
    auto *label = new QLabel(kicker.toUpper());
    setRole(label, QStringLiteral("kicker"));
    head->addWidget(label);
    head->addStretch(1);
    if (headRight) head->addWidget(headRight);
    layout->addLayout(head);
    layout->addWidget(content);
    return frame;
}

QTableWidget *table(const QStringList &headers, bool editable)
{
    auto *t = new QTableWidget(0, headers.size());
    setRole(t, QStringLiteral("table"));
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->setShowGrid(false);
    t->setAlternatingRowColors(true);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->setEditTriggers(editable ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed : QAbstractItemView::NoEditTriggers);
    t->setMinimumHeight(0);
    t->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    return t;
}

void setCellText(QTableWidget *t, int row, int column, const QString &value, const QFont *font = nullptr)
{
    auto *item = new QTableWidgetItem(value);
    if (font) item->setFont(*font);
    t->setItem(row, column, item);
}

// A widget in a table cell: centred, with no more height than it needs (a pill is not stretched over the row)
QWidget *cellOf(QWidget *inner)
{
    auto *holder = new QWidget;
    auto *layout = new QHBoxLayout(holder);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->addWidget(inner, 0, Qt::AlignCenter);
    return holder;
}

// The legend under a universe map: a circuit (in its hue), a free channel, an overlap
QLabel *mapLegend(const QWidget *w)
{
    const Palette p = current();
    const QString free = w->palette().color(QPalette::Light).name();
    auto *label = new QLabel(QStringLiteral(
        "<span style='color:%1'>&#9632;</span> Circuit patched &nbsp;&nbsp; "
        "<span style='color:%2'>&#9632;</span> Free &nbsp;&nbsp; "
        "<span style='color:%3'>&#9632;</span> Overlap")
        .arg(QColor::fromHsv(0, 0, 200).name(), free, p.bad.name()));
    label->setTextFormat(Qt::RichText);
    setRole(label, QStringLiteral("kicker"));
    return label;
}

// The universe tabs: one button per universe (or per output's universe), the chosen one checked
void rebuildTabs(QHBoxLayout *row, const std::vector<std::pair<QString, int>> &tabs, int selected, const std::function<void(int)> &pick)
{
    while (QLayoutItem *item = row->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    QWidget *owner = row->parentWidget();
    for (const auto &[label, value] : tabs) {
        auto *button = new QPushButton(label);
        button->setCheckable(true);
        button->setChecked(value == selected);
        setRole(button, QStringLiteral("tab"));
        row->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, owner, [owner, button, tabValue = value, pick] {
            for (auto *other : owner->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly))
                if (other->property("role").toString() == QLatin1String("tab")) other->setChecked(other == button);
            pick(tabValue);
        });
    }
    row->addStretch(1);
}

// The endpoints a device of this kind may be patched on, in a direction: the one table, pxs-core's allowed()
bool fits(Kind kind, const Endpoint &e, Direction direction) { return core::allowed(kind, e.kind, direction); }

// Fills a combo with the endpoints a device may use in a direction; the entries that make a new port go last
void fillEndpointCombo(QComboBox *box, Devices *devices, Kind kind, Direction direction, quint64 current)
{
    box->clear();
    for (const Endpoint *e : devices->endpoints())
        if (fits(kind, *e, direction)) box->addItem(text(e->name), qulonglong(e->id));
    if (current && box->findData(qulonglong(current)) < 0) {
        const Endpoint *held = devices->endpoint(current);
        box->addItem(held ? text(held->name) + QStringLiteral(" (not here)") : QStringLiteral("Missing output"), qulonglong(current));
    }
    if (kind == Kind::Osc) box->addItem(QStringLiteral("New OSC port…"), qulonglong(kNewEndpoint));
    if (kind == Kind::Midi) box->addItem(QStringLiteral("New MIDI port…"), qulonglong(kNewEndpoint));
    const int at = box->findData(qulonglong(current));
    box->setCurrentIndex(at >= 0 ? at : 0);
}

} // namespace

DevicesPanel::DevicesPanel(Devices *devices, const QString &hint, QWidget *parent) : QWidget(parent), m_d(devices), m_hint(hint)
{
    setWindowTitle(QStringLiteral("Device Manager"));
    resize(1040, 640);
    auto *root = new QHBoxLayout(this);
    root->setSpacing(14);

    // The rail: devices or ports
    auto *rail = new QVBoxLayout;
    auto *modes = new QHBoxLayout;
    m_modeDevices = new QPushButton(QStringLiteral("Devices"));
    m_modePorts = new QPushButton(QStringLiteral("Ports"));
    m_modePorts->setObjectName(QStringLiteral("modePorts"));
    for (QPushButton *b : {m_modeDevices, m_modePorts}) {
        b->setCheckable(true);
        setRole(b, QStringLiteral("tab"));
        modes->addWidget(b);
    }
    modes->addStretch(1);
    rail->addLayout(modes);
    m_list = new QListWidget;
    m_list->setItemDelegate(new RowDelegate(m_list));
    m_list->setMinimumWidth(280);
    m_list->setObjectName(QStringLiteral("deviceList"));
    rail->addWidget(m_list, 1);
    auto *buttons = new QHBoxLayout;
    m_add = new QPushButton(QStringLiteral("Add…"));
    m_add->setObjectName(QStringLiteral("addDevice"));
    m_remove = new QPushButton(QStringLiteral("Remove"));
    m_remove->setObjectName(QStringLiteral("removeDevice"));
    buttons->addWidget(m_add);
    buttons->addWidget(m_remove);
    rail->addLayout(buttons);
    if (!m_hint.isEmpty()) {
        auto *caption = new QLabel(m_hint);
        caption->setObjectName(QStringLiteral("caption"));
        caption->setWordWrap(true);
        rail->addWidget(caption);
    }
    root->addLayout(rail);

    // The pages: empty, a port, a device. Each scrolls, so that a narrow inspector still shows all of it
    m_pages = new QStackedWidget;
    m_inspector = m_pages;
    m_pages->addWidget(new QLabel(QStringLiteral("Choose a device or a port.")));
    static_cast<QLabel *>(m_pages->widget(EmptyPage))->setAlignment(Qt::AlignCenter);

    // ---- a port
    auto *portPage = new QWidget;
    auto *pv = new QVBoxLayout(portPage);
    m_portLayout = pv;
    pv->setSpacing(12);
    m_portKinds = new QLabel;
    setRole(m_portKinds, QStringLiteral("kicker"));
    pv->addWidget(m_portKinds);
    auto *portHead = new QHBoxLayout;
    m_portTitle = new QLabel;
    setRole(m_portTitle, QStringLiteral("title"));
    portHead->addWidget(m_portTitle);
    portHead->addStretch(1);
    m_portState = pill(QString());
    portHead->addWidget(m_portState);
    pv->addLayout(portHead);
    m_portChips = new QHBoxLayout;
    m_portChips->addStretch(1);
    pv->addLayout(m_portChips);
    m_portNote = new QLabel;
    setRole(m_portNote, QStringLiteral("notice"));
    m_portNote->setWordWrap(true);
    pv->addWidget(m_portNote);

    m_portSettings = new QWidget;
    auto *form = new QFormLayout(m_portSettings);
    m_portName = new QLineEdit;
    m_portHost = new QLineEdit;
    m_portPort = new QSpinBox;
    m_portPort->setRange(0, 65535);
    m_portMidi = new QComboBox;
    m_portMidi->setEditable(true);
    m_portAudio = new QComboBox;
    form->addRow(QStringLiteral("Name"), m_portName);
    form->addRow(QStringLiteral("Host"), m_portHost);
    form->addRow(QStringLiteral("Port"), m_portPort);
    form->addRow(QStringLiteral("MIDI port"), m_portMidi);
    form->addRow(QStringLiteral("Audio device"), m_portAudio);
    auto *portApplyRow = new QHBoxLayout;
    m_portProblem = new QLabel;
    setRole(m_portProblem, QStringLiteral("notice"), QStringLiteral("bad"));
    m_portProblem->hide();
    portApplyRow->addWidget(m_portProblem, 1);
    m_portApply = new QPushButton(QStringLiteral("Apply"));
    m_portApply->setObjectName(QStringLiteral("applyEndpoint"));
    portApplyRow->addWidget(m_portApply);
    auto *portSettingsBody = new QWidget;
    auto *psv = new QVBoxLayout(portSettingsBody);
    psv->addWidget(m_portSettings);
    psv->addLayout(portApplyRow);
    m_portSettingsCard = card(QStringLiteral("Settings"), portSettingsBody);
    pv->addWidget(m_portSettingsCard);

    // The DMX output: its channels per universe, with the fixtures patched there
    m_portDmx = new QWidget;
    auto *dv = new QVBoxLayout(m_portDmx);
    dv->setContentsMargins(0, 0, 0, 0);
    m_portTabs = new QHBoxLayout;
    auto *tabsHolder = new QWidget;
    tabsHolder->setLayout(m_portTabs);
    dv->addWidget(tabsHolder);
    auto *portHeadRow = new QHBoxLayout;
    m_portCount = new QLabel;
    setRole(m_portCount, QStringLiteral("kicker"));
    portHeadRow->addStretch(1);
    portHeadRow->addWidget(m_portCount);
    dv->addLayout(portHeadRow);
    m_portMap = new pxs::UniverseMap;
    m_portMap->setMinimumHeight(120);
    dv->addWidget(m_portMap);
    dv->addWidget(mapLegend(this));
    m_portChannelsCard = card(QStringLiteral("Channels"), m_portDmx);
    pv->addWidget(m_portChannelsCard);

    // The DMX outputs themselves: the list of outputs, and the settings of the selected one (the card, the address, the rate…)
    m_dmxEditor = new pxs::dmx::OutputsPanel;
    m_dmxEditor->setDefaultSourceName(QApplication::applicationName().isEmpty() ? QStringLiteral("pxs") : QApplication::applicationName());
    m_dmxEditor->setStateSource([this](quint64 id) { return m_d->dmxOutputState(id); });
    connect(m_dmxEditor, &pxs::dmx::OutputsPanel::outputsChanged, this,
            [this](const QList<pxs::dmx::Output> &outputs, const QString &what, const QString &) {
                std::vector<pxs::dmx::Output> after(outputs.begin(), outputs.end());
                if (after == m_d->dmxOutputs()) return;
                if (m_undo) m_undo->push(new DmxOutputsEdit(m_d, m_d->dmxOutputs(), after, what));
                else m_d->setDmxOutputs(after);
            });
    m_dmxEditorCard = card(QStringLiteral("DMX outputs"), m_dmxEditor);
    pv->addWidget(m_dmxEditorCard);

    m_portTable = table({QStringLiteral("Device"), QStringLiteral("Patch"), QStringLiteral("Universe"), QStringLiteral("Start"),
                         QStringLiteral("Channels"), QStringLiteral("State")},
                        false);
    m_portTable->setObjectName(QStringLiteral("portDevices"));
    auto *patchedBody = new QWidget;
    auto *patchedLayout = new QVBoxLayout(patchedBody);
    patchedLayout->setContentsMargins(0, 0, 0, 0);
    patchedLayout->addWidget(m_portTable);
    m_unpatchPort = new QPushButton(QStringLiteral("Unpatch"));
    m_unpatchPort->setObjectName(QStringLiteral("unpatchPort"));
    m_unpatchPort->setToolTip(QStringLiteral("The selected device is no longer patched on this port, in that direction"));
    patchedLayout->addWidget(m_unpatchPort, 0, Qt::AlignLeft);
    pv->addWidget(card(QStringLiteral("Patched devices"), patchedBody));
    pv->addStretch(1);
    auto *portScroll = new QScrollArea;
    portScroll->setWidgetResizable(true);
    portScroll->setFrameShape(QFrame::NoFrame);
    portScroll->setWidget(portPage);
    m_pages->addWidget(portScroll);

    // ---- a device
    auto *devicePage = new QWidget;
    auto *dl = new QVBoxLayout(devicePage);
    dl->setSpacing(12);
    auto *deviceHead = new QHBoxLayout;
    auto *titles = new QVBoxLayout;
    m_deviceKinds = new QLabel;
    setRole(m_deviceKinds, QStringLiteral("kicker"));
    titles->addWidget(m_deviceKinds);
    m_deviceTitle = new QLabel;
    setRole(m_deviceTitle, QStringLiteral("title"));
    titles->addWidget(m_deviceTitle);
    deviceHead->addLayout(titles, 1);
    m_deviceState = pill(QString());
    deviceHead->addWidget(m_deviceState, 0, Qt::AlignTop);
    m_deviceRemove = new QPushButton(QStringLiteral("Remove"));
    m_deviceRemove->setObjectName(QStringLiteral("removeDeviceHead"));
    deviceHead->addWidget(m_deviceRemove, 0, Qt::AlignTop);
    dl->addLayout(deviceHead);
    m_deviceChips = new QHBoxLayout;
    m_deviceChips->addStretch(1);
    dl->addLayout(m_deviceChips);
    m_deviceNote = new QLabel;
    setRole(m_deviceNote, QStringLiteral("notice"));
    m_deviceNote->setWordWrap(true);
    dl->addWidget(m_deviceNote);
    m_deviceProblem = new QLabel;
    setRole(m_deviceProblem, QStringLiteral("notice"), QStringLiteral("bad"));
    m_deviceProblem->setWordWrap(true);
    m_deviceProblem->hide();
    dl->addWidget(m_deviceProblem);

    auto *nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel(QStringLiteral("Name")));
    m_deviceName = new QLineEdit;
    nameRow->addWidget(m_deviceName, 1);
    dl->addLayout(nameRow);

    // Parameters
    auto *paramsBody = new QWidget;
    auto *pb = new QVBoxLayout(paramsBody);
    pb->setContentsMargins(0, 0, 0, 0);
    m_addresses = table({}, true);
    m_addresses->setObjectName(QStringLiteral("deviceAddresses"));
    pb->addWidget(m_addresses);
    auto *paramButtons = new QHBoxLayout;
    m_addAddress = new QPushButton(QStringLiteral("Add parameter"));
    m_removeAddress = new QPushButton(QStringLiteral("Remove parameter"));
    paramButtons->addWidget(m_addAddress);
    paramButtons->addWidget(m_removeAddress);
    paramButtons->addStretch(1);
    pb->addLayout(paramButtons);
    m_parametersCard = card(QStringLiteral("Parameters"), paramsBody);
    dl->addWidget(m_parametersCard);

    // Inputs and outputs: each a patch, on a port of its direction
    auto *inputsBody = new QWidget;
    auto *ib = new QVBoxLayout(inputsBody);
    ib->setContentsMargins(0, 0, 0, 0);
    m_inputs = table({QStringLiteral("Input"), QStringLiteral("State")}, true);
    m_inputs->setObjectName(QStringLiteral("deviceInputs"));
    ib->addWidget(m_inputs);
    m_addInput = new QPushButton(QStringLiteral("Add input"));
    m_addInput->setObjectName(QStringLiteral("addInput"));
    m_unpatchInput = new QPushButton(QStringLiteral("Unpatch"));
    m_unpatchInput->setObjectName(QStringLiteral("unpatchInput"));
    m_unpatchInput->setToolTip(QStringLiteral("The selected input: the device is no longer patched on that port"));
    auto *inputButtons = new QHBoxLayout;
    inputButtons->addWidget(m_addInput);
    inputButtons->addWidget(m_unpatchInput);
    inputButtons->addStretch(1);
    ib->addLayout(inputButtons);
    m_inputsCard = card(QStringLiteral("Inputs"), inputsBody);
    dl->addWidget(m_inputsCard);

    auto *outputsBody = new QWidget;
    auto *ob = new QVBoxLayout(outputsBody);
    ob->setContentsMargins(0, 0, 0, 0);
    m_patches = table({QStringLiteral("Output"), QStringLiteral("State")}, true);
    m_patches->setObjectName(QStringLiteral("devicePatches"));
    ob->addWidget(m_patches);
    m_addPatch = new QPushButton(QStringLiteral("Add output"));
    m_addPatch->setObjectName(QStringLiteral("addPatch"));
    m_unpatchOutput = new QPushButton(QStringLiteral("Unpatch"));
    m_unpatchOutput->setObjectName(QStringLiteral("unpatchOutput"));
    m_unpatchOutput->setToolTip(QStringLiteral("The selected output: the device is no longer patched on that port"));
    auto *outputButtons = new QHBoxLayout;
    outputButtons->addWidget(m_addPatch);
    outputButtons->addWidget(m_unpatchOutput);
    outputButtons->addStretch(1);
    ob->addLayout(outputButtons);
    dl->addWidget(card(QStringLiteral("Outputs"), outputsBody));

    // The universe the outputs send the fixture in
    m_deviceUniverse = new QWidget;
    auto *uv = new QVBoxLayout(m_deviceUniverse);
    uv->setContentsMargins(0, 0, 0, 0);
    m_deviceTabs = new QHBoxLayout;
    auto *deviceTabsHolder = new QWidget;
    deviceTabsHolder->setLayout(m_deviceTabs);
    uv->addWidget(deviceTabsHolder);
    auto *deviceHeadRow = new QHBoxLayout;
    m_deviceCount = new QLabel;
    setRole(m_deviceCount, QStringLiteral("kicker"));
    deviceHeadRow->addStretch(1);
    deviceHeadRow->addWidget(m_deviceCount);
    uv->addLayout(deviceHeadRow);
    m_deviceMap = new pxs::UniverseMap;
    m_deviceMap->setMinimumHeight(120);
    uv->addWidget(m_deviceMap);
    uv->addWidget(mapLegend(this));
    dl->addWidget(card(QStringLiteral("Universe"), m_deviceUniverse));

    auto *deviceApplyRow = new QHBoxLayout;
    deviceApplyRow->addStretch(1);
    m_deviceApply = new QPushButton(QStringLiteral("Apply"));
    m_deviceApply->setObjectName(QStringLiteral("applyDevice"));
    deviceApplyRow->addWidget(m_deviceApply);
    dl->addLayout(deviceApplyRow);
    dl->addStretch(1);
    auto *deviceScroll = new QScrollArea;
    deviceScroll->setWidgetResizable(true);
    deviceScroll->setFrameShape(QFrame::NoFrame);
    deviceScroll->setWidget(devicePage);
    m_pages->addWidget(deviceScroll);
    // The DMX outputs, as the Ports: the page shown in the Ports when no port is selected (the card moves onto a DMX port's page)
    auto *outputsPage = new QWidget;
    m_outputsLayout = new QVBoxLayout(outputsPage);
    m_outputsLayout->setContentsMargins(16, 16, 16, 16);
    m_pages->addWidget(outputsPage);
    root->addWidget(m_pages, 1);

    // The menu of Add…
    auto *menu = new QMenu(this);
    menu->addAction(QStringLiteral("New device: OSC"), this, [this] { addDevice(int(Kind::Osc)); });
    menu->addAction(QStringLiteral("New device: MIDI"), this, [this] { addDevice(int(Kind::Midi)); });
    menu->addAction(QStringLiteral("New device: DMX fixture"), this, [this] { addDevice(int(Kind::Dmx)); });
    menu->addAction(QStringLiteral("New device: Timecode"), this, [this] { addDevice(int(Kind::Timecode)); });
    menu->addAction(QStringLiteral("New OSCQuery server…"), this, [this] { addOscQuery(); });
    menu->addSeparator();
    menu->addAction(QStringLiteral("New OSC port"), this, [this] { addPort(int(Kind::Osc)); });
    menu->addAction(QStringLiteral("New MIDI port"), this, [this] { addPort(int(Kind::Midi)); });
    menu->addAction(QStringLiteral("New audio device"), this, [this] { addPort(int(Kind::Audio)); });
    menu->addAction(QStringLiteral("New DMX output"), this, [this] { addDmxOutput(); });
    m_add->setMenu(menu);

    connect(m_modeDevices, &QPushButton::clicked, this, [this] { setMode(false); });
    connect(m_modePorts, &QPushButton::clicked, this, [this] { setMode(true); });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        if (m_filling) return;
        const int type = item ? item->data(TypeRole).toInt() : HeaderRow;
        m_selected = type == HeaderRow || !item ? 0 : item->data(IdRole).toULongLong();
        m_mapOutput = 0;
        showSelected();
        if (m_selected) emit deviceSelected(m_selected);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(m_deviceRemove, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(m_portApply, &QPushButton::clicked, this, [this] { applyPort(); });
    connect(m_deviceApply, &QPushButton::clicked, this, [this] { applyDevice(); });
    connect(m_addAddress, &QPushButton::clicked, this, [this] { addAddressRow({}); });
    connect(m_removeAddress, &QPushButton::clicked, this, [this] {
        if (m_addresses->currentRow() >= 0) m_addresses->removeRow(m_addresses->currentRow());
    });
    connect(m_addInput, &QPushButton::clicked, this, [this] {
        const Device *d = m_d->find(m_selected);
        if (d) addPatchRow(m_inputs, 0, 1, 1, 1, int(Direction::In));
    });
    connect(m_addPatch, &QPushButton::clicked, this, [this] {
        const Device *d = m_d->find(m_selected);
        if (d) addPatchRow(m_patches, 0, 1, 1, 1, int(Direction::Out));
    });
    connect(m_unpatchInput, &QPushButton::clicked, this, [this] { unpatchRow(m_inputs, int(Direction::In)); });
    connect(m_unpatchOutput, &QPushButton::clicked, this, [this] { unpatchRow(m_patches, int(Direction::Out)); });
    connect(m_unpatchPort, &QPushButton::clicked, this, [this] { unpatchFromPort(); });
    connect(m_d, &Devices::changed, this, [this] { refresh(); });
    connect(m_d, &Devices::dmxChanged, this, [this] { if (m_selected || m_ports) showSelected(); });

    setMode(false);
}

QWidget *DevicesPanel::inspector() const { return m_inspector; }

void DevicesPanel::setCompactList()
{
    m_list->setMinimumWidth(240);
}

void DevicesPanel::setUndoStack(QUndoStack *stack) { m_undo = stack; }

void DevicesPanel::setMode(bool ports)
{
    m_ports = ports;
    {
        QSignalBlocker a(m_modeDevices), b(m_modePorts);
        m_modeDevices->setChecked(!ports);
        m_modePorts->setChecked(ports);
    }
    refresh();
}

void DevicesPanel::select(quint64 id)
{
    if (m_d->endpoint(id) && !m_ports) setMode(true);
    else if (!m_d->endpoint(id) && m_ports) setMode(false);
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(IdRole).toULongLong() == id && m_list->item(i)->data(TypeRole).toInt() != HeaderRow) {
            m_list->setCurrentRow(i);
            return;
        }
}

void DevicesPanel::refresh()
{
    const quint64 keep = m_selected;
    QSignalBlocker block(m_list);
    m_filling = true;
    m_list->clear();
    auto header = [this](const QString &title) {
        auto *item = new QListWidgetItem(title);
        item->setData(TypeRole, HeaderRow);
        item->setData(TitleRole, title);
        item->setFlags(Qt::NoItemFlags);
        m_list->addItem(item);
    };
    if (!m_ports) {
        const auto devices = m_d->all();
        header(QStringLiteral("Devices · %1").arg(devices.size()));
        for (const Device *d : devices) {
            auto *item = new QListWidgetItem;
            item->setData(TypeRole, DeviceRow);
            item->setData(IdRole, qulonglong(d->id));
            item->setData(TitleRole, text(d->name));
            item->setData(BadgeRole, QString::fromLatin1(kindName(d->kind)).toUpper());
            int in = 0, out = 0;
            for (const core::Patch &p : d->patches) (p.direction == Direction::In ? in : out) += 1;
            item->setData(SubtitleRole, d->patches.empty() ? QStringLiteral("not patched")
                                                           : QStringLiteral("%1 in · %2 out").arg(in).arg(out));
            item->setData(StateRole, m_d->online(d->id) ? Online : Offline);
            m_list->addItem(item);
        }
    } else {
        // The ports by kind, and the timecodes (devices: they are read or written on a port). A port's line says what is patched IN and OUT
        const auto devices = m_d->all();
        auto patched = [&devices](quint64 id, Direction direction) {
            std::size_t n = 0;
            for (const Device *d : devices)
                for (const core::Patch &p : d->patches) n += p.endpoint == id && p.direction == direction;
            return n;
        };
        auto portRow = [this, &patched](const Endpoint *e) {
            auto *item = new QListWidgetItem;
            item->setData(TypeRole, EndpointRow);
            item->setData(IdRole, qulonglong(e->id));
            item->setData(TitleRole, text(e->name));
            item->setData(BadgeRole, QString::fromLatin1(kindName(e->kind)).toUpper());
            item->setData(DirRole, int(Direction::Out));
            QString detail;
            if (e->kind == Kind::Osc || e->kind == Kind::OscQuery) detail = QStringLiteral("%1:%2").arg(text(e->host)).arg(e->port);
            else if (e->kind == Kind::Midi) detail = e->midiPort.empty() ? QStringLiteral("first port") : text(e->midiPort);
            else if (e->kind == Kind::Audio) detail = text(e->audioDevice);
            else detail = QStringLiteral("universes");
            item->setData(SubtitleRole, QStringLiteral("%1 · IN %2 · OUT %3").arg(detail).arg(patched(e->id, Direction::In)).arg(patched(e->id, Direction::Out)));
            item->setData(StateRole, m_d->endpointOnline(e->id) ? Online : Offline);
            return item;
        };
        const std::pair<const char *, std::vector<Kind>> groups[] = {
            {"OSC", {Kind::Osc, Kind::OscQuery}}, {"MIDI", {Kind::Midi}}, {"DMX", {Kind::Dmx}}, {"Audio", {Kind::Audio}}};
        for (const auto &[title, kinds] : groups) {
            std::vector<const Endpoint *> list;
            for (const Endpoint *e : m_d->endpoints())
                if (std::find(kinds.begin(), kinds.end(), e->kind) != kinds.end()) list.push_back(e);
            header(QStringLiteral("%1 · %2").arg(QLatin1String(title)).arg(list.size()));
            for (const Endpoint *e : list) m_list->addItem(portRow(e));
        }
        std::vector<const Device *> timecodes;
        for (const Device *d : devices)
            if (d->kind == Kind::Timecode) timecodes.push_back(d);
        header(QStringLiteral("Timecode · %1").arg(timecodes.size()));
        for (const Device *d : timecodes) {
            auto *item = new QListWidgetItem;
            item->setData(TypeRole, DeviceRow);
            item->setData(IdRole, qulonglong(d->id));
            item->setData(TitleRole, text(d->name));
            item->setData(BadgeRole, QStringLiteral("TC"));
            item->setData(SubtitleRole, QStringLiteral("%1 patches").arg(d->patches.size()));
            item->setData(StateRole, m_d->online(d->id) ? Online : Offline);
            m_list->addItem(item);
        }
    }
    m_filling = false;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(TypeRole).toInt() != HeaderRow && m_list->item(i)->data(IdRole).toULongLong() == keep) {
            m_list->setCurrentRow(i);
            break;
        }
    showSelected();
}

void DevicesPanel::showSelected()
{
    const bool made = m_selected && ((m_d->endpoint(m_selected) && m_d->endpoint(m_selected)->manual) || (m_d->find(m_selected) && m_d->find(m_selected)->manual));
    m_remove->setEnabled(made);
    m_deviceRemove->setVisible(m_d->find(m_selected) && m_d->find(m_selected)->manual);
    if (!m_selected) {
        if (m_ports) return showOutputs();
        m_pages->setCurrentIndex(EmptyPage);
        return;
    }
    if (m_d->endpoint(m_selected)) return showPort(m_selected);
    if (m_d->find(m_selected)) return showDevice(m_selected);
    m_selected = 0;
    m_pages->setCurrentIndex(EmptyPage);
}

// ---- a port

void DevicesPanel::showPort(quint64 id)
{
    const Endpoint *e = m_d->endpoint(id);
    if (!e) return;
    m_pages->setCurrentIndex(PortPage);
    m_portKinds->setText(QStringLiteral("%1 port").arg(kindName(e->kind)).toUpper());
    m_portTitle->setText(text(e->name));
    const bool online = m_d->endpointOnline(id);
    setPillState(m_portState, online ? QStringLiteral("ok") : QStringLiteral("bad"));
    m_portState->setText(m_d->endpointStatus(id));

    // The settings, as chips
    while (QLayoutItem *item = m_portChips->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (e->kind == Kind::Osc || e->kind == Kind::OscQuery) {
        m_portChips->addWidget(chip(QStringLiteral("Host"), text(e->host)));
        m_portChips->addWidget(chip(QStringLiteral("Port"), QString::number(e->port)));
    } else if (e->kind == Kind::Midi) {
        m_portChips->addWidget(chip(QStringLiteral("Port"), e->midiPort.empty() ? QStringLiteral("first available") : text(e->midiPort)));
    } else if (e->kind == Kind::Audio) {
        m_portChips->addWidget(chip(QStringLiteral("Device"), e->audioDevice.empty() ? QStringLiteral("none") : text(e->audioDevice)));
    } else {
        for (const pxs::dmx::Output &o : m_d->dmxOutputs())
            if (o.id == Devices::outputOf(id)) {
                m_portChips->addWidget(chip(QStringLiteral("Protocol"), o.protocol == pxs::dmx::Protocol::ArtNet ? QStringLiteral("Art-Net") : QStringLiteral("sACN")));
                m_portChips->addWidget(chip(QStringLiteral("Mode"), o.delivery == pxs::dmx::Delivery::Unicast ? QStringLiteral("unicast") : QStringLiteral("group")));
                m_portChips->addWidget(chip(QStringLiteral("Rate"), QStringLiteral("%1 Hz").arg(int(o.rate))));
                m_portChips->addWidget(chip(QStringLiteral("Port"), QString::number(o.effectivePort())));
                break;
            }
    }
    m_portChips->addStretch(1);

    const bool made = e->manual;
    const bool osc = e->kind == Kind::Osc || e->kind == Kind::OscQuery;
    const bool midi = e->kind == Kind::Midi;
    const bool audio = e->kind == Kind::Audio;
    if (e->kind == Kind::OscQuery && !made) {
        m_portNote->setText(QStringLiteral("Found on the network: read only."));
        m_portNote->show();
    } else {
        m_portNote->hide();
    }
    m_portSettingsCard->setVisible(made && (osc || midi || audio));
    m_portProblem->hide();
    if (osc || midi || audio) {
        m_portName->setText(text(e->name));
        m_portHost->setText(text(e->host));
        m_portHost->setVisible(osc);
        m_portPort->setValue(e->port);
        m_portPort->setVisible(osc);
        QSignalBlocker b(m_portMidi);
        m_portMidi->setVisible(midi);
        if (midi) {
            m_portMidi->clear();
            m_portMidi->addItem(QString(), QString());
            for (const QString &port : pxs::midi::outputNames()) m_portMidi->addItem(port, port);
            // The application's own ports, In and Out, named after this port (not a port of the machine)
            if (pxs::midi::virtualPorts() || e->isVirtual())
                m_portMidi->addItem(QStringLiteral("Virtual ports (\u201c%1 In\u201d, \u201c%1 Out\u201d)").arg(text(e->name)),
                                    QString::fromLatin1(pxs::core::device::kVirtualMidiPort));
            if (!e->midiPort.empty() && m_portMidi->findData(text(e->midiPort)) < 0) m_portMidi->addItem(text(e->midiPort), text(e->midiPort));
            m_portMidi->setCurrentIndex(m_portMidi->findData(text(e->midiPort)));
        }
        m_portAudio->setVisible(audio);
        m_portHost->setVisible(osc);
        if (audio) {
            QSignalBlocker a(m_portAudio);
            m_portAudio->clear();
            m_portAudio->addItem(QStringLiteral("System default"), QStringLiteral("@default"));
            for (const QString &name : m_d->audioDeviceNames(false)) m_portAudio->addItem(name, name);
            const int at = m_portAudio->findData(text(e->audioDevice));
            if (at < 0 && !e->audioDevice.empty()) m_portAudio->addItem(text(e->audioDevice) + QStringLiteral(" (not here)"), text(e->audioDevice));
            m_portAudio->setCurrentIndex(std::max(0, m_portAudio->findData(text(e->audioDevice))));
        }
    }

    // The channels of a DMX output, and the devices patched on it
    const bool dmx = e->kind == Kind::Dmx;
    m_portChannelsCard->setVisible(dmx);
    if (dmx) m_portLayout->addWidget(m_dmxEditorCard); // onto the port's page
    m_dmxEditorCard->setVisible(dmx);
    if (dmx) {
        const auto &outputs = m_d->dmxOutputs();
        QSignalBlocker b(m_dmxEditor);
        m_dmxEditor->setOutputs(QList<pxs::dmx::Output>(outputs.begin(), outputs.end()));
        fillPortMap(id);
    }

    const std::vector<std::string> none;
    m_portTable->setRowCount(0);
    int row = 0;
    for (const Device *d : m_d->all()) {
        for (std::size_t index = 0; index < d->patches.size(); ++index) {
            const core::Patch &p = d->patches[index];
            if (p.endpoint != id) continue;
            const bool dmxRow = d->kind == Kind::Dmx;
            m_portTable->insertRow(row);
            setCellText(m_portTable, row, 0, text(d->name));
            m_portTable->item(row, 0)->setData(Qt::UserRole, qulonglong(d->id)); // what Unpatch takes away
            m_portTable->item(row, 0)->setData(Qt::UserRole + 1, qulonglong(index));
            m_portTable->setCellWidget(row, 1, cellOf(pill(directionName(p.direction), directionState(p.direction))));
            int width = 0;
            for (const Address &a : d->addresses) width = std::max(width, a.channel + (a.fine ? 1 : 0));
            setCellText(m_portTable, row, 2, dmxRow ? QString::number(p.universe) : QStringLiteral("—"));
            setCellText(m_portTable, row, 3, dmxRow ? QString::number(p.start) : d->kind == Kind::Timecode ? QStringLiteral("ch %1").arg(p.channel) : QStringLiteral("—"));
            setCellText(m_portTable, row, 4, dmxRow ? QStringLiteral("%1–%2").arg(p.start).arg(p.start + std::max(1, width) - 1) : QStringLiteral("—"));
            const bool up = m_d->online(d->id);
            m_portTable->setCellWidget(row, 5, cellOf(pill(up ? QStringLiteral("online") : QStringLiteral("offline"), up ? QStringLiteral("ok") : QString())));
            ++row;
        }
    }
}

void DevicesPanel::fillPortMap(quint64 port)
{
    // The universes that devices send to this output, and the channels of the one shown
    std::set<int> universes;
    for (const Device *d : m_d->all())
        for (const core::Patch &p : d->patches)
            if (p.endpoint == port && d->kind == Kind::Dmx) universes.insert(p.universe);
    if (universes.empty()) universes.insert(1);
    if (!universes.count(m_universe)) m_universe = *universes.begin();
    std::vector<std::pair<QString, int>> tabs;
    for (const int u : universes) tabs.emplace_back(QStringLiteral("%1").arg(u), u);
    rebuildTabs(m_portTabs, tabs, m_universe, [this, port](int universe) {
        m_universe = universe;
        fillPortMap(port);
    });

    std::vector<int> owners(512, -1);
    std::vector<bool> clashes(512, false);
    int group = 0;
    for (const Device *d : m_d->all()) {
        if (d->kind != Kind::Dmx) continue;
        bool here = false;
        for (const core::Patch &p : d->patches) {
            if (p.endpoint != port || p.universe != m_universe) continue;
            here = true;
            for (const Address &a : d->addresses) {
                const auto [first, width] = core::dmxChannels(*d, p, a);
                for (int c = first; c && c < first + width && c <= 512; ++c) {
                    if (owners[std::size_t(c - 1)] >= 0) clashes[std::size_t(c - 1)] = true;
                    owners[std::size_t(c - 1)] = group;
                }
            }
        }
        if (here) ++group;
    }
    m_portMap->setChannels(owners, clashes);
    m_portMap->setHighlight(-1);
    int used = 0;
    for (const int o : owners) used += o >= 0 ? 1 : 0;
    m_portCount->setText(QStringLiteral("%1 / 512 channels used · universe %2").arg(used).arg(m_universe));
}

void DevicesPanel::applyPort()
{
    const Endpoint *held = m_d->endpoint(m_selected);
    if (!held || !held->manual) return;
    Endpoint e = *held;
    QString name = m_portName->text().trimmed();
    if (name.isEmpty()) name = text(held->name);
    e.name = utf8(name);
    e.host = utf8(m_portHost->text().trimmed());
    e.port = std::uint16_t(m_portPort->value());
    // A port chosen in the list is its data (the virtual ports: kVirtualMidiPort); one typed is its name
    const int chosen = m_portMidi->currentIndex();
    const bool listed = chosen >= 0 && m_portMidi->itemText(chosen) == m_portMidi->currentText();
    e.midiPort = utf8(listed ? m_portMidi->itemData(chosen).toString() : m_portMidi->currentText().trimmed());
    if (e.kind == Kind::Audio) e.audioDevice = utf8(m_portAudio->currentData().toString());
    const std::string problem = e.validate();
    if (!problem.empty()) {
        m_portProblem->setText(text(problem));
        m_portProblem->show();
        return;
    }
    m_portProblem->hide();
    edit(QStringLiteral("Edit Port"), [&] { m_d->setEndpoint(e); });
}

// ---- a device

void DevicesPanel::showDevice(quint64 id)
{
    const Device *d = m_d->find(id);
    if (!d) return;
    m_pages->setCurrentIndex(DevicePage);
    const bool editable = d->manual && d->kind != Kind::OscQuery;
    m_deviceKinds->setText(QStringLiteral("%1 device").arg(kindName(d->kind)).toUpper());
    m_deviceTitle->setText(text(d->name));
    const bool up = m_d->online(id);
    const QString status = m_d->status(id);
    const bool timecode = d->kind == Kind::Timecode;
    setPillState(m_deviceState, up ? QStringLiteral("ok") : QStringLiteral("bad"));
    m_deviceState->setText(status);
    {
        QSignalBlocker b(m_deviceName);
        m_deviceName->setText(text(d->name));
    }
    m_deviceName->setEnabled(editable);
    m_deviceApply->setVisible(editable);
    m_parametersCard->setVisible(!timecode);
    m_addAddress->setVisible(editable && d->kind != Kind::OscQuery);
    m_removeAddress->setVisible(editable && d->kind != Kind::OscQuery);
    m_addPatch->setVisible(editable);
    m_addInput->setVisible(editable);
    m_unpatchOutput->setVisible(editable);
    m_unpatchInput->setVisible(editable);
    m_inputsCard->setVisible(true);
    m_deviceProblem->hide();

    // The chips: the kind, the parameters, the patches
    while (QLayoutItem *item = m_deviceChips->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_deviceChips->addWidget(chip(QStringLiteral("Kind"), kindName(d->kind)));
    if (!timecode) m_deviceChips->addWidget(chip(QStringLiteral("Parameters"), QString::number(d->kind == Kind::OscQuery ? m_d->params(id).size() : d->addresses.size())));
    m_deviceChips->addWidget(chip(QStringLiteral("Patches"), QString::number(d->patches.size())));
    m_deviceChips->addStretch(1);

    // A problem blocks the device; an offline one says why
    const QString problem = m_d->patchProblem(*d);
    if (!problem.isEmpty()) {
        m_deviceProblem->setText(problem);
        m_deviceProblem->show();
    }
    m_deviceNote->setVisible(problem.isEmpty() && !up && !d->patches.empty());
    m_deviceNote->setText(QStringLiteral("Offline: %1").arg(status));
    setRole(m_deviceNote, QStringLiteral("notice"), QStringLiteral("warn"));
    m_deviceUniverse->setVisible(d->kind == Kind::Dmx);
    m_deviceUniverse->parentWidget()->setVisible(d->kind == Kind::Dmx);
    fillDeviceTables(id);
    fillDeviceMap(id);
}

void DevicesPanel::fillDeviceTables(quint64 id)
{
    const Device *d = m_d->find(id);
    if (!d) return;
    const bool editable = d->manual && d->kind != Kind::OscQuery;

    // Parameters, as the kind shows them
    QStringList columns;
    switch (d->kind) {
    case Kind::Osc: columns = {QStringLiteral("Path"), QStringLiteral("Type"), QStringLiteral("Min"), QStringLiteral("Max")}; break;
    case Kind::Dmx: columns = {QStringLiteral("Circuit"), QStringLiteral("Channel"), QStringLiteral("Bits")}; break;
    case Kind::Midi: columns = {QStringLiteral("Path"), QStringLiteral("Channel"), QStringLiteral("Message"), QStringLiteral("Number")}; break;
    case Kind::OscQuery: columns = {QStringLiteral("Path")}; break;
    case Kind::Timecode:
    case Kind::Audio: break;
    }
    m_addresses->setRowCount(0);
    m_addresses->setColumnCount(columns.size());
    m_addresses->setHorizontalHeaderLabels(columns);
    m_addresses->setEditTriggers(editable ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed : QAbstractItemView::NoEditTriggers);
    if (d->kind == Kind::OscQuery) {
        for (const ParamInfo &p : m_d->params(id)) addAddressRow({p.path});
    } else {
        for (const Address &a : d->addresses) {
            switch (d->kind) {
            case Kind::Osc: addAddressRow({text(a.path), QString(QChar(a.type)), QString::number(a.min), QString::number(a.max)}); break;
            case Kind::Dmx: addAddressRow({text(a.path), QString::number(a.channel), a.fine ? QStringLiteral("16") : QStringLiteral("8")}); break;
            case Kind::Midi: addAddressRow({text(a.path), QString::number(a.midiChannel),
                a.fine ? QStringLiteral("CC 14-bit") : messageName(a.message), QString::number(a.number)}); break;
            case Kind::OscQuery:
            case Kind::Timecode:
            case Kind::Audio: break;
            }
        }
    }

    // Inputs and outputs: one row per patch, a port in a combo, a state pill
    // A DMX circuit is patched on a universe and a start; an LTC or MTC timecode on a channel of its audio device
    const bool dmx = d->kind == Kind::Dmx;
    const bool timecode = d->kind == Kind::Timecode;
    m_inputs->setRowCount(0);
    m_patches->setRowCount(0);
    m_inputs->setColumnCount(dmx ? 4 : timecode ? 3 : 2);
    m_inputs->setHorizontalHeaderLabels(dmx ? QStringList{QStringLiteral("Input"), QStringLiteral("Universe"), QStringLiteral("Start"), QStringLiteral("State")}
                                        : timecode ? QStringList{QStringLiteral("Input"), QStringLiteral("Channel"), QStringLiteral("State")}
                                                   : QStringList{QStringLiteral("Input"), QStringLiteral("State")});
    m_patches->setColumnCount(dmx ? 4 : timecode ? 3 : 2);
    m_patches->setHorizontalHeaderLabels(dmx ? QStringList{QStringLiteral("Output"), QStringLiteral("Universe"), QStringLiteral("Start"), QStringLiteral("State")}
                                         : timecode ? QStringList{QStringLiteral("Output"), QStringLiteral("Channel"), QStringLiteral("State")}
                                                    : QStringList{QStringLiteral("Output"), QStringLiteral("State")});
    for (const core::Patch &p : d->patches)
        addPatchRow(p.direction == Direction::In ? m_inputs : m_patches, p.endpoint, p.universe, p.start, p.channel, int(p.direction));
    for (QTableWidget *t : {m_inputs, m_patches}) {
        t->setEnabled(editable);
    }
}

void DevicesPanel::addPatchRow(QTableWidget *t, quint64 endpoint, int universe, int start, int channel, int direction)
{
    const Device *d = m_d->find(m_selected);
    if (!d) return;
    const Direction dir = Direction(direction);
    const int row = t->rowCount();
    t->insertRow(row);
    auto *box = new QComboBox;
    fillEndpointCombo(box, m_d, d->kind, dir, endpoint);
    t->setCellWidget(row, 0, box);
    QObject::connect(box, QOverload<int>::of(&QComboBox::activated), box, [this, box, dir, d](int index) {
        if (box->itemData(index).toULongLong() != kNewEndpoint) return;
        const auto fresh = core::defaultEndpoint(d->kind);
        if (!fresh) return;
        quint64 id = 0;
        edit(QStringLiteral("New Port"), [&] { id = m_d->addEndpoint(*fresh); });
        if (!id) return;
        // The new endpoint goes before the menu entries, and is chosen
        int at = 0;
        while (at < box->count() && box->itemData(at).toULongLong() != kNewEndpoint) ++at;
        box->insertItem(at, text(fresh->name), qulonglong(id));
        box->setCurrentIndex(at);
    });
    if (d->kind == Kind::Dmx) {
        auto *u = new QSpinBox;
        u->setRange(1, core::kMaxUniverse);
        u->setValue(universe);
        t->setCellWidget(row, 1, u);
        auto *s = new QSpinBox;
        s->setRange(1, core::kChannelCount);
        s->setValue(start);
        t->setCellWidget(row, 2, s);
    } else if (d->kind == Kind::Timecode) {
        auto *c = new QSpinBox;
        c->setRange(1, 64);
        c->setValue(channel);
        c->setEnabled(endpoint && m_d->endpoint(endpoint) && m_d->endpoint(endpoint)->kind == Kind::Audio);
        t->setCellWidget(row, 1, c);
    }
    const bool up = m_d->patchOnline(Patch{endpoint, dir, universe, start, channel});
    t->setCellWidget(row, t->columnCount() - 1, cellOf(pill(up ? QStringLiteral("online") : QStringLiteral("offline"), up ? QStringLiteral("ok") : QString())));
}

void DevicesPanel::addAddressRow(const QStringList &values)
{
    const int row = m_addresses->rowCount();
    m_addresses->insertRow(row);
    for (int c = 0; c < values.size() && c < m_addresses->columnCount(); ++c) {
        auto *item = new QTableWidgetItem(values[c]);
        if (c == 0) item->setFont(monospace(m_addresses));
        m_addresses->setItem(row, c, item);
    }
}

void DevicesPanel::fillDeviceMap(quint64 id)
{
    // The DMX outputs the device sends to: one tab per output and universe
    const Device *d = m_d->find(id);
    if (!d || d->kind != Kind::Dmx) return;
    std::vector<std::pair<std::uint64_t, int>> outputs;
    for (const core::Patch &p : d->patches) {
        const Endpoint *e = m_d->endpoint(p.endpoint);
        if (!e || p.direction != Direction::Out) continue;
        const std::pair<std::uint64_t, int> key(p.endpoint, p.universe);
        if (std::find(outputs.begin(), outputs.end(), key) == outputs.end()) outputs.push_back(key);
    }
    if (outputs.empty()) {
        m_deviceCount->setText(QStringLiteral("Not patched on an output"));
        m_deviceMap->setChannels({}, {});
        rebuildTabs(m_deviceTabs, {}, -1, [](int) {});
        return;
    }
    if (std::find(outputs.begin(), outputs.end(), std::pair<std::uint64_t, int>(m_mapOutput, m_universe)) == outputs.end()) {
        m_mapOutput = outputs.front().first;
        m_universe = outputs.front().second;
    }
    std::vector<std::pair<QString, int>> tabs;
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const Endpoint *e = m_d->endpoint(outputs[i].first);
        tabs.emplace_back(QStringLiteral("U%1 · %2").arg(outputs[i].second).arg(e ? text(e->name) : QStringLiteral("missing")), int(i));
    }
    const int selected = int(std::find(outputs.begin(), outputs.end(), std::pair<std::uint64_t, int>(m_mapOutput, m_universe)) - outputs.begin());
    rebuildTabs(m_deviceTabs, tabs, selected, [this, outputs, id](int index) {
        m_mapOutput = outputs[std::size_t(index)].first;
        m_universe = outputs[std::size_t(index)].second;
        fillDeviceMap(id);
    });

    // The channels of that universe, the device's own circuits outlined
    std::vector<int> owners(512, -1);
    std::vector<bool> clashes(512, false);
    int group = 0, own = -1;
    for (const Device *x : m_d->all()) {
        if (x->kind != Kind::Dmx) continue;
        bool here = false;
        for (const core::Patch &p : x->patches) {
            if (p.endpoint != m_mapOutput || p.universe != m_universe) continue;
            here = true;
            for (const Address &a : x->addresses) {
                const auto [first, width] = core::dmxChannels(*x, p, a);
                for (int c = first; c && c < first + width && c <= 512; ++c) {
                    if (owners[std::size_t(c - 1)] >= 0) clashes[std::size_t(c - 1)] = true;
                    owners[std::size_t(c - 1)] = group;
                }
            }
        }
        if (here) {
            if (x->id == id) own = group;
            ++group;
        }
    }
    m_deviceMap->setChannels(owners, clashes);
    m_deviceMap->setHighlight(own);
    int used = 0;
    for (const int o : owners) used += o >= 0 ? 1 : 0;
    m_deviceCount->setText(QStringLiteral("%1 / 512 channels used · universe %2").arg(used).arg(m_universe));
}

void DevicesPanel::applyDevice()
{
    const Device *held = m_d->find(m_selected);
    if (!held || !held->manual) return;
    Device d = *held;
    d.name = utf8(m_deviceName->text().trimmed().isEmpty() ? text(held->name) : m_deviceName->text().trimmed());
    d.addresses.clear();
    for (int r = 0; r < m_addresses->rowCount(); ++r) {
        auto cell = [this, r](int c) { return m_addresses->item(r, c) ? m_addresses->item(r, c)->text().trimmed() : QString(); };
        Address a;
        a.path = utf8(cell(0));
        switch (d.kind) {
        case Kind::Osc:
            a.type = cell(1).isEmpty() ? 'f' : cell(1).at(0).toLatin1();
            a.min = cell(2).toDouble();
            a.max = cell(3).toDouble();
            break;
        case Kind::Dmx:
            a.channel = cell(1).toInt();
            a.fine = cell(2) == QLatin1String("16");
            break;
        case Kind::Midi:
            a.midiChannel = cell(1).toInt();
            a.fine = cell(2).compare(QLatin1String("CC 14-bit"), Qt::CaseInsensitive) == 0;
            a.message = messageFrom(cell(2));
            a.number = cell(3).toInt();
            break;
        case Kind::OscQuery:
        case Kind::Timecode:
        case Kind::Audio: break;
        }
        d.addresses.push_back(a);
    }
    d.patches.clear();
    auto collect = [&d, this](QTableWidget *t, Direction dir) {
        for (int r = 0; r < t->rowCount(); ++r) {
            auto *box = qobject_cast<QComboBox *>(t->cellWidget(r, 0));
            if (!box || box->currentData().isNull() || box->currentData().toULongLong() == kNewEndpoint) continue;
            core::Patch p;
            p.endpoint = box->currentData().toULongLong();
            p.direction = dir;
            if (d.kind == Kind::Dmx) {
                if (auto *u = qobject_cast<QSpinBox *>(t->cellWidget(r, 1))) p.universe = u->value();
                if (auto *s = qobject_cast<QSpinBox *>(t->cellWidget(r, 2))) p.start = s->value();
            }
            if (d.kind == Kind::Timecode)
                if (auto *c = qobject_cast<QSpinBox *>(t->cellWidget(r, 1))) p.channel = c->value();
            d.patches.push_back(p);
        }
    };
    collect(m_inputs, Direction::In);
    collect(m_patches, Direction::Out);
    const std::string problem = d.validate();
    const QString refusal = m_d->patchProblem(d);
    if (!problem.empty() || !refusal.isEmpty()) {
        m_deviceProblem->setText(refusal.isEmpty() ? text(problem) : refusal);
        m_deviceProblem->show();
        return;
    }
    m_deviceProblem->hide();
    edit(QStringLiteral("Edit Device"), [&] { m_d->set(d); });
}

// ---- adding and removing

void DevicesPanel::addPort(int kind)
{
    const auto fresh = core::defaultEndpoint(Kind(kind));
    if (!fresh) return;
    quint64 id = 0;
    edit(QStringLiteral("New Port"), [&] { id = m_d->addEndpoint(*fresh); });
    if (id) select(id);
}

// The DMX outputs, with nothing selected in the Ports: the card on its own page, filled with the outputs the devices keep
void DevicesPanel::showOutputs()
{
    m_outputsLayout->addWidget(m_dmxEditorCard);
    m_dmxEditorCard->setVisible(true);
    const auto &outputs = m_d->dmxOutputs();
    QSignalBlocker b(m_dmxEditor);
    m_dmxEditor->setOutputs(QList<pxs::dmx::Output>(outputs.begin(), outputs.end()));
    m_pages->setCurrentIndex(OutputsPage);
}

// A DMX output is made here, as the Ports are: it is selected at once, its settings in the DMX card. Off until it is set up.
void DevicesPanel::addDmxOutput()
{
    const std::vector<pxs::dmx::Output> before = m_d->dmxOutputs();
    pxs::dmx::Output o = pxs::dmx::Output::defaults(pxs::dmx::Protocol::ArtNet);
    o.enabled = false;
    o.sourceName = QApplication::applicationName().isEmpty() ? QStringLiteral("pxs") : QApplication::applicationName();
    quint64 next = 1;
    for (const pxs::dmx::Output &x : before) next = std::max<quint64>(next, x.id + 1);
    o.id = next;
    o.name = QStringLiteral("Art-Net %1").arg(before.size() + 1);
    std::vector<pxs::dmx::Output> after = before;
    after.push_back(o);
    if (m_undo) m_undo->push(new DmxOutputsEdit(m_d, before, after, QStringLiteral("New DMX Output")));
    else m_d->setDmxOutputs(after);
    select(Devices::dmxEndpointOf(o.id));
}

void DevicesPanel::addOscQuery()
{
    bool ok = false;
    const QString address = QInputDialog::getText(this, QStringLiteral("OSCQuery server"), QStringLiteral("Host and HTTP port, as host:port"),
                                                  QLineEdit::Normal, QStringLiteral("127.0.0.1:8000"), &ok);
    if (!ok) return;
    const int colon = address.lastIndexOf(':');
    if (colon <= 0) return;
    quint64 id = 0;
    edit(QStringLiteral("New OSCQuery Server"), [&] { id = m_d->addOscQuery(address.left(colon), quint16(address.mid(colon + 1).toUShort())); });
    if (id) select(id);
}

void DevicesPanel::addDevice(int kind)
{
    quint64 id = 0;
    edit(QStringLiteral("New Device"), [&] { id = m_d->add(Kind(kind)); });
    if (id) select(id);
}

void DevicesPanel::removeSelected()
{
    if (!m_selected) return;
    const quint64 id = m_selected;
    if (m_d->endpoint(id)) edit(QStringLiteral("Remove Port"), [&] { m_d->removeEndpoint(id); });
    else edit(QStringLiteral("Remove Device"), [&] { m_d->remove(id); });
    m_selected = 0;
}

// ---- undo, and unpatching

void DevicesPanel::edit(const QString &what, const std::function<void()> &change)
{
    Devices::State before = m_d->state();
    change();
    Devices::State after = m_d->state();
    if (m_undo && before != after) m_undo->push(new DevicesEdit(m_d, std::move(before), std::move(after), what));
}

void DevicesPanel::unpatchRow(QTableWidget *table, int direction)
{
    const int row = table->currentRow();
    const Device *held = m_d->find(m_selected);
    if (row < 0 || !held || !held->manual) return;
    // The row is the n-th patch of its direction; a row past them was added and not applied: only the row goes
    int n = 0;
    for (std::size_t i = 0; i < held->patches.size(); ++i) {
        if (held->patches[i].direction != Direction(direction)) continue;
        if (n++ != row) continue;
        Device d = *held;
        d.patches.erase(d.patches.begin() + std::ptrdiff_t(i));
        edit(Direction(direction) == Direction::In ? QStringLiteral("Unpatch Input") : QStringLiteral("Unpatch Output"), [&] { m_d->set(d); });
        return;
    }
    table->removeRow(row);
}

void DevicesPanel::unpatchFromPort()
{
    const int row = m_portTable->currentRow();
    const QTableWidgetItem *item = row >= 0 ? m_portTable->item(row, 0) : nullptr;
    if (!item) return;
    const Device *held = m_d->find(item->data(Qt::UserRole).toULongLong());
    const auto index = std::size_t(item->data(Qt::UserRole + 1).toULongLong());
    if (!held || !held->manual || index >= held->patches.size() || held->patches[index].endpoint != m_selected) return;
    Device d = *held;
    d.patches.erase(d.patches.begin() + std::ptrdiff_t(index));
    edit(QStringLiteral("Unpatch"), [&] { m_d->set(d); });
}

} // namespace pxs::devices
