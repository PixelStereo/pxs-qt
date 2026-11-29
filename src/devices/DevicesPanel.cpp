#include <pxs/DevicesPanel.h>

#include <pxs/Devices.h>
#include <pxs/Midi.h>

#include <QComboBox>
#include <QFormLayout>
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
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <set>

namespace pxs::devices {

namespace core = pxs::core::device;

namespace {

enum RowType { HeaderRow = 0, EndpointRow, DeviceRow };
enum Roles { TypeRole = Qt::UserRole, IdRole, TitleRole, SubtitleRole, StateRole, BadgeRole, DirRole };
enum State { Online = 0, Offline, Warning };
enum Page { EmptyPage = 0, EndpointPage, DevicePage };

std::string utf8(const QString &s) { return s.toUtf8().toStdString(); }
QString text(const std::string &s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }

const char *kindName(Kind kind) { return core::name(kind); }

QString directionName(Direction d) { return d == Direction::In ? QStringLiteral("IN") : QStringLiteral("OUT"); }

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

bool dark(const QWidget *w) { return w->palette().color(QPalette::Window).lightness() < 128; }

QColor inColor(const QWidget *w) { return dark(w) ? QColor("#4fd1c5") : QColor("#0b7285"); }
QColor outColor(const QWidget *w) { return dark(w) ? QColor("#f6ad55") : QColor("#b45309"); }
QColor stateColor(const QWidget *w, int state)
{
    if (state == Online) return dark(w) ? QColor("#68d391") : QColor("#2f855a");
    if (state == Warning) return dark(w) ? QColor("#f6c15b") : QColor("#a16207");
    return w->palette().color(QPalette::Mid);
}

// One row of the list: a badge (IN, OUT, or the kind of a device), the title, the subtitle, and a dot for its state
class RowDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
    {
        return index.data(TypeRole).toInt() == HeaderRow ? QSize(0, 26) : QSize(0, 50);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QWidget *w = option.widget;
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRect r = option.rect.adjusted(4, 2, -4, -2);
        if (index.data(TypeRole).toInt() == HeaderRow) {
            painter->setPen(option.palette.color(QPalette::PlaceholderText));
            QFont f = option.font;
            f.setPointSizeF(f.pointSizeF() * 0.85);
            f.setBold(true);
            painter->setFont(f);
            painter->drawText(r.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, index.data(TitleRole).toString().toUpper());
            painter->restore();
            return;
        }
        const bool selected = option.state & QStyle::State_Selected;
        if (selected || (option.state & QStyle::State_MouseOver)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(selected ? option.palette.color(QPalette::Midlight) : option.palette.color(QPalette::AlternateBase));
            painter->drawRoundedRect(r, 7, 7);
        }
        // The badge
        const QString badge = index.data(BadgeRole).toString();
        const bool isEndpoint = index.data(TypeRole).toInt() == EndpointRow;
        const QColor tint = isEndpoint ? (index.data(DirRole).toInt() == int(Direction::In) ? inColor(w) : outColor(w))
                                       : option.palette.color(QPalette::PlaceholderText);
        QFont badgeFont = option.font;
        badgeFont.setFamily(QStringLiteral("Menlo"));
        badgeFont.setPointSizeF(option.font.pointSizeF() * 0.8);
        badgeFont.setBold(true);
        painter->setFont(badgeFont);
        QColor fill = tint;
        fill.setAlphaF(0.16);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        const int badgeWidth = std::max(40, painter->fontMetrics().horizontalAdvance(badge) + 14);
        const QRect b(r.left() + 8, r.top() + (r.height() - 20) / 2, badgeWidth, 20);
        painter->drawRoundedRect(b, 5, 5);
        painter->setPen(tint);
        painter->drawText(b, Qt::AlignCenter, badge);

        // The title and the subtitle
        const int textLeft = b.right() + 10;
        QFont title = option.font;
        title.setBold(true);
        painter->setFont(title);
        painter->setPen(option.palette.color(QPalette::Text));
        const QRect titleRect(textLeft, r.top() + 6, r.right() - 26 - textLeft, 20);
        painter->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft, painter->fontMetrics().elidedText(index.data(TitleRole).toString(), Qt::ElideRight, titleRect.width()));
        QFont sub = option.font;
        sub.setPointSizeF(option.font.pointSizeF() * 0.9);
        painter->setFont(sub);
        painter->setPen(option.palette.color(QPalette::PlaceholderText));
        const QRect subRect(textLeft, r.top() + 26, r.right() - 26 - textLeft, 16);
        painter->drawText(subRect, Qt::AlignVCenter | Qt::AlignLeft, painter->fontMetrics().elidedText(index.data(SubtitleRole).toString(), Qt::ElideRight, subRect.width()));

