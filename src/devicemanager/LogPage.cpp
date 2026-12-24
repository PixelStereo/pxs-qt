#include <pxs/devicemanager/LogPage.h>

#include <pxs/devicemanager/SideFrame.h>
#include <pxs/Theme.h>

#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTableView>
#include <QtMath>

#include <algorithm>
#include <cstddef>

namespace pxs::devicemanager {

QColor LogModel::channelColor(int channel)
{
    const pxs::Palette p = pxs::current();
    switch (channel) {
    case EventLog::OscIn:
    case EventLog::OscOut: return p.osc;
    case EventLog::MidiIn:
    case EventLog::MidiOut: return p.midi;
    case EventLog::DmxIn: return p.dmx;
    case EventLog::TimecodeIn: return p.timecode;
    case EventLog::Keyboard: return p.secondaryAccent;
    default: return p.muted;
    }
}

QVariant LogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size())) return {};
    const EventLog::Entry &e = m_rows[size_t(index.row())];
    if (role == Qt::DisplayRole) {
        if (index.column() == 0) return QDateTime::fromMSecsSinceEpoch(e.time).toString(QStringLiteral("HH:mm:ss.zzz"));
        if (index.column() == 1) return EventLog::channelName(e.channel);
        return e.message;
    }
    if (role == Qt::ForegroundRole && index.column() == 1) return channelColor(e.channel);
    return {};
}

QVariant LogModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || role != Qt::DisplayRole) return {};
    return section == 0 ? tr("Time") : section == 1 ? tr("Channel") : tr("Event");
}

bool LogModel::update(const std::vector<EventLog::Entry> &now)
{
    size_t gone = 0; // rows the ring let go: at the start
    while (gone < m_rows.size() && (now.empty() || m_rows[gone].seq < now.front().seq)) ++gone;
    if (gone) {
        beginRemoveRows({}, 0, int(gone) - 1);
        m_rows.erase(m_rows.begin(), m_rows.begin() + std::ptrdiff_t(gone));
        endRemoveRows();
    }
    const size_t kept = std::min(m_rows.size(), now.size());
    for (size_t k = 0; k < kept; ++k)
        if (m_rows[k].seq != now[k].seq) { // not what was expected (cleared…): all again
            beginResetModel();
            m_rows = now;
            endResetModel();
            return true;
        }
    if (now.size() <= m_rows.size()) return false;
    beginInsertRows({}, int(m_rows.size()), int(now.size()) - 1);
    m_rows.insert(m_rows.end(), now.begin() + std::ptrdiff_t(m_rows.size()), now.end());
    endInsertRows();
    return true;
}

namespace {

constexpr int kHeight = 30, kWay = 36;

// The settings of a protocol: a gear drawn with the palette's ink, so that it is sharp at any density
class GearButton : public QPushButton
{
public:
    using QPushButton::QPushButton;

protected:
    void paintEvent(QPaintEvent *e) override
    {
        QPushButton::paintEvent(e);
        const pxs::Palette pal = pxs::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(QRectF(rect()).center());
        p.setPen(QPen(!isEnabled() ? pal.border : underMouse() || isDown() ? pal.text : pal.muted, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        QPainterPath gear; // eight flat teeth around a ring
        constexpr int teeth = 8;
        constexpr double outer = 7.2, inner = 5.4, step = 360.0 / teeth;
        const auto at = [](double r, double degrees) { return QPointF(r * std::cos(qDegreesToRadians(degrees)), r * std::sin(qDegreesToRadians(degrees))); };
        gear.moveTo(at(inner, -0.36 * step));
        for (int i = 0; i < teeth; ++i) {
            const double a = i * step;
            gear.lineTo(at(outer, a - 0.18 * step));
            gear.lineTo(at(outer, a + 0.18 * step));
            gear.lineTo(at(inner, a + 0.36 * step));
            gear.lineTo(at(inner, a + 0.64 * step));
        }
        gear.closeSubpath();
        p.drawPath(gear);
        p.drawEllipse(QPointF(0, 0), 2.1, 2.1);
    }
};

// Full when the protocol is shown, a ring when it is hidden
QIcon dot(const QColor &colour, bool on)
{
    QPixmap pixmap(24, 24);
    pixmap.setDevicePixelRatio(2);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colour, 1.5));
    p.setBrush(on ? QBrush(colour) : QBrush(Qt::NoBrush));
    p.drawEllipse(QPointF(6, 6), 3.5, 3.5);
    return QIcon(pixmap);
}

} // namespace

