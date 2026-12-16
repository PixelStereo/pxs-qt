#include <pxs/devicemanager/LogPage.h>

#include <pxs/devicemanager/SideFrame.h>
#include <pxs/Theme.h>

#include <QCheckBox>
#include <QDateTime>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QTableView>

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
        p.button = new QPushButton(p.name + QStringLiteral("  ▾"));
        p.button->setObjectName(QStringLiteral("filter") + QString::number(p.channels.front()));
        p.button->setToolTip(tr("What of %1 is shown (hidden: not even recorded)").arg(p.name));
        connect(p.button, &QPushButton::clicked, this, [this, i] { openFilter(i); });
        showState(p);
        filters->addWidget(p.button);
    }
    m_protocols.back().button->hide(); // until showKeyboard()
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

void LogPage::showKeyboard() { m_protocols.back().button->show(); }

// Outlined in the protocol's colour while something of it is shown
void LogPage::showState(const Protocol &p)
{
    bool on = false;
    for (const int c : p.channels) on = on || m_log.wants(c);
    p.button->setStyleSheet(QStringLiteral("QPushButton { background:transparent; border:1px solid %1; border-radius:%2px; }")
                                .arg(on ? LogModel::channelColor(p.channels.front()).name() : pxs::current().border.name())
                                .arg(pxs::tokens::kRadiusM));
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
    auto *popup = new QFrame(p.button, Qt::Popup);
    popup->setObjectName(QStringLiteral("filterPopup"));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    auto *column = new QVBoxLayout(popup);
    const bool both = p.channels.size() > 1;
    for (size_t k = 0; k < p.channels.size(); ++k) {
        const int c = p.channels[k];
        auto *box = new QCheckBox(!both ? tr("Show") : k == 0 ? tr("In") : tr("Out"));
        box->setChecked(m_log.wants(c));
        column->addWidget(box);
        connect(box, &QCheckBox::toggled, popup, [this, c, protocol](bool on) {
            m_log.setWanted(c, on);
            showState(m_protocols[protocol]);
        });
    }
    const int first = p.channels.front();
    const QStringList names = devices(first);
    if (!names.isEmpty()) {
        auto *line = new QFrame;
        line->setFrameShape(QFrame::HLine);
        column->addWidget(line);
        for (const QString &name : names + QStringList{QString()}) {
            auto *box = new QCheckBox(name.isEmpty() ? tr("Others") : name);
            box->setObjectName(QStringLiteral("filterDevice"));
            box->setChecked(m_log.sourceWanted(first, name));
            column->addWidget(box);
            connect(box, &QCheckBox::toggled, popup, [this, first, name](bool on) { m_log.setSourceWanted(first, name, on); });
        }
    }
    popup->adjustSize();
    popup->move(p.button->mapToGlobal(QPoint(0, p.button->height())));
    popup->show();
}

void LogPage::refresh()
{
    const quint64 generation = m_log.generation();
    if (generation == m_seen) return;
    m_seen = generation;
    QScrollBar *bar = m_view->verticalScrollBar();
    const bool atEnd = bar->value() >= bar->maximum() - 2; // following the end (or nothing to scroll yet)
    if (m_model->update(m_log.entries()) && atEnd) m_view->scrollToBottom();
    const EventLog::Counters c = m_log.counters();
    QStringList info;
    if (c.discarded) info << tr("%1 over the rate, not kept").arg(c.discarded);
    if (c.overwritten) info << tr("%1 older lines out").arg(c.overwritten);
    m_status->setText(info.join(QStringLiteral(" · ")));
}

} // namespace pxs::devicemanager