        // The state
        painter->setPen(Qt::NoPen);
        painter->setBrush(stateColor(w, index.data(StateRole).toInt()));
        painter->drawEllipse(QPointF(r.right() - 12, r.center().y()), 4, 4);
        painter->restore();
    }

};

// A grid of the 512 channels of one universe: each cell is the channel's level in grey, a fixture's circuit in its own hue, an overlap
// in red. Owners: the index of the fixture on each channel (-1 free), and the overlaps
class DmxMap : public QWidget
{
public:
    explicit DmxMap(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(120);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        owners.assign(512, -1);
        clashes.assign(512, false);
    }

    std::vector<int> owners;  // by channel 1..512 at index c-1: the fixture's number, -1 for none
    std::vector<bool> clashes; // an overlap on the channel
    int fixtures = 0;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const int columns = 32, rows = 16;
        const double gap = 2;
        const double cw = (area.width() - gap * (columns - 1)) / columns;
        const double ch = std::min(cw, (area.height() - gap * (rows - 1)) / rows);
        const double top = area.top() + (area.height() - (ch * rows + gap * (rows - 1))) / 2;
        for (int c = 0; c < 512; ++c) {
            const int col = c % columns, row = c / columns;
            const QRectF cell(area.left() + col * (cw + gap), top + row * (ch + gap), cw, ch);
            QColor color = palette().color(QPalette::AlternateBase);
            if (clashes[std::size_t(c)])
                color = QColor("#e53e3e");
            else if (owners[std::size_t(c)] >= 0)
                color = QColor::fromHsv((owners[std::size_t(c)] * 67) % 360, 160, 230);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawRoundedRect(cell, 2, 2);
        }
    }
};

} // namespace