LogPage::LogPage(Context &context, EventLog &log, QWidget *parent) : QWidget(parent), m_context(context), m_log(log)
{
    auto *table = new QWidget;
    auto *layout = new QVBoxLayout(table);
    layout->setContentsMargins(0, 0, 0, 0);
    m_view = new QTableView;
    m_model = new LogModel(this);
    m_view->setModel(m_model);
    // Wide enough for the longest of each, measured once: no row is measured as they come
    const auto wide = [this](const QString &longest) { return m_view->fontMetrics().horizontalAdvance(longest) + 2 * pxs::tokens::kSpaceL; };
    m_view->horizontalHeader()->resizeSection(0, wide(QStringLiteral("00:00:00.000")));
    m_view->horizontalHeader()->resizeSection(1, wide(QStringLiteral("MIDI OUT  MM")));
    m_view->horizontalHeader()->setStretchLastSection(true);
    m_view->verticalHeader()->hide();
    m_view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed); // no row measured: rows stay cheap
    m_view->verticalHeader()->setDefaultSectionSize(m_view->fontMetrics().height() + pxs::tokens::kSpaceXs);
    m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_view->setAlternatingRowColors(true);
    m_view->setWordWrap(false);
    layout->addWidget(m_view);

    auto *filters = sideFrame(this, table);
    m_protocols = {{QStringLiteral("OSC"), {EventLog::OscIn, EventLog::OscOut}},
                   {QStringLiteral("MIDI"), {EventLog::MidiIn, EventLog::MidiOut}},
                   {QStringLiteral("DMX"), {EventLog::DmxIn}},
                   {tr("Timecode"), {EventLog::TimecodeIn}},
                   {tr("Keyboard"), {EventLog::Keyboard}}};
    for (size_t i = 0; i < m_protocols.size(); ++i) {
        Protocol &p = m_protocols[i];
        const QString number = QString::number(p.channels.front());
        p.button = new QPushButton;
        p.button->setObjectName(QStringLiteral("filter") + number);
        p.button->setCheckable(true);
        p.gear = new GearButton;
        p.gear->setObjectName(QStringLiteral("filterGear") + number);
        p.gear->setToolTip(tr("%1 settings").arg(p.name));
        p.gear->setAccessibleName(p.gear->toolTip());
        static const char *const keys[] = {"osc", "midi", "dmx", "timecode", "keyboard"};
        for (QPushButton *part : {p.button, p.gear}) {
            part->setProperty("protocol", QLatin1String(keys[i]));
            part->setFocusPolicy(Qt::TabFocus); // no focus ring left behind by a click
        }
        p.button->setProperty("segment", QStringLiteral("first"));
        p.gear->setProperty("segment", QStringLiteral("last"));
        p.button->setFixedHeight(kHeight);
        p.gear->setFixedSize(kHeight + 2, kHeight);
        // IN and OUT, each switched where it is read. A protocol that only comes in has its OUT place left empty
        for (size_t k = 0; k < p.channels.size(); ++k) {
            const int c = p.channels[k];
            auto *way = new QPushButton(k == 0 ? tr("IN") : tr("OUT"));
            way->setObjectName((k == 0 ? QStringLiteral("filterIn") : QStringLiteral("filterOut")) + number);
            way->setCheckable(true);
            way->setProperty("protocol", QLatin1String(keys[i]));
            way->setProperty("segment", QStringLiteral("middle"));
            way->setFocusPolicy(Qt::TabFocus);
            way->setFixedSize(kWay, kHeight);
            way->setAccessibleName(p.name + QLatin1Char(' ') + way->text());
            connect(way, &QPushButton::clicked, this, [this, i, c](bool on) {
                m_log.setWanted(c, on);
                showState(m_protocols[i]);
            });
            p.ways.push_back(way);
        }
        connect(p.button, &QPushButton::clicked, this, [this, i](bool on) { setShown(i, on); });
        connect(p.gear, &QPushButton::clicked, this, [this, i] { openFilter(i); });
        showState(p);
        auto *row = new QHBoxLayout; // one control in two parts, sharing their contour
        row->setSpacing(0);
        row->addWidget(p.button, 1);
        for (QPushButton *way : p.ways) row->addWidget(way);
        if (p.ways.size() == 1) { // nothing of it is logged going out: its place is there, and says so
            auto *none = new QPushButton(QStringLiteral("\u2013"));
            none->setEnabled(false);
            none->setProperty("protocol", QLatin1String(keys[i]));
            none->setProperty("segment", QStringLiteral("middle"));
            none->setFixedSize(kWay, kHeight);
            p.none = none;
            row->addWidget(none);
        }
        row->addWidget(p.gear);
        if (p.channels.front() == EventLog::Keyboard) p.gear->setEnabled(false); // no device to choose
        filters->addLayout(row);
    }
    showKeys(false); // until showKeyboard()
    filters->addSpacing(pxs::tokens::kSpaceS);
    auto *clear = new QPushButton(tr("Clear"));
    filters->addWidget(clear);
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("caption"));
    m_status->setWordWrap(true);
    filters->addWidget(m_status);
    filters->addStretch(1);
    connect(clear, &QPushButton::clicked, this, [this] {
        m_log.clear();
        refresh();
    });

    m_timer.setInterval(100); // and only when the ring changed
    connect(&m_timer, &QTimer::timeout, this, &LogPage::refresh);
    m_timer.start();
}

void LogPage::showKeyboard() { showKeys(true); }