DevicesPanel::DevicesPanel(Devices *devices, const QString &hint, QWidget *parent) : QWidget(parent), m_d(devices), m_hint(hint)
{
    setWindowTitle(QStringLiteral("Device Manager"));
    resize(980, 600);
    auto *root = new QHBoxLayout(this);
    root->setSpacing(12);

    // Left: the list, and how to add
    auto *left = new QVBoxLayout;
    m_list = new QListWidget;
    m_list->setItemDelegate(new RowDelegate(m_list));
    m_list->setMinimumWidth(260);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setObjectName(QStringLiteral("deviceList"));
    left->addWidget(m_list, 1);
    auto *buttons = new QHBoxLayout;
    m_add = new QPushButton(QStringLiteral("Add…"));
    m_add->setObjectName(QStringLiteral("addDevice"));
    m_remove = new QPushButton(QStringLiteral("Remove"));
    m_remove->setObjectName(QStringLiteral("removeDevice"));
    buttons->addWidget(m_add);
    buttons->addWidget(m_remove);
    left->addLayout(buttons);
    if (!m_hint.isEmpty()) {
        auto *caption = new QLabel(m_hint);
        caption->setWordWrap(true);
        caption->setObjectName(QStringLiteral("caption"));
        left->addWidget(caption);
    }
    root->addLayout(left);

    // Right: the selected item
    m_pages = new QStackedWidget;
    m_inspector = m_pages;

    auto *empty = new QLabel(QStringLiteral("Choose an input, an output or a device."));
    empty->setAlignment(Qt::AlignCenter);
    m_pages->addWidget(empty);

    // An endpoint
    auto *endpoint = new QWidget;
    auto *ev = new QVBoxLayout(endpoint);
    m_endpointTitle = new QLabel;
    m_endpointTitle->setStyleSheet(QStringLiteral("font-size:18px;font-weight:600;"));
    m_endpointStatus = new QLabel;
    m_endpointNote = new QLabel;
    m_endpointNote->setWordWrap(true);
    ev->addWidget(m_endpointTitle);
    ev->addWidget(m_endpointStatus);
    ev->addWidget(m_endpointNote);
    m_endpointForm = new QWidget;
    auto *form = new QFormLayout(m_endpointForm);
    m_endpointName = new QLineEdit;
    m_endpointHost = new QLineEdit;
    m_endpointPort = new QSpinBox;
    m_endpointPort->setRange(0, 65535);
    m_endpointMidi = new QComboBox;
    m_endpointMidi->setEditable(true);
    form->addRow(QStringLiteral("Name"), m_endpointName);
    form->addRow(QStringLiteral("Host"), m_endpointHost);
    form->addRow(QStringLiteral("Port"), m_endpointPort);
    form->addRow(QStringLiteral("MIDI port"), m_endpointMidi);
    ev->addWidget(m_endpointForm);

    // A DMX output: its channels per universe, and what is patched there
    m_dmxPanel = new QWidget;
    auto *dv = new QVBoxLayout(m_dmxPanel);
    dv->setContentsMargins(0, 0, 0, 0);
    m_chips = new QLabel;
    m_chips->setWordWrap(true);
    dv->addWidget(m_chips);
    auto *universeRow = new QHBoxLayout;
    universeRow->addWidget(new QLabel(QStringLiteral("Universe")));
    m_universe = new QComboBox;
    m_universe->setObjectName(QStringLiteral("dmxUniverse"));
    universeRow->addWidget(m_universe);
    universeRow->addStretch(1);
    dv->addLayout(universeRow);
    auto *map = new DmxMap;
    map->setObjectName(QStringLiteral("dmxMap"));
    dv->addWidget(map);
    ev->addWidget(m_dmxPanel);

    m_endpointTable = new QTableWidget(0, 5);
    m_endpointTable->setHorizontalHeaderLabels({QStringLiteral("Device"), QStringLiteral("Kind"), QStringLiteral("Universe"), QStringLiteral("Channels"), QStringLiteral("State")});
    m_endpointTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_endpointTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ev->addWidget(m_endpointTable, 1);

    m_endpointProblem = new QLabel;
    m_endpointProblem->setStyleSheet(QStringLiteral("color:#e0b25c;"));
    m_endpointProblem->setWordWrap(true);
    m_endpointProblem->hide();
    ev->addWidget(m_endpointProblem);
    auto *endpointButtons = new QHBoxLayout;
    endpointButtons->addStretch(1);
    m_endpointApply = new QPushButton(QStringLiteral("Apply"));
    m_endpointApply->setObjectName(QStringLiteral("applyEndpoint"));
    endpointButtons->addWidget(m_endpointApply);
    ev->addLayout(endpointButtons);
    m_pages->addWidget(endpoint);

    // A device
    auto *device = new QWidget;
    auto *dl = new QVBoxLayout(device);
    m_deviceTitle = new QLabel;
    m_deviceTitle->setStyleSheet(QStringLiteral("font-size:18px;font-weight:600;"));
    m_deviceStatus = new QLabel;
    dl->addWidget(m_deviceTitle);
    dl->addWidget(m_deviceStatus);
    auto *nameRow = new QHBoxLayout;
    m_deviceName = new QLineEdit;
    nameRow->addWidget(new QLabel(QStringLiteral("Name")));
    nameRow->addWidget(m_deviceName, 1);
    dl->addLayout(nameRow);
    dl->addWidget(new QLabel(QStringLiteral("<b>Addresses</b>")));
    m_addresses = new QTableWidget(0, 4);
    m_addresses->setObjectName(QStringLiteral("deviceAddresses"));
    m_addresses->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    dl->addWidget(m_addresses, 1);
    auto *addressButtons = new QHBoxLayout;
    m_addAddress = new QPushButton(QStringLiteral("Add address"));
    m_removeAddress = new QPushButton(QStringLiteral("Remove address"));
    addressButtons->addWidget(m_addAddress);
    addressButtons->addWidget(m_removeAddress);
    addressButtons->addStretch(1);
    dl->addLayout(addressButtons);
    dl->addWidget(new QLabel(QStringLiteral("<b>Patched on</b>")));
    m_patches = new QTableWidget(0, 3);
    m_patches->setObjectName(QStringLiteral("devicePatches"));
    m_patches->setHorizontalHeaderLabels({QStringLiteral("Output"), QStringLiteral("Universe"), QStringLiteral("Start")});
    m_patches->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    dl->addWidget(m_patches, 1);
    auto *patchButtons = new QHBoxLayout;
    m_addPatch = new QPushButton(QStringLiteral("Add patch"));
    m_removePatch = new QPushButton(QStringLiteral("Remove patch"));
    patchButtons->addWidget(m_addPatch);
    patchButtons->addWidget(m_removePatch);
    patchButtons->addStretch(1);
    dl->addLayout(patchButtons);
    m_deviceProblem = new QLabel;
    m_deviceProblem->setStyleSheet(QStringLiteral("color:#e0b25c;"));
    m_deviceProblem->setWordWrap(true);
    m_deviceProblem->hide();
    dl->addWidget(m_deviceProblem);
    auto *deviceApplyRow = new QHBoxLayout;
    deviceApplyRow->addStretch(1);
    m_deviceApply = new QPushButton(QStringLiteral("Apply"));
    m_deviceApply->setObjectName(QStringLiteral("applyDevice"));
    deviceApplyRow->addWidget(m_deviceApply);
    dl->addLayout(deviceApplyRow);
    m_pages->addWidget(device);
    m_inspector = m_pages;
    root->addWidget(m_pages, 1);

    // The menus
    auto *menu = new QMenu(this);
    menu->addAction(QStringLiteral("OSC output"), this, [this] { addEndpoint(int(Kind::Osc), int(Direction::Out)); });
    menu->addAction(QStringLiteral("OSC input"), this, [this] { addEndpoint(int(Kind::Osc), int(Direction::In)); });
    menu->addAction(QStringLiteral("OSCQuery server…"), this, [this] { addOscQuery(); });
    menu->addAction(QStringLiteral("MIDI output"), this, [this] { addEndpoint(int(Kind::Midi), int(Direction::Out)); });
    menu->addAction(QStringLiteral("MIDI input"), this, [this] { addEndpoint(int(Kind::Midi), int(Direction::In)); });
    menu->addSeparator();
    menu->addAction(QStringLiteral("OSC device"), this, [this] { addDevice(int(Kind::Osc)); });
    menu->addAction(QStringLiteral("MIDI device"), this, [this] { addDevice(int(Kind::Midi)); });
    menu->addAction(QStringLiteral("DMX fixture"), this, [this] { addDevice(int(Kind::Dmx)); });
    m_add->setMenu(menu);

    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item) {
        if (m_filling) return;
        const int type = item ? item->data(TypeRole).toInt() : HeaderRow;
        m_selected = type == HeaderRow || !item ? 0 : item->data(IdRole).toULongLong();
        showSelected();
        if (m_selected) emit deviceSelected(m_selected);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(m_endpointApply, &QPushButton::clicked, this, [this] { applyEndpoint(); });
    connect(m_deviceApply, &QPushButton::clicked, this, [this] { applyDevice(); });
    connect(m_addAddress, &QPushButton::clicked, this, [this] { addAddressRow({}); });
    connect(m_removeAddress, &QPushButton::clicked, this, [this] {
        if (m_addresses->currentRow() >= 0) m_addresses->removeRow(m_addresses->currentRow());
    });
    connect(m_addPatch, &QPushButton::clicked, this, [this] { addPatchRow(0, 1, 1); });
    connect(m_removePatch, &QPushButton::clicked, this, [this] {
        if (m_patches->currentRow() >= 0) m_patches->removeRow(m_patches->currentRow());
    });
    connect(m_universe, &QComboBox::currentIndexChanged, this, [this] {
        if (m_filling || m_selected == 0) return;
        showEndpoint(m_selected);
    });
    connect(m_d, &Devices::changed, this, [this] { refresh(); });
    connect(m_d, &Devices::dmxChanged, this, [this] { if (m_selected) showSelected(); });

    refresh();
}

QWidget *DevicesPanel::inspector() const { return m_inspector; }

void DevicesPanel::setCompactList()
{
    // The list only: the detail is taken by the host through inspector()
    m_list->setMinimumWidth(240);
}

void DevicesPanel::select(quint64 id)
{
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
    auto endpointRow = [this](const Endpoint *e) {
        auto *item = new QListWidgetItem;
        item->setData(TypeRole, EndpointRow);
        item->setData(IdRole, qulonglong(e->id));
        item->setData(TitleRole, text(e->name));
        item->setData(BadgeRole, directionName(e->direction));
        item->setData(DirRole, int(e->direction));
        QString detail;
        if (e->kind == Kind::Osc || e->kind == Kind::OscQuery) detail = QStringLiteral("%1:%2").arg(text(e->host)).arg(e->port);
        else if (e->kind == Kind::Midi) detail = e->midiPort.empty() ? QStringLiteral("first port") : text(e->midiPort);
        else if (e->kind == Kind::Dmx) detail = QStringLiteral("universes");
        item->setData(SubtitleRole, QStringLiteral("%1 · %2").arg(kindName(e->kind)).arg(detail));
        item->setData(StateRole, m_d->endpointOnline(e->id) ? Online : e->direction == Direction::In ? Warning : Offline);
        m_list->addItem(item);
        return item;
    };
    const auto endpoints = m_d->endpoints();
    std::vector<const Endpoint *> ins, outs;
    for (const Endpoint *e : endpoints) (e->direction == Direction::In ? ins : outs).push_back(e);
    header(QStringLiteral("Inputs · %1").arg(ins.size()));
    for (const Endpoint *e : ins) endpointRow(e);
    header(QStringLiteral("Outputs · %1").arg(outs.size()));
    for (const Endpoint *e : outs) endpointRow(e);
    const auto devices = m_d->all();
    header(QStringLiteral("Devices · %1").arg(devices.size()));
    for (const Device *d : devices) {
        auto *item = new QListWidgetItem;
        item->setData(TypeRole, DeviceRow);
        item->setData(IdRole, qulonglong(d->id));
        item->setData(TitleRole, text(d->name));
        item->setData(BadgeRole, QString::fromLatin1(kindName(d->kind)).toUpper());
        item->setData(DirRole, int(Direction::Out));
        const QString patched = d->patches.empty() ? QStringLiteral("not patched") : QStringLiteral("%1 patch%2").arg(d->patches.size()).arg(d->patches.size() == 1 ? "" : "es");
        item->setData(SubtitleRole, patched);
        item->setData(StateRole, m_d->online(d->id) ? Online : Offline);
        m_list->addItem(item);
    }
    m_filling = false;
    // Keep the selection by id
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(TypeRole).toInt() != HeaderRow && m_list->item(i)->data(IdRole).toULongLong() == keep) {
            m_list->setCurrentRow(i);
            break;
        }
    showSelected();
}