void LogPage::showKeys(bool on)
{
    m_protocols.back().button->setVisible(on);
    m_protocols.back().gear->setVisible(on);
    m_protocols.back().none->setVisible(on);
    for (QPushButton *way : m_protocols.back().ways) way->setVisible(on);
}

// Switched off, what was shown of it is remembered: switched on again, it comes back as it was
void LogPage::setShown(size_t protocol, bool on)
{
    Protocol &p = m_protocols[protocol];
    if (!on) {
        p.last.clear();
        for (const int c : p.channels)
            if (m_log.wants(c)) p.last.push_back(c);
    }
    for (const int c : on && !p.last.empty() ? p.last : p.channels) m_log.setWanted(c, on);
    showState(p);
}

// Outlined in the protocol's colour while something of it is shown (the theme reads "shown"); a direction shown alone is named
void LogPage::showState(const Protocol &p)
{
    std::vector<int> shown;
    for (const int c : p.channels)
        if (m_log.wants(c)) shown.push_back(c);
    const bool on = !shown.empty();
    const pxs::Palette pal = pxs::current();
    p.button->setChecked(on);
    p.button->setIcon(dot(on ? LogModel::channelColor(p.channels.front()) : pal.placeholder, on));
    p.button->setText(QStringLiteral(" ") + p.name);
    for (size_t k = 0; k < p.ways.size(); ++k) {
        QPushButton *way = p.ways[k];
        const bool wanted = m_log.wants(p.channels[k]);
        way->setChecked(wanted);
        way->setToolTip((wanted ? tr("Hide %1") : tr("Show %1")).arg(way->accessibleName()));
    }
    p.button->setToolTip((on ? tr("Hide %1") : tr("Show %1")).arg(p.name) + tr("\nHidden: not even recorded"));
    std::vector<QPushButton *> parts = p.ways;
    parts.push_back(p.button);
    if (p.none) parts.push_back(p.none);
    parts.push_back(p.gear);
    for (QPushButton *part : parts) {
        part->setProperty("shown", on);
        part->style()->unpolish(part); // the sheet reads the property again
        part->style()->polish(part);
    }
}

QStringList LogPage::devices(int channel) const
{
    QStringList names;
    for (const auto *d : m_context.devices.all()) {
        const bool of = channel == EventLog::OscIn ? d->kind == Kind::Osc || d->kind == Kind::OscQuery
                      : channel == EventLog::MidiIn ? d->kind == Kind::Midi
                      : channel == EventLog::DmxIn ? d->kind == Kind::Dmx
                      : channel == EventLog::TimecodeIn && d->kind == Kind::Timecode;
        if (of) names << QString::fromStdString(d->name);
    }
    return names;
}

void LogPage::openFilter(size_t protocol)
{
    const Protocol &p = m_protocols[protocol];
    auto *popup = new QFrame(p.gear, Qt::Popup);
    popup->setObjectName(QStringLiteral("filterPopup"));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    auto *column = new QVBoxLayout(popup);
    const int first = p.channels.front();
    const QStringList names = devices(first);
    auto *title = new QLabel(tr("%1 devices").arg(p.name));
    title->setProperty("role", QStringLiteral("kicker"));
    column->addWidget(title);
    if (names.isEmpty()) column->addWidget(new QLabel(tr("No device yet")));
    else {
        for (const QString &name : names + QStringList{QString()}) {
            auto *box = new QCheckBox(name.isEmpty() ? tr("Others") : name);
            box->setObjectName(QStringLiteral("filterDevice"));
            box->setChecked(m_log.sourceWanted(first, name));
            column->addWidget(box);
            connect(box, &QCheckBox::toggled, popup, [this, first, name](bool on) { m_log.setSourceWanted(first, name, on); });
        }
    }
    popup->adjustSize();
    popup->move(p.gear->mapToGlobal(QPoint(p.gear->width() - popup->width(), p.gear->height() + pxs::tokens::kSpaceXs)));
    popup->show();
}

void LogPage::refresh()
{
    const quint64 generation = m_log.generation();
    if (generation == m_seen) return;
    m_seen = generation;
    QScrollBar *bar = m_view->verticalScrollBar();
    const bool atEnd = bar->value() >= bar->maximum() - 2; // following the end (or nothing to scroll yet)
    const QPersistentModelIndex top =
        m_model->index(m_view->rowAt(0), 0); // read further up: it stays where it is as the oldest lines leave
    const bool added = m_model->update(m_log.entries());
    if (atEnd) {
        if (added) m_view->scrollToBottom();
    } else if (top.isValid()) {
        m_view->scrollTo(top, QAbstractItemView::PositionAtTop);
    } else {
        m_view->scrollToTop();
    }
    const EventLog::Counters c = m_log.counters();
    QStringList info;
    if (c.discarded) info << tr("%1 over the rate, not kept").arg(c.discarded);
    if (c.overwritten) info << tr("%1 older lines out").arg(c.overwritten);
    m_status->setText(info.join(QStringLiteral(" · ")));
}

} // namespace pxs::devicemanager