void DevicesPanel::showSelected()
{
    m_remove->setEnabled(m_selected != 0 && (m_d->endpoint(m_selected) ? m_d->endpoint(m_selected)->manual : m_d->find(m_selected) && m_d->find(m_selected)->manual));
    if (!m_selected) {
        m_pages->setCurrentIndex(EmptyPage);
        return;
    }
    if (m_d->endpoint(m_selected)) {
        showEndpoint(m_selected);
        return;
    }
    if (m_d->find(m_selected)) {
        showDevice(m_selected);
        return;
    }
    m_selected = 0;
    m_pages->setCurrentIndex(EmptyPage);
}

// ---- an endpoint

void DevicesPanel::showEndpoint(quint64 id)
{
    const Endpoint *e = m_d->endpoint(id);
    if (!e) return;
    m_pages->setCurrentIndex(EndpointPage);
    m_endpointTitle->setText(text(e->name));
    m_endpointStatus->setText(QStringLiteral("%1 · %2 · %3").arg(kindName(e->kind)).arg(directionName(e->direction)).arg(m_d->endpointStatus(id)));
    const bool made = e->manual;
    const bool osc = e->kind == Kind::Osc || e->kind == Kind::OscQuery;
    const bool midi = e->kind == Kind::Midi;
    m_endpointForm->setVisible(made && (osc || midi));
    m_endpointName->setText(text(e->name));
    m_endpointHost->setText(text(e->host));
    m_endpointHost->setVisible(osc);
    m_endpointPort->setValue(e->port);
    m_endpointPort->setVisible(osc);
    m_endpointMidi->setVisible(midi);
    if (midi) {
        QSignalBlocker b(m_endpointMidi);
        m_endpointMidi->clear();
        m_endpointMidi->addItem(QString());
        const QStringList outputs = pxs::midi::outputNames();
        m_endpointMidi->addItems(outputs);
        if (!e->midiPort.empty() && m_endpointMidi->findText(text(e->midiPort)) < 0) m_endpointMidi->addItem(text(e->midiPort));
        m_endpointMidi->setCurrentIndex(m_endpointMidi->findText(text(e->midiPort)));
    }
    m_endpointApply->setVisible(made && (osc || midi));
    m_endpointNote->setText(e->kind == Kind::OscQuery && !made ? QStringLiteral("Found on the network: read only.") : QString());
    m_endpointNote->setVisible(!m_endpointNote->text().isEmpty());
    m_endpointProblem->hide();

    const bool dmx = e->kind == Kind::Dmx;
    m_dmxPanel->setVisible(dmx);
    m_endpointTable->setVisible(true);
    if (dmx) {
        QString chips;
        for (const pxs::dmx::Output &o : m_d->dmxOutputs())
            if (o.id == Devices::outputOf(id)) {
                chips = QStringLiteral("%1 · %2 · %3 · %4 Hz · port %5")
                            .arg(o.protocol == pxs::dmx::Protocol::ArtNet ? QStringLiteral("Art-Net") : QStringLiteral("sACN"))
                            .arg(o.delivery == pxs::dmx::Delivery::Unicast ? QStringLiteral("unicast") : QStringLiteral("group"))
                            .arg(o.interfaceAddress.isEmpty() ? QStringLiteral("any card") : o.interfaceAddress)
                            .arg(int(o.rate))
                            .arg(o.effectivePort());
                break;
            }
        m_chips->setText(chips.isEmpty() ? QStringLiteral("This output is not in the DMX Outputs panel.") : chips);
        // The universes: those the fixtures are patched in, and those the output has
        std::set<int> universes;
        for (const Device *d : m_d->all())
            for (const Patch &p : d->patches)
                if (p.endpoint == id && d->kind == Kind::Dmx) universes.insert(p.universe);
        const int current = m_universe->currentData().isValid() ? m_universe->currentData().toInt() : (universes.empty() ? 1 : *universes.begin());
        {
            QSignalBlocker b(m_universe);
            m_universe->clear();
            for (const int u : universes) m_universe->addItem(QStringLiteral("%1").arg(u), u);
            if (universes.empty()) m_universe->addItem(QStringLiteral("1"), 1);
            const int at = m_universe->findData(current);
            m_universe->setCurrentIndex(at >= 0 ? at : 0);
        }
        const int universe = m_universe->currentData().toInt();

        if (auto *map = static_cast<DmxMap *>(m_dmxPanel->findChild<QWidget *>(QStringLiteral("dmxMap")))) {
            // Who holds each channel of this universe: the fixtures are numbered in the order of the list
            map->owners.assign(512, -1);
            map->clashes.assign(512, false);
            int number = 0;
            for (const Device *d : m_d->all()) {
                if (d->kind != Kind::Dmx) continue;
                bool here = false;
                for (const Patch &p : d->patches)
                    if (p.endpoint == id && p.universe == universe) {
                        here = true;
                        for (const Address &a : d->addresses) {
                            const auto [first, width] = core::dmxChannels(*d, p, a);
                            for (int c = first; c && c < first + width && c <= 512; ++c) {
                                if (map->owners[std::size_t(c - 1)] >= 0) map->clashes[std::size_t(c - 1)] = true;
                                map->owners[std::size_t(c - 1)] = number;
                            }
                        }
                    }
                if (here) ++number;
            }
            map->fixtures = number;
            map->update();
        }
    }
    m_endpointTable->setRowCount(0);
    if (!dmx) {
        m_endpointTable->setColumnCount(3);
        m_endpointTable->setHorizontalHeaderLabels({QStringLiteral("Device"), QStringLiteral("Kind"), QStringLiteral("State")});
    } else {
        m_endpointTable->setColumnCount(5);
        m_endpointTable->setHorizontalHeaderLabels({QStringLiteral("Device"), QStringLiteral("Universe"), QStringLiteral("Start"), QStringLiteral("Channels"), QStringLiteral("State")});
    }
    int row = 0;
    for (const Device *d : m_d->all())
        for (const Patch &p : d->patches) {
            if (p.endpoint != id) continue;
            m_endpointTable->insertRow(row);
            m_endpointTable->setItem(row, 0, new QTableWidgetItem(text(d->name)));
            if (!dmx) {
                m_endpointTable->setItem(row, 1, new QTableWidgetItem(QString::fromLatin1(kindName(d->kind))));
                m_endpointTable->setItem(row, 2, new QTableWidgetItem(m_d->online(d->id) ? QStringLiteral("online") : QStringLiteral("offline")));
            } else {
                int width = 0;
                for (const Address &a : d->addresses) width = std::max(width, a.channel + (a.fine ? 1 : 0));
                m_endpointTable->setItem(row, 1, new QTableWidgetItem(QString::number(p.universe)));
                m_endpointTable->setItem(row, 2, new QTableWidgetItem(QString::number(p.start)));
                m_endpointTable->setItem(row, 3, new QTableWidgetItem(QStringLiteral("%1–%2").arg(p.start).arg(p.start + std::max(1, width) - 1)));
                m_endpointTable->setItem(row, 4, new QTableWidgetItem(m_d->online(d->id) ? QStringLiteral("online") : QStringLiteral("offline")));
            }
            ++row;
        }
    m_endpointTable->resizeColumnsToContents();
}

void DevicesPanel::applyEndpoint()
{
    const Endpoint *held = m_d->endpoint(m_selected);
    if (!held || !held->manual) return;
    Endpoint e = *held;
    QString name = m_endpointName->text().trimmed();
    if (name.isEmpty()) name = text(held->name);
    e.name = utf8(name);
    e.host = utf8(m_endpointHost->text().trimmed());
    e.port = std::uint16_t(m_endpointPort->value());
    e.midiPort = utf8(m_endpointMidi->currentText().trimmed());
    const std::string problem = e.validate();
    if (!problem.empty()) {
        m_endpointProblem->setText(text(problem));
        m_endpointProblem->show();
        return;
    }
    m_endpointProblem->hide();
    m_d->setEndpoint(e);
}

// ---- a device

void DevicesPanel::showDevice(quint64 id)
{
    const Device *d = m_d->find(id);
    if (!d) return;
    m_pages->setCurrentIndex(DevicePage);
    m_deviceTitle->setText(text(d->name));
    m_deviceStatus->setText(QStringLiteral("%1 · %2").arg(kindName(d->kind)).arg(m_d->status(id)));
    const bool editable = d->manual && d->kind != Kind::OscQuery;
    {
        QSignalBlocker b(m_deviceName);
        m_deviceName->setText(text(d->name));
    }
    m_deviceName->setEnabled(editable);
    m_deviceApply->setVisible(editable);
    m_addAddress->setVisible(editable && d->kind != Kind::OscQuery);
    m_removeAddress->setVisible(editable && d->kind != Kind::OscQuery);
    m_addPatch->setVisible(editable);
    m_removePatch->setVisible(editable);
    m_deviceProblem->hide();

    // The addresses, as the kind shows them
    m_addresses->setRowCount(0);
    QStringList columns;
    switch (d->kind) {
    case Kind::Osc: columns = {QStringLiteral("Path"), QStringLiteral("Type"), QStringLiteral("Min"), QStringLiteral("Max")}; break;
    case Kind::Dmx: columns = {QStringLiteral("Circuit"), QStringLiteral("Channel"), QStringLiteral("Bits")}; break;
    case Kind::Midi: columns = {QStringLiteral("Path"), QStringLiteral("Channel"), QStringLiteral("Message"), QStringLiteral("Number")}; break;
    case Kind::OscQuery: columns = {QStringLiteral("Path")}; break;
    }
    m_addresses->setColumnCount(columns.size());
    m_addresses->setHorizontalHeaderLabels(columns);
    if (d->kind == Kind::OscQuery) {
        for (const ParamInfo &p : m_d->params(id)) addAddressRow({p.path});
    } else {
        for (const Address &a : d->addresses) {
            switch (d->kind) {
            case Kind::Osc: addAddressRow({text(a.path), QString(QChar(a.type)), QString::number(a.min), QString::number(a.max)}); break;
            case Kind::Dmx: addAddressRow({text(a.path), QString::number(a.channel), a.fine ? QStringLiteral("16") : QStringLiteral("8")}); break;
            case Kind::Midi: addAddressRow({text(a.path), QString::number(a.midiChannel), messageName(a.message), QString::number(a.number)}); break;
            case Kind::OscQuery: break;
            }
        }
    }
    m_addresses->setEditTriggers(editable ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed : QAbstractItemView::NoEditTriggers);

    // The patches
    m_patches->setRowCount(0);
    const bool dmx = d->kind == Kind::Dmx;
    m_patches->setColumnCount(dmx ? 3 : 1);
    m_patches->setHorizontalHeaderLabels(dmx ? QStringList{QStringLiteral("Output"), QStringLiteral("Universe"), QStringLiteral("Start")} : QStringList{QStringLiteral("Output")});
    for (const Patch &p : d->patches) addPatchRow(p.endpoint, p.universe, p.start);
    m_patches->setEnabled(editable);
    m_patches->setEditTriggers(QAbstractItemView::NoEditTriggers);
}

void DevicesPanel::addAddressRow(const QStringList &values)
{
    const int row = m_addresses->rowCount();
    m_addresses->insertRow(row);
    for (int c = 0; c < values.size() && c < m_addresses->columnCount(); ++c) m_addresses->setItem(row, c, new QTableWidgetItem(values[c]));
}

void DevicesPanel::addPatchRow(quint64 output, int universe, int start)
{
    const int row = m_patches->rowCount();
    m_patches->insertRow(row);
    auto *box = new QComboBox;
    const Device *d = m_d->find(m_selected);
    const int kind = d ? int(d->kind) : int(Kind::Dmx);
    for (const Endpoint *e : m_d->endpoints()) {
        if (e->direction != Direction::Out) continue;
        const bool fits = (kind == int(Kind::Dmx) && e->kind == Kind::Dmx) || (kind == int(Kind::Osc) && (e->kind == Kind::Osc || e->kind == Kind::OscQuery))
            || (kind == int(Kind::Midi) && e->kind == Kind::Midi) || (kind == int(Kind::OscQuery) && e->kind == Kind::OscQuery);
        if (fits || e->id == output) box->addItem(text(e->name), qulonglong(e->id));
    }
    const int at = box->findData(qulonglong(output));
    box->setCurrentIndex(at >= 0 ? at : 0);
    m_patches->setCellWidget(row, 0, box);
    if (m_patches->columnCount() == 3) {
        auto *u = new QSpinBox;
        u->setRange(1, pxs::core::device::kMaxUniverse);
        u->setValue(universe);
        m_patches->setCellWidget(row, 1, u);
        auto *s = new QSpinBox;
        s->setRange(1, pxs::core::device::kChannelCount);
        s->setValue(start);
        m_patches->setCellWidget(row, 2, s);
    }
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
            a.message = messageFrom(cell(2));
            a.number = cell(3).toInt();
            break;
        case Kind::OscQuery: break;
        }
        d.addresses.push_back(a);
    }
    d.patches.clear();
    for (int r = 0; r < m_patches->rowCount(); ++r) {
        auto *box = qobject_cast<QComboBox *>(m_patches->cellWidget(r, 0));
        if (!box || box->currentData().isNull()) continue;
        Patch p;
        p.endpoint = box->currentData().toULongLong();
        if (d.kind == Kind::Dmx) {
            if (auto *u = qobject_cast<QSpinBox *>(m_patches->cellWidget(r, 1))) p.universe = u->value();
            if (auto *s = qobject_cast<QSpinBox *>(m_patches->cellWidget(r, 2))) p.start = s->value();
        }
        d.patches.push_back(p);
    }
    const std::string problem = d.validate();
    if (!problem.empty()) {
        m_deviceProblem->setText(text(problem));
        m_deviceProblem->show();
        return;
    }
    m_deviceProblem->hide();
    m_d->set(d);
}

// ---- adding and removing

void DevicesPanel::addEndpoint(int kind, int direction)
{
    const auto fresh = core::defaultEndpoint(Kind(kind), Direction(direction));
    if (!fresh) return;
    const quint64 id = m_d->addEndpoint(*fresh);
    if (id) select(id);
}

void DevicesPanel::addOscQuery()
{
    bool ok = false;
    const QString address = QInputDialog::getText(this, QStringLiteral("OSCQuery server"), QStringLiteral("Host and HTTP port, as host:port"),
                                                  QLineEdit::Normal, QStringLiteral("127.0.0.1:8000"), &ok);
    if (!ok) return;
    const int colon = address.lastIndexOf(':');
    if (colon <= 0) return;
    const quint64 id = m_d->addOscQuery(address.left(colon), quint16(address.mid(colon + 1).toUShort()));
    if (id) select(id);
}

void DevicesPanel::addDevice(int kind)
{
    const quint64 id = m_d->add(Kind(kind));
    if (id) select(id);
}

void DevicesPanel::removeSelected()
{
    if (!m_selected) return;
    if (m_d->endpoint(m_selected)) m_d->removeEndpoint(m_selected);
    else m_d->remove(m_selected);
    m_selected = 0;
}

} // namespace pxs::devices
