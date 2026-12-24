#include <QMessageBox>
#include <pxs/Convert.h>
#include <pxs/core/sequence/simplify.h>
#include <pxs/LibraryRail.h>
#include <pxs/StepClipboard.h>
#include <pxs/core/sequence/edit.h>
#include <QCoreApplication>
#include <pxs/Theme.h>
#include <pxs/Popup.h>
#include "pxs/SequenceView.h"
#include <pxs/PresetView.h>
#include <QDialog>
#include <QFormLayout>
#include <QMimeData>
#include <QTreeWidget>

#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTimer>
#include <QUndoCommand>
#include <QUndoStack>
#include <QToolButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>
#include <map>
#include <iterator>
#include <set>
#include <vector>

namespace pxs::sequenceview {

namespace {

enum Column { TextColumn = 0, PreWaitColumn, ActionColumn, TimelineColumn, ValueColumn, PostWaitColumn, NextColumn, ColumnCount };

// The step GO plays, the one played, and the times of a step on its way
inline QColor kStandby() { return pxs::current().bad; }
inline QColor kPlayed() { return pxs::current().live; }
inline QColor kPreWait() { return pxs::current().warn; }
inline QColor kAction() { return pxs::current().live; }
const QColor kPostWait(86, 156, 230);

// What a step does to a timeline, in the order of pxs::core::timeline::Action
const QStringList kActions = {QStringLiteral("Play"), QStringLiteral("Pause"),     QStringLiteral("Stop"), QStringLiteral("Rewind"),
                              QStringLiteral("Seek"), QStringLiteral("Loop mode"), QStringLiteral("Speed")};

constexpr int kCellDecimals = 2, kFieldDecimals = 3; // the times in the list, and in the inspector
constexpr int kFractionRole = Qt::UserRole + 1; // how far a time of a step on its way is: 0..1 (absent: not on its way)

// Where a step on its way is in each of its times: -1 not there yet, 0..1 on the way, 1 over
struct Phases {
    double pre = -1, action = -1, post = -1;
};
Phases phasesOf(const Sequencer::Run &r)
{
    Phases ph;
    auto frac = [](double e, double len) { return len > 0 ? std::clamp(e / len, 0.0, 1.0) : (e >= 0 ? 1.0 : 0.0); };
    ph.pre = r.preWait > 0 ? frac(r.elapsed, r.preWait) : -1;
    if (r.fired) ph.action = std::isfinite(r.duration) ? frac(r.elapsed - r.preWait, r.duration) : 0.5;
    const double at = r.continueAt();
    if (at >= 0 && r.fired && r.elapsed >= at - r.postWait) ph.post = frac(r.elapsed - (at - r.postWait), r.postWait);
    return ph;
}

// A time as a field with this many decimals shows it: what differs only beyond them was not edited
bool sameShown(double a, double b, int decimals)
{
    const double scale = std::pow(10.0, decimals);
    return std::round(a * scale) == std::round(b * scale);
}

// The times as numbers to edit, and as bars that fill while a step is on its way; Then as a badge, GO or AUTO
class StepDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QString displayText(const QVariant &value, const QLocale &) const override
    {
        return value.typeId() == QMetaType::Double ? SequenceView::seconds(value.toDouble()) : value.toString();
    }
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        if (idx.column() != PreWaitColumn && idx.column() != PostWaitColumn && idx.column() != ValueColumn)
            return QStyledItemDelegate::createEditor(parent, opt, idx);
        auto *box = new QDoubleSpinBox(parent);
        box->setRange(0, 3600);
        box->setDecimals(kCellDecimals);
        box->setSingleStep(0.1);
        box->setButtonSymbols(QAbstractSpinBox::NoButtons);
        return box;
    }
    // The view gives the value again each time a cell is marked, many times a second in a step on its way: what is typed stays
    void setEditorData(QWidget *e, const QModelIndex &idx) const override
    {
        const QVariant value = idx.data(Qt::EditRole);
        const auto *line = qobject_cast<QLineEdit *>(e) ? qobject_cast<QLineEdit *>(e) : e->findChild<QLineEdit *>();
        if (e->property("given") == value || (line && line->isModified())) return;
        e->setProperty("given", value);
        if (auto *box = qobject_cast<QDoubleSpinBox *>(e)) box->setValue(idx.data(Qt::EditRole).toDouble());
        else QStyledItemDelegate::setEditorData(e, idx);
    }
    void setModelData(QWidget *e, QAbstractItemModel *m, const QModelIndex &idx) const override
    {
        const auto *box = qobject_cast<QDoubleSpinBox *>(e);
        if (!box) QStyledItemDelegate::setModelData(e, m, idx);
        else if (!sameShown(box->value(), idx.data(Qt::EditRole).toDouble(), kCellDecimals)) m->setData(idx, box->value(), Qt::EditRole);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        if (idx.column() == NextColumn) { // the badge
            const bool autoFollow = idx.data(Qt::UserRole).toBool();
            const QColor ink = autoFollow ? pxs::current().link : pxs::current().secondaryAccent;
            QColor fill = ink, edge = ink;
            fill.setAlphaF(.12f);
            edge.setAlphaF(.6f);
            const QRectF r = QRectF(opt.rect).adjusted(8, 6, -8, -6);
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(QPen(edge, 1));
            p->setBrush(fill);
            p->drawRoundedRect(r, 3, 3);
            QFont f = opt.font;
            f.setBold(true);
            p->setFont(f);
            p->setPen(ink);
            p->drawText(r, Qt::AlignCenter, autoFollow ? QStringLiteral("AUTO") : QStringLiteral("GO"));
            p->restore();
            return;
        }
        const QVariant fraction = idx.data(kFractionRole);
        if (fraction.isValid()) { // a time on its way: the part gone by, in its colour
            QColor c = idx.column() == PreWaitColumn ? kPreWait() : idx.column() == PostWaitColumn ? kPostWait : kAction();
            c.setAlphaF(.32f);
            QRect r = opt.rect.adjusted(1, 1, -1, -1);
            r.setWidth(int(r.width() * std::clamp(fraction.toDouble(), 0.0, 1.0)));
            p->fillRect(r, c);
        }
        QStyledItemDelegate::paint(p, opt, idx);
    }
};

QTableWidgetItem *timeItem(double v, bool editable = true)
{
    auto *item = new QTableWidgetItem;
    item->setData(Qt::EditRole, v);
    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    if (!editable) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

} // namespace

QString SequenceView::seconds(double t)
{
    if (!std::isfinite(t)) return QStringLiteral("∞");
    t = std::max(0.0, t);
    if (t < 60) return QString::number(t, 'f', 1);
    const int m = int(t / 60);
    return QStringLiteral("%1:%2").arg(m).arg(t - m * 60, 4, 'f', 1, QLatin1Char('0'));
}

SequenceView::SequenceView(Sequencer &sequencer, SequenceViewHost *host, QUndoStack *undo, QWidget *parent)
    : QWidget(parent), m_seq(sequencer), m_host(host), m_undo(undo)
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, pxs::tokens::kSpaceS, 0, 0);
    outer->setSpacing(pxs::tokens::kSpaceM);

    // The transport: GO, the step on standby, GO BACK, Stop, Stop all
    auto *top = new QHBoxLayout;
    top->setSpacing(pxs::tokens::kSpaceS);
    m_go = new QPushButton(QCoreApplication::translate("pxs", "GO"));
    m_go->setObjectName(QStringLiteral("go"));
    m_go->setToolTip(QCoreApplication::translate("pxs", "Plays the step on standby (space bar)"));
    m_go->setMinimumSize(54, 36);
    m_go->setProperty("tone", "ok");
    top->addWidget(m_go);
    auto *standby = new QVBoxLayout;
    auto *standbyTitle = new QLabel(QCoreApplication::translate("pxs", "STANDBY"));
    standbyTitle->setStyleSheet(pxs::resolve(QStringLiteral("color: @muted; font-weight: 500;"), pxs::current()));
    m_next = new QLabel;
    m_next->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_next->setWordWrap(true);
    m_next->setStyleSheet(QStringLiteral("font-weight: 600;"));
    m_state = new QLabel;
    m_state->setObjectName(QStringLiteral("caption"));
    standby->addWidget(standbyTitle);
    standby->addWidget(m_next);
    standby->addWidget(m_state);
    top->addLayout(standby, 1);
    auto *back = new QPushButton(QCoreApplication::translate("pxs", "◀  GO BACK"));
    back->setToolTip(QCoreApplication::translate("pxs", "The step before, at once"));
    auto *stop = new QPushButton(QCoreApplication::translate("pxs", "Stop"));
    stop->setToolTip(QCoreApplication::translate("pxs", "The waits and follows on their way stopped; what plays goes on"));
    auto *stopAll = new QPushButton(QCoreApplication::translate("pxs", "■  Stop all"));
    stopAll->setToolTip(QCoreApplication::translate("pxs", "Every wait and follow, and every timeline, stopped (Escape)"));
    stopAll->setProperty("tone", "bad");
    top->addWidget(back);
    top->addWidget(stop);
    top->addWidget(stopAll);
    outer->addLayout(top);

    m_table = new QTableWidget(0, ColumnCount);
    m_table->setObjectName(QStringLiteral("sequenceSteps"));
    m_table->setItemDelegate(new StepDelegate(m_table));
    m_table->setHorizontalHeaderLabels({QStringLiteral("Step"), QStringLiteral("Pre-wait"), QStringLiteral("Does"), QStringLiteral("Target"),
                                        QStringLiteral("Value"), QStringLiteral("Post-wait"), QStringLiteral("Then")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->horizontalHeader()->setCascadingSectionResizes(false);
    for (const auto &[c, w] : std::initializer_list<std::pair<int, int>>{
             {TextColumn, 112}, {PreWaitColumn, 66}, {ActionColumn, 80}, {TimelineColumn, 108},
             {ValueColumn, 58}, {PostWaitColumn, 66}, {NextColumn, 53}})
        m_table->setColumnWidth(c, w);
    m_table->horizontalHeaderItem(NextColumn)->setToolTip(QCoreApplication::translate("pxs", "GO: the next step waits for GO. AUTO: it follows once this one's "
                                                                         "action and post-wait are over. Double-click to flip"));
    m_table->verticalHeader()->setDefaultSectionSize(34);
    m_table->verticalHeader()->setToolTip(QCoreApplication::translate("pxs", "Double-click: play this step. Right-click: Load as Next"));
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setDragEnabled(true);
    m_table->setAcceptDrops(true);
    m_table->viewport()->setAcceptDrops(true);
    m_table->setDragDropMode(QAbstractItemView::DragDrop);
    m_table->setDropIndicatorShown(false);
    m_table->viewport()->installEventFilter(this);

    m_dropLine = new QFrame(m_table->viewport());
    m_dropLine->setObjectName(QStringLiteral("stepDropLine"));
    m_dropLine->setStyleSheet(pxs::resolve(QStringLiteral("background:@focus;"), pxs::current()));
    m_dropLine->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_dropLine->hide();

    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int clicked = m_table->rowAt(pos.y());
        if (clicked < 0 || clicked >= int(m_shown.steps.size())) return;
        // The steps may change while the menu is open: what is chosen is for the step clicked, wherever it is by then
        const auto onStep = [this, list = m_renderedSequence, id = m_shown.steps[size_t(clicked)].runtimeId](auto act) {
            return [this, list, id, act] {
                if (m_seq.sequenceId(m_seq.current()) != list) return;
                const auto steps = sequence().steps;
                const auto at = std::find_if(steps.begin(), steps.end(), [id](const auto &step) { return step.runtimeId == id; });
                if (at != steps.end()) act(int(at - steps.begin()));
            };
        };
        const Popup<QMenu> popup(this);
        QMenu &menu = *popup;
        menu.addAction(QCoreApplication::translate("pxs", "Inspect Step…"), this, onStep([this](int row) { inspectStep(row); }));
        auto *load = menu.addAction(QCoreApplication::translate("pxs", "Load as Next"), this, onStep([this](int row) {
            m_seq.loadAsNext(std::max(0, m_seq.current()), row);
            refresh();
        }));
        load->setToolTip(QCoreApplication::translate("pxs", "GO plays this step next"));
        menu.addAction(QCoreApplication::translate("pxs", "Play this step"), this, onStep([this](int row) { m_seq.goTo(row); }));
        menu.addSeparator();
        menu.addAction(QCoreApplication::translate("pxs", "Duplicate step"), this, onStep([this](int row) {
            Sequencer::Sequence s = sequence();
            Sequencer::Step copy = s.steps[size_t(row)];
            copy.runtimeId = 0;
            s.steps.insert(s.steps.begin() + row + 1, copy);
            apply(s, QStringLiteral("Duplicate Step"));
            m_table->selectRow(row + 1);
        }));
        menu.addAction(QCoreApplication::translate("pxs", "Delete step"), this, onStep([this](int row) {
            Sequencer::Sequence s = sequence();
            s.steps.erase(s.steps.begin() + row);
            apply(s, QStringLiteral("Remove Step"));
        }));
        menu.exec(m_table->viewport()->mapToGlobal(pos));
    });

    outer->addWidget(m_table, 1);

    const auto selectedRows = [this] {
        QList<int> rows;
        for (const auto &row : m_table->selectionModel()->selectedRows()) rows.append(row.row());
        std::sort(rows.begin(), rows.end());
        return rows;
    };
    const auto editSelection = [this, selectedRows](const QString &operation) {
        auto after = sequence();
        const auto rows = selectedRows();
        const int position = rows.isEmpty() ? int(after.steps.size()) : rows.back() + 1;
        if (operation == "paste") {
            bool foreign = false;
            auto steps = readSteps(m_seq.documentToken(), &foreign);
            if (foreign) {
                tell(this, tr("Paste cues"), tr("Copy cues from this document to preserve asset references."));
                return;
            }
            if (steps.empty()) return;
            for (auto &step : steps) step.folder = 0;
            after.steps.insert(after.steps.begin() + position, steps.begin(), steps.end());
        } else {
            if (rows.isEmpty()) return;
            if (operation == "group") {
                if (rows.back() - rows.front() + 1 != rows.size()
                    || !core::sequence::groupTogether(after, rows.front(), rows.back())) return;
            } else if (operation == "one-go-each") {
                if (rows.back() - rows.front() + 1 != rows.size()) return;
                const auto folder = core::sequence::newFolderId(after);
                if (rows.size() == 1 && !after.steps[size_t(rows.front())].actions.empty()) {
                    if (!core::sequence::splitGroup(after, rows.front(), folder)) return;
                } else {
                    for (int row : rows) {
                        auto &step = after.steps[size_t(row)];
                        if (!step.actions.empty()) return;
                        step.folder = folder;
                        step.next = Sequencer::Continue::Wait;
                    }
                    core::sequence::normalizeFolders(after);
                }
            } else if (operation == "ungroup") {
                if (rows.size() != 1) return;
                const auto folder = after.steps[size_t(rows.front())].folder;
                if (folder && after.steps[size_t(rows.front())].actions.empty()) {
                    const auto [first, last] = core::sequence::folderRange(after, rows.front());
                    for (int row = first; row <= last; ++row) after.steps[size_t(row)].folder = 0;
                    core::sequence::normalizeFolders(after);
                } else if (!core::sequence::splitGroup(after, rows.front())) return;
            } else {
                std::vector<Sequencer::Step> selected;
                for (int row : rows) selected.push_back(after.steps[size_t(row)]);
                if (operation == "copy") { copySteps(selected, m_seq.documentToken()); return; }
                if (operation == "cut") {
                    if (!copySteps(selected, m_seq.documentToken())) return;
                    for (auto row = rows.crbegin(); row != rows.crend(); ++row)
                        after.steps.erase(after.steps.begin() + *row);
                } else {
                    auto copies = core::sequence::duplicateSteps(selected);
                    after.steps.insert(after.steps.begin() + position, copies.begin(), copies.end());
                }
            }
        }
        apply(after, QStringLiteral("Edit sequence cues"));
    };
    auto *editMenu = new QMenu(this);
    auto *editCues = new QToolButton(this);
    editCues->setText(QStringLiteral("Edit cues"));
    editCues->setPopupMode(QToolButton::InstantPopup);
    editCues->setMenu(editMenu);
    top->insertWidget(2, editCues);
    auto *inspect = new QPushButton(QCoreApplication::translate("pxs", "Inspect step…"));
    inspect->setObjectName(QStringLiteral("inspectStep"));
    inspect->setEnabled(false);
    connect(m_table, &QTableWidget::currentCellChanged, inspect, [inspect](int row) { inspect->setEnabled(row >= 0); });
    connect(inspect, &QPushButton::clicked, this, [this] { inspectStep(m_table->currentRow()); });
    top->insertWidget(3, inspect);
    for (const auto &[title, operation] : {std::pair{"Copy", "copy"}, {"Cut", "cut"}, {"Paste", "paste"},
                                          {"Duplicate", "duplicate"}, {"Group together", "group"},
                                          {"Group one GO each", "one-go-each"}, {"Ungroup", "ungroup"}}) {
        editMenu->addAction(QString::fromLatin1(title), this, [editSelection, operation] {
            editSelection(QString::fromLatin1(operation));
        });
    }
    for (const auto &[key, operation] : {std::pair{QKeySequence::Copy, "copy"}, {QKeySequence::Cut, "cut"},
                                        {QKeySequence::Paste, "paste"}}) {
        auto *shortcut = new QShortcut(QKeySequence(key), m_table);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, editSelection, operation] {
            if (!typing()) editSelection(QString::fromLatin1(operation));
        });
    }

    connect(m_go, &QPushButton::clicked, this, [this] { m_seq.go(); });
    connect(back, &QPushButton::clicked, this, [this] { m_seq.back(); });
    connect(stop, &QPushButton::clicked, this, [this] { m_seq.stop(); });
    connect(stopAll, &QPushButton::clicked, this, [this] {
        if (m_host) m_host->stopAll(m_seq);
        else m_seq.stopAll();
    });
    auto *space = new QShortcut(QKeySequence(Qt::Key_Space), this);
    space->setContext(Qt::WidgetWithChildrenShortcut);
    connect(space, &QShortcut::activated, this, [this] {
        if (!typing()) m_seq.go();
    });
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this, stopAll] {
        if (!typing()) stopAll->click();
    });
    auto *remove = new QShortcut(QKeySequence::Delete, m_table);
    remove->setContext(Qt::WidgetWithChildrenShortcut); // not a Delete pressed elsewhere in the window
    connect(remove, &QShortcut::activated, this, [this, selectedRows] {
        if (typing()) return;
        const auto rows = selectedRows();
        Sequencer::Sequence s = sequence();
        if (rows.isEmpty() || rows.back() >= int(s.steps.size())) return;
        for (auto row = rows.crbegin(); row != rows.crend(); ++row) s.steps.erase(s.steps.begin() + *row);
        apply(s, rows.size() > 1 ? QStringLiteral("Remove Steps") : QStringLiteral("Remove Step"));
    });
    connect(m_table->verticalHeader(), &QHeaderView::sectionDoubleClicked, this, [this](int row) { m_seq.goTo(row); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column != NextColumn) return;
        Sequencer::Sequence s = sequence();
        if (row >= int(s.steps.size())) return;
        auto &next = s.steps[size_t(row)].next;
        next = next == Sequencer::Continue::AutoFollow ? Sequencer::Continue::Wait : Sequencer::Continue::AutoFollow;
        apply(s, next == Sequencer::Continue::AutoFollow ? QStringLiteral("Auto Follow") : QStringLiteral("Wait for GO"));
    });
    connect(m_table, &QTableWidget::itemChanged, this, [this] {
        if (!m_filling) QTimer::singleShot(0, this, [this] { store(); }); // not from inside the item's own change
    });

    connect(m_table->itemDelegate(), &QAbstractItemDelegate::closeEditor, this, [this] {
        QTimer::singleShot(0, this, [this] { // what changed elsewhere meanwhile is shown once the cell is left
            if (m_stale && !editingCell()) rebuild();
        });
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int row, int, int previousRow, int) {
        if (row != previousRow) scheduleInspectorUpdate();
    });
    // Clicking the current row brings its inspector back after selecting another panel.
    connect(m_table, &QTableWidget::cellClicked, this, [this] { scheduleInspectorUpdate(); });
    connect(&m_seq, &Sequencer::changed, this, [this] { rebuild(); });
    connect(&m_seq, &Sequencer::positionChanged, this, [this] { refresh(); });
    m_poll = new QTimer(this);
    m_poll->setObjectName(QStringLiteral("sequenceProgress"));
    m_poll->setInterval(50);
    connect(m_poll, &QTimer::timeout, this, [this] { refresh(); });
    rebuild();
}

Sequencer::Sequence SequenceView::sequence() const
{
    return m_seq.sequence(std::max(0, m_seq.current()));
}

bool SequenceView::typing() const
{
    const QWidget *focus = QApplication::focusWidget();
    return qobject_cast<const QLineEdit *>(focus) || qobject_cast<const QAbstractSpinBox *>(focus) || qobject_cast<const QComboBox *>(focus);
}

bool SequenceView::editingCell() const
{
    const QWidget *focus = QApplication::focusWidget();
    return typing() && !qobject_cast<const QComboBox *>(focus) && m_table->isAncestorOf(focus);
}

void SequenceView::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void SequenceView::hideEvent(QHideEvent *event)
{
    m_poll->stop();
    QWidget::hideEvent(event);
}

void SequenceView::fillStepColumn(bool fill)
{
    m_table->horizontalHeader()->setSectionResizeMode(TextColumn, fill ? QHeaderView::Stretch : QHeaderView::Interactive);
}

void SequenceView::rebuild()
{
    m_refreshAll = true;
    const auto selected = m_seq.sequenceId(m_seq.current());
    if (selected == m_renderedSequence && editingCell()
        && m_table->rowCount() == int(sequence().steps.size())) { // keep the cell editor in the current sequence
        m_stale = true;
        refresh();
        return;
    }
    m_renderedSequence = selected;
    m_filling = true;
    m_stale = false;
    const Sequencer::Sequence s = sequence();
    m_shown = s;
    // A choice that has the keyboard keeps it, in the cell made again
    int focusRow = -1, focusColumn = -1;
    if (const QWidget *focus = QApplication::focusWidget())
        for (int row = 0; row < m_table->rowCount(); ++row)
            for (int column : {ActionColumn, TimelineColumn})
                if (m_table->cellWidget(row, column) == focus) focusRow = row, focusColumn = column;
    const auto timelines = m_host ? m_host->timelines() : std::vector<std::pair<quint64, QString>>{};
    m_table->setRowCount(int(s.steps.size()));
    for (int row = 0; row < int(s.steps.size()); ++row) {
        const Sequencer::Step &st = s.steps[size_t(row)];
        const bool group = !st.actions.empty();
        m_table->setItem(row, TextColumn, new QTableWidgetItem(QString::fromStdString(st.description)));
        m_table->setItem(row, PreWaitColumn, timeItem(st.preWait));
        m_table->setItem(row, PostWaitColumn, timeItem(st.postWait));
        const bool valued = !group && (st.action == pxs::core::timeline::Action::Seek || st.action == pxs::core::timeline::Action::Speed);
        auto *value = timeItem(st.action == pxs::core::timeline::Action::Speed ? st.speed : st.seekTime, valued);
        if (!valued) value->setText(QString());
        m_table->setItem(row, ValueColumn, value);
        auto *next = new QTableWidgetItem;
        next->setData(Qt::UserRole, st.next == Sequencer::Continue::AutoFollow);
        next->setFlags(next->flags() & ~Qt::ItemIsEditable);
        m_table->setItem(row, NextColumn, next);

        auto *action = new QComboBox;
        auto *timeline = new QComboBox;
        if (st.preset && !group) {
            const auto *preset = m_host ? m_host->preset(st.preset) : nullptr;
            const double seconds = preset ? preset->resolved(st.presetOverrides, st.fade.seconds, st.fade.curve).duration() : 0;
            action->addItem(seconds > 0 ? QStringLiteral("Fade %1 s").arg(seconds) : QStringLiteral("Recall"));
            action->setEnabled(false);
            timeline->addItem(preset ? QString::fromStdString(preset->name) : QStringLiteral("Missing preset"));
            timeline->setEnabled(false);
        } else if (st.snapshot && !group) {
            action->addItem(QStringLiteral("Recall"));
            action->setEnabled(false);
            const auto name = m_host ? m_host->snapshotName(st.snapshot) : QString();
            timeline->addItem(name.isEmpty() ? QString::fromStdString(st.description) : name);
            timeline->setEnabled(false);
        } else if (group) { // several actions (a group): shown, not edited here
            action->addItem(QStringLiteral("%1 actions").arg(st.actions.size()));
            action->setEnabled(false);
            timeline->addItem(QStringLiteral("—"));
            timeline->setEnabled(false);
        } else {
            action->addItems(kActions);
            action->setCurrentIndex(std::clamp(int(st.action), 0, int(kActions.size()) - 1));
            timeline->addItem(QStringLiteral("—"), QVariant::fromValue<qulonglong>(0));
            for (const auto &[id, name] : timelines) timeline->addItem(name, QVariant::fromValue<qulonglong>(id));
            timeline->setCurrentIndex(std::max(0, timeline->findData(QVariant::fromValue<qulonglong>(st.timeline))));
            // What the row says, which may be less than the cue does (a timeline that is not there): not an edit
            m_shown.steps[size_t(row)].action = core::timeline::Action(action->currentIndex());
            m_shown.steps[size_t(row)].timeline = timeline->currentData().toULongLong();
            connect(action, &QComboBox::currentIndexChanged, this, [this] { QTimer::singleShot(0, this, [this] { store(); }); });
            connect(timeline, &QComboBox::currentIndexChanged, this, [this] { QTimer::singleShot(0, this, [this] { store(); }); });
        }
        m_table->setCellWidget(row, ActionColumn, action);
        m_table->setCellWidget(row, TimelineColumn, timeline);
    }
    if (QWidget *focus = m_table->cellWidget(focusRow, focusColumn)) focus->setFocus();
    m_filling = false;
    refresh();
}

void SequenceView::refresh()
{
    const auto &steps = m_seq.sequence(std::max(0, m_seq.current())).steps;
    const auto count = steps.size();
    const int next = m_seq.next(), played = m_seq.position();
    const auto title = [this](const Sequencer::Step &cue) {
        if (cue.description.empty() && cue.preset && m_host)
            if (const auto *item = m_host->preset(cue.preset)) return QString::fromStdString(item->name);
        return QString::fromStdString(cue.description);
    };
    const QString nextText = next >= 0 && next < int(count)
        ? QStringLiteral("%1   %2").arg(next + 1).arg(title(steps[size_t(next)]))
        : QStringLiteral("— end of the sequence —");
    const auto runs = m_seq.runs();
    if (runs.empty() || !isVisible()) m_poll->stop();
    else if (!m_poll->isActive()) m_poll->start();
    std::map<int, Phases> phases;
    std::set<int> current{next, played};
    for (const auto &r : runs) {
        phases[r.step] = phasesOf(r);
        current.insert(r.step);
    }
    // Clear the last progress marks even when all runs just ended.
    auto dirty = std::move(m_previousRows);
    dirty.insert(current.begin(), current.end());
    m_previousRows = std::move(current);
    const QSignalBlocker block(m_table);
    const auto refreshRow = [&](int row) {
        if (row < 0 || row >= m_table->rowCount()) return;
        auto *head = m_table->verticalHeaderItem(row);
        if (!head) {
            head = new QTableWidgetItem;
            m_table->setVerticalHeaderItem(row, head);
        }
        head->setText(row == next ? QStringLiteral("▶ %1").arg(row + 1) : QString::number(row + 1));
        head->setForeground(row == next ? kStandby() : row == played ? kPlayed() : pxs::current().muted);
        if (QTableWidgetItem *text = m_table->item(row, TextColumn)) {
            QFont f = text->font();
            f.setBold(row == next);
            text->setFont(f);
            text->setForeground(row == next ? kStandby() : row == played ? kPlayed() : pxs::current().text);
        }
        const auto ph = phases.find(row);
        const auto mark = [&](int column, double fraction) {
            if (QTableWidgetItem *item = m_table->item(row, column))
                item->setData(kFractionRole, ph != phases.end() && fraction >= 0 ? QVariant(fraction) : QVariant());
        };
        mark(PreWaitColumn, ph != phases.end() ? ph->second.pre : -1);
        mark(TextColumn, ph != phases.end() ? ph->second.action : -1);
        mark(PostWaitColumn, ph != phases.end() ? ph->second.post : -1);
    };
    if (m_refreshAll) {
        m_refreshAll = false;
        for (int row = 0; row < m_table->rowCount(); ++row) refreshRow(row);
    } else {
        for (int row : dirty) refreshRow(row);
    }
    m_go->setEnabled(next >= 0);
    m_next->setText(nextText);
    QString state = QStringLiteral("%1 step(s)").arg(count);
    if (!phases.empty()) {
        const auto &r = runs.back();
        const char *phase = r.elapsed < r.preWait ? "pre-wait" : !std::isfinite(r.duration) || r.elapsed < r.preWait + r.duration ? "action" : "post-wait";
        state = QStringLiteral("step %1 · %2 · %3").arg(r.step + 1).arg(QString::fromLatin1(phase), seconds(r.elapsed));
    }
    m_state->setText(state);
}

void SequenceView::store()
{
    if (m_filling) return;
    if (m_renderedSequence != m_seq.sequenceId(m_seq.current())) return rebuild(); // the rows are another sequence's
    using Action = core::timeline::Action;
    Sequencer::Sequence s = sequence();
    for (int row = 0; row < m_table->rowCount() && row < int(m_shown.steps.size()); ++row) {
        Sequencer::Step &shown = m_shown.steps[size_t(row)];
        const auto found = std::find_if(s.steps.begin(), s.steps.end(), [&](const auto &step) { return step.runtimeId == shown.runtimeId; });
        // Only what was edited here is written: the rest may have changed elsewhere meanwhile
        const auto take = [&](auto member, const auto &value) {
            if (shown.*member == value) return;
            shown.*member = value;
            if (found != s.steps.end()) (*found).*member = value;
        };
        const auto number = [&](int column, double Sequencer::Step::*member) {
            if (const QTableWidgetItem *item = m_table->item(row, column)) take(member, item->data(Qt::EditRole).toDouble());
        };
        if (const QTableWidgetItem *text = m_table->item(row, TextColumn)) take(&Sequencer::Step::description, text->text().toStdString());
        number(PreWaitColumn, &Sequencer::Step::preWait);
        number(PostWaitColumn, &Sequencer::Step::postWait);
        if (!shown.actions.empty() || shown.preset || shown.snapshot) continue; // a group: its actions as they are
        const Action was = shown.action;
        if (auto *action = qobject_cast<QComboBox *>(m_table->cellWidget(row, ActionColumn))) take(&Sequencer::Step::action, Action(action->currentIndex()));
        if (auto *timeline = qobject_cast<QComboBox *>(m_table->cellWidget(row, TimelineColumn))) take(&Sequencer::Step::timeline, timeline->currentData().toULongLong());
        if (shown.action != was) continue; // the value shown is still the other action's
        if (was == Action::Speed) number(ValueColumn, &Sequencer::Step::speed);
        if (was == Action::Seek) number(ValueColumn, &Sequencer::Step::seekTime);
    }
    apply(s, QStringLiteral("Edit Step"));
    if (m_stale && !editingCell()) rebuild();
}

void SequenceView::apply(Sequencer::Sequence after, const QString &text)
{
    core::sequence::normalizeFolders(after); // a cue put, moved or taken may leave a folder in two
    const Sequencer::Sequence before = sequence();
    std::vector<std::string> a, b; // as the document writes them: what a step says, not what the list holds of it while it plays
    for (const auto &st : before.steps) a.push_back(core::sequence::toJson(st));
    for (const auto &st : after.steps) b.push_back(core::sequence::toJson(st));
    if (a == b) return; // nothing changed: no step
    const int index = std::max(0, m_seq.current());
    if (m_undo) m_undo->push(new SetSequence(m_seq, index, before, after, text));
    else m_seq.setSequence(index, after);
}

SetSequence::SetSequence(Sequencer &seq, int index, const Sequencer::Sequence &before,
                         const Sequencer::Sequence &after, const QString &text, bool applied)
    : QUndoCommand(text), m_seq(&seq), m_revision(seq.documentRevision()), m_id(seq.sequenceId(index)), m_applied(applied), m_before(before), m_after(after)
{
}

void SetSequence::redo()
{
    if (std::exchange(m_applied, false) || !m_seq || m_seq->documentRevision() != m_revision) return;
    const int index = m_seq->indexOfSequence(m_id);
    if (index >= 0) m_seq->setSequence(index, m_after);
}

void SetSequence::undo()
{
    if (!m_seq || m_seq->documentRevision() != m_revision) return;
    const int index = m_seq->indexOfSequence(m_id);
    if (index >= 0) m_seq->setSequence(index, m_before);
}

SetProfiles::SetProfiles(Sequencer &seq, std::vector<Sequencer::TimingProfile> before,
                         std::vector<Sequencer::TimingProfile> after, const QString &text, bool applied)
    : QUndoCommand(text), m_seq(&seq), m_revision(seq.documentRevision()), m_before(std::move(before)), m_after(std::move(after)), m_applied(applied)
{
}
void SetProfiles::redo()
{
    if (!std::exchange(m_applied, false) && m_seq && m_seq->documentRevision() == m_revision) m_seq->setProfiles(m_after);
}
void SetProfiles::undo()
{
    if (m_seq && m_seq->documentRevision() == m_revision) m_seq->setProfiles(m_before);
}

void addSimplifyCueAction(QMenu &menu, const Sequencer::Sequence &sequence, int step, QObject *context,
                          std::function<void()> simplify)
{
    auto *action = menu.addAction(QObject::tr("Simplify Against Previous Cue"), context, std::move(simplify));
    action->setEnabled(step >= 0 && core::sequence::canSimplify(sequence, std::size_t(step)));
}

QString timecodeText(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 1e9) return {};
    const auto hundredths = qRound64(seconds * 100);
    return QStringLiteral("%1:%2.%3").arg(hundredths / 6000)
        .arg(hundredths / 100 % 60, 2, 10, QLatin1Char('0')).arg(hundredths % 100, 2, 10, QLatin1Char('0'));
}

double parseTimecode(const QString &text)
{
    const auto parts = text.trimmed().split(QLatin1Char(':'));
    if (text.trimmed().isEmpty() || parts.size() > 3) return -1;
    double elapsed = 0;
    for (const auto &part : parts) {
        const auto seconds = convert::numberTyped(part);
        if (!seconds || *seconds < 0) return -1;
        elapsed = elapsed * 60 + *seconds;
    }
    return elapsed <= 1e9 ? elapsed : -1;
}

void SequenceView::scheduleInspectorUpdate()
{
    if (m_filling || !m_inspectorSink || m_inspectorUpdatePending) return;
    m_inspectorUpdatePending = true;
    QTimer::singleShot(0, this, [this] {
        m_inspectorUpdatePending = false;
        const int row = m_table->currentRow();
        if (row >= 0 && m_inspectorSink) m_inspectorSink(stepInspector(row, nullptr));
    });
}

void SequenceView::inspectStep(int row)
{
    if (m_inspectorSink) {
        m_inspectorSink(stepInspector(row, nullptr));
        return;
    }
    const Popup<QDialog> popup(this);
    QDialog &dialog = *popup;
    dialog.setWindowTitle(QCoreApplication::translate("pxs", "Inspect Step"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(stepInspector(row, &dialog));
    dialog.resize(780, 600);
    dialog.exec();
}

QWidget *SequenceView::stepInspector(int row, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = new QVBoxLayout(panel);
    const auto current = sequence();
    if (row < 0 || row >= int(current.steps.size())) return panel;
    auto step = std::make_shared<Sequencer::Step>(current.steps[size_t(row)]);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    auto *description = new QLineEdit(QString::fromStdString(step->description));
    form->addRow(QCoreApplication::translate("pxs", "Step"), description);
    auto *timecode = new QLineEdit(timecodeText(step->at));
    timecode->setPlaceholderText(QStringLiteral("m:ss.ss"));
    timecode->setEnabled(!current.clockParam.empty());
    form->addRow(QCoreApplication::translate("pxs", "Timecode"), timecode);
    const auto waitField = [form](const QString &label, double value) {
        auto *field = new QDoubleSpinBox;
        field->setDecimals(kFieldDecimals);
        field->setRange(0, 3600);
        field->setValue(value);
        form->addRow(label, field);
        return field;
    };
    const auto unit = current.beats ? QStringLiteral(" (beats)") : QStringLiteral(" (s)");
    auto *pre = waitField(QStringLiteral("Pre-wait") + unit, step->preWait);
    auto *post = waitField(QStringLiteral("Post-wait") + unit, step->postWait);
    auto *follow = new QComboBox;
    follow->addItems({QStringLiteral("GO"), QStringLiteral("AUTO")});
    follow->setCurrentIndex(step->next == Sequencer::Continue::AutoFollow ? 1 : 0);
    form->addRow(QCoreApplication::translate("pxs", "Next"), follow);
    post->setEnabled(follow->currentIndex() == 1);
    connect(follow, &QComboBox::currentIndexChanged, post, [post](int index) { post->setEnabled(index == 1); });

    using Action = pxs::core::timeline::Action;
    using Loop = pxs::core::timeline::Loop;
    const auto loopFields = [panel](QFormLayout *fields, const std::shared_ptr<Sequencer::Step> &edited) {
        auto *mode = new QComboBox;
        mode->addItems({QStringLiteral("Once"), QStringLiteral("Loop"), QStringLiteral("Ping-pong")});
        mode->setCurrentIndex(int(edited->loop));
        auto *passes = new QSpinBox;
        passes->setRange(0, 100000);
        passes->setSpecialValueText(QStringLiteral("∞"));
        passes->setValue(edited->repeat);
        passes->setEnabled(edited->loop != Loop::Once);
        fields->addRow(QStringLiteral("Loop mode"), mode);
        fields->addRow(QStringLiteral("Passes"), passes);
        QObject::connect(mode, &QComboBox::currentIndexChanged, panel, [edited, passes](int index) {
            edited->loop = Loop(index);
            passes->setEnabled(edited->loop != Loop::Once);
        });
        QObject::connect(passes, &QSpinBox::valueChanged, panel, [edited](int count) { edited->repeat = count; });
        return std::pair<QWidget *, QWidget *>{mode, passes};
    };
    if (step->actions.empty() && step->action == Action::LoopMode)
        loopFields(form, step);

    if (!step->actions.empty()) {
        auto *tabs = new QTabWidget;
        const auto timelines = m_host ? m_host->timelines() : std::vector<std::pair<quint64, QString>>{};
        for (size_t i = 0; i < step->actions.size(); ++i) {
            auto action = std::shared_ptr<Sequencer::Step>(step, &step->actions[i]);
            auto *page = new QWidget;
            auto *fields = new QFormLayout(page);
            auto *name = new QLineEdit(QString::fromStdString(action->description));
            fields->addRow(QStringLiteral("Action name"), name);
            connect(name, &QLineEdit::textChanged, panel, [action](const QString &text) { action->description = text.toStdString(); });
            auto *delay = new QDoubleSpinBox;
            delay->setDecimals(3);
            delay->setRange(0, 3600);
            delay->setValue(action->preWait);
            fields->addRow(QStringLiteral("Pre-wait") + unit, delay);
            connect(delay, &QDoubleSpinBox::valueChanged, panel, [action](double value) { action->preWait = value; });
            if (action->timeline) {
                auto *target = new QComboBox;
                for (const auto &[id, label] : timelines) target->addItem(label, QVariant::fromValue<qulonglong>(id));
                const auto id = QVariant::fromValue<qulonglong>(action->timeline);
                if (target->findData(id) < 0) target->addItem(QStringLiteral("Missing timeline"), id);
                target->setCurrentIndex(target->findData(id));
                connect(target, &QComboBox::currentIndexChanged, panel, [action, target] {
                    action->timeline = target->currentData().toULongLong();
                });
                fields->addRow(QStringLiteral("Timeline"), target);
                auto *type = new QComboBox;
                type->addItems(kActions);
                type->setCurrentIndex(int(action->action));
                fields->addRow(QStringLiteral("Command"), type);
                auto *value = new QDoubleSpinBox;
                value->setDecimals(3);
                fields->addRow(QStringLiteral("Value"), value);
                const auto [mode, passes] = loopFields(fields, action);
                const auto refresh = [=] {
                    const QSignalBlocker blocker(value);
                    const bool speed = action->action == Action::Speed;
                    fields->setRowVisible(value, speed || action->action == Action::Seek);
                    value->setRange(0, speed ? 10 : 3600);
                    value->setValue(speed ? action->speed : action->seekTime);
                    fields->setRowVisible(mode, action->action == Action::LoopMode);
                    fields->setRowVisible(passes, action->action == Action::LoopMode);
                };
                connect(type, &QComboBox::currentIndexChanged, panel, [action, refresh](int index) {
                    action->action = Action(index);
                    refresh();
                });
                connect(value, &QDoubleSpinBox::valueChanged, panel, [action](double amount) {
                    if (action->action == Action::Speed) action->speed = amount;
                    if (action->action == Action::Seek) action->seekTime = amount;
                });
                refresh();
            }
            const auto title = QString::fromStdString(action->description);
            tabs->addTab(page, title.isEmpty() ? QString::number(i + 1) : title);
        }
        layout->addWidget(tabs, 1);
    }

    const auto *source = step->preset && m_host ? m_host->preset(step->preset) : nullptr;
    if (source) {
        const auto preset = *source;
        form->addRow(QCoreApplication::translate("pxs", "Preset"), new QLabel(QString::fromStdString(preset.name)));
        auto *fade = new QDoubleSpinBox;
        fade->setObjectName(QStringLiteral("stepFade"));
        fade->setDecimals(kFieldDecimals);
        fade->setRange(-0.001, 3600);
        fade->setSingleStep(0.1);
        fade->setSpecialValueText(QCoreApplication::translate("pxs", "Inherit (%1 s)").arg(preset.fade));
        fade->setValue(step->fade.seconds);
        auto *curve = new QComboBox;
        curve->setObjectName(QStringLiteral("stepCurve"));
        curve->addItem(QCoreApplication::translate("pxs", "Inherit parameter curves"));
        curve->addItems(presetview::curveNames());
        curve->setCurrentIndex(step->fade.curve + 1);
        form->addRow(QCoreApplication::translate("pxs", "Transition curve"), curve);
        form->addRow(QCoreApplication::translate("pxs", "Default fade (s)"), fade);
        auto *tree = new QTreeWidget;
        tree->setObjectName(QStringLiteral("stepParameters"));
        tree->setHeaderLabels({QStringLiteral("Parameter"), QStringLiteral("Value"), QStringLiteral("Time (s)"), QStringLiteral("Delay (s)"), QStringLiteral("Curve")});
        tree->header()->setSectionResizeMode(QHeaderView::Interactive);
        tree->header()->setStretchLastSection(false);
        tree->header()->setCascadingSectionResizes(false);
        tree->header()->resizeSection(0, 140);
        for (int i = 1; i <= 4; ++i) tree->header()->resizeSection(i, 72);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->resizeSection(2, 125);
        tree->header()->resizeSection(3, 125);
        tree->header()->resizeSection(4, 180);
        auto *duration = new QLabel;
        const auto update = [step, preset, fade, duration, curve] {
            step->fade.seconds = fade->value() < 0 ? -1 : fade->value();
            step->fade.curve = curve->currentIndex() - 1;
            duration->setText(QCoreApplication::translate("pxs", "Effective duration: %1 s").arg(preset.resolved(step->presetOverrides, step->fade.seconds, step->fade.curve).duration()));
        };
        const auto populate = [step, preset, tree, update, host = m_host] {
            auto effectivePreset = preset;
            if (step->fade.curve >= 0) {
                effectivePreset.curves.clear();
                effectivePreset.curves["/"] = step->fade.curve;
            }
            tree->clear();
            const auto overrides = [step] { return &step->presetOverrides; };
            std::map<std::string, QTreeWidgetItem *> groups;
            for (const auto &[path, value] : effectivePreset.values) {
                const auto group = path.substr(0, path.find('/', 1));
                QTreeWidgetItem *item;
                if (group != path) {
                    auto &holder = groups[group];
                    if (!holder) {
                        holder = new QTreeWidgetItem(tree, {host->presetTargetName(group)});
                        holder->setExpanded(true);
                        pxs::presetview::addParameterEditors(*tree, *holder, group, effectivePreset, overrides, step->fade.seconds, true, update);
                    }
                    const auto label = host->presetTargetName(path);
                    item = new QTreeWidgetItem(holder, {label == QString::fromStdString(path)
                        ? QString::fromStdString(path.substr(group.size() + 1)) : label});
                } else item = new QTreeWidgetItem(tree, {QString::fromStdString(path)});
                pxs::presetview::addParameterEditors(*tree, *item, path, effectivePreset, overrides, step->fade.seconds, true, update);
            }
        };
        populate();
        connect(fade, &QDoubleSpinBox::valueChanged, panel, update);
        connect(fade, &QDoubleSpinBox::editingFinished, panel, [populate] { populate(); });
        connect(curve, &QComboBox::currentIndexChanged, panel, [update, populate] { update(); populate(); });
        layout->addWidget(tree, 1);
        layout->addWidget(duration);
        update();
    } else {
        layout->addStretch(1);
    }
    auto *save = new QPushButton(QCoreApplication::translate("pxs", "Apply to Step"));
    save->setObjectName(QStringLiteral("applyStep"));
    layout->addWidget(save);
    const int sequenceIndex = m_seq.current();
    connect(save, &QPushButton::clicked, this, [this, step, description, timecode, pre, post, follow, sequenceIndex] {
        if (sequenceIndex != m_seq.current()) return;
        auto after = sequence();
        const auto found = std::find_if(after.steps.begin(), after.steps.end(), [step](const auto &item) { return item.runtimeId == step->runtimeId; });
        if (found == after.steps.end()) return;
        if (timecode->isEnabled()) {
            const double at = parseTimecode(timecode->text());
            if (at < 0 && !timecode->text().trimmed().isEmpty()) { timecode->setFocus(); return; }
            if (timecode->text() != timecodeText(found->at)) found->at = at;
        }
        const auto time = [](double &held, double shown) {
            if (!sameShown(held, shown, kFieldDecimals)) held = shown;
        };
        found->description = description->text().toStdString();
        time(found->preWait, pre->value());
        time(found->postWait, post->value());
        found->next = follow->currentIndex() ? Sequencer::Continue::AutoFollow : Sequencer::Continue::Wait;
        if (found->action == core::timeline::Action::LoopMode && step->action == found->action) {
            found->loop = step->loop;
            found->repeat = step->repeat;
        }
        if (found->actions.size() == step->actions.size()) found->actions = step->actions;
        if (found->preset == step->preset && found->snapshot == step->snapshot) {
            double seconds = found->fade.seconds;
            time(seconds, step->fade.seconds);
            found->fade = step->fade;
            found->fade.seconds = seconds;
            found->presetOverrides = step->presetOverrides;
        }
        apply(after, QStringLiteral("Edit Step"));
        m_table->selectRow(int(found - after.steps.begin()));
    });
    return panel;
}

void SequenceView::moveSelection(int target)
{
    std::set<int> rows;
    for (const auto &index : m_table->selectionModel()->selectedRows()) rows.insert(index.row());
    auto after = sequence();
    const int count = int(after.steps.size());
    if (rows.empty() || *rows.rbegin() >= count) return;
    target = std::clamp(target, 0, count);
    std::vector<Sequencer::Step> steps, moved;
    int first = 0;
    for (int row = 0; row < count; ++row) {
        auto &step = after.steps[size_t(row)];
        if (rows.contains(row)) {
            moved.push_back(std::move(step));
            continue;
        }
        steps.push_back(std::move(step));
        if (row < target) ++first;
    }
    const int size = int(moved.size());
    if (*rows.begin() == first && *rows.rbegin() == first + size - 1) return; // where they are already
    steps.insert(steps.begin() + first, std::make_move_iterator(moved.begin()), std::make_move_iterator(moved.end()));
    after.steps = std::move(steps);
    apply(after, size > 1 ? QStringLiteral("Move Steps") : QStringLiteral("Move Step"));
    m_table->selectRow(first);
    const auto *model = m_table->model();
    m_table->selectionModel()->select({model->index(first, 0), model->index(first + size - 1, 0)}, QItemSelectionModel::Select | QItemSelectionModel::Rows);
}

bool SequenceView::eventFilter(QObject *o, QEvent *e)
{
    if (m_table && o == m_table->viewport()) {
        if (e->type() == QEvent::DragLeave) {
            if (m_dropLine) m_dropLine->hide();
        } else if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
            auto *d = static_cast<QDropEvent *>(e);
            if (d->source() == m_table || d->mimeData()->hasFormat(presetMime) || d->mimeData()->hasFormat(timelineMime) || d->mimeData()->hasFormat(snapshotMime)) {
                const int y = d->position().toPoint().y();
                const int over = m_table->rowAt(y);
                int lineY = 0;
                if (over < 0) {
                    const int last = m_table->rowCount() - 1;
                    lineY = last >= 0 ? m_table->rowViewportPosition(last) + m_table->rowHeight(last) : 0;
                } else {
                    const int rowTop = m_table->rowViewportPosition(over);
                    const int rowHeight = m_table->rowHeight(over);
                    lineY = y < rowTop + rowHeight / 2 ? rowTop : rowTop + rowHeight;
                }
                if (m_dropLine) {
                    m_dropLine->setGeometry(0, lineY - 1, m_table->viewport()->width(), 2);
                    m_dropLine->show();
                    m_dropLine->raise();
                }
                d->setDropAction(Qt::CopyAction);
                d->accept();
                return true;
            }
        } else if (e->type() == QEvent::Drop) {
            if (m_dropLine) m_dropLine->hide();
            auto *d = static_cast<QDropEvent *>(e);
            if (d->source() == m_table || d->mimeData()->hasFormat(presetMime) || d->mimeData()->hasFormat(timelineMime) || d->mimeData()->hasFormat(snapshotMime)) {
                const int y = d->position().toPoint().y();
                const int over = m_table->rowAt(y);
                int target = 0;
                if (over < 0) {
                    target = m_table->rowCount();
                } else {
                    const int rowTop = m_table->rowViewportPosition(over);
                    const int rowHeight = m_table->rowHeight(over);
                    target = y < rowTop + rowHeight / 2 ? over : over + 1;
                }
                if (d->source() != m_table) {
                    Sequencer::Step step;
                    const auto *mime = d->mimeData();
                    step.preset = mime->data(presetMime).toULongLong();
                    step.snapshot = mime->data(snapshotMime).toULongLong();
                    step.timeline = mime->data(timelineMime).toULongLong();
                    if (step.snapshot && m_host) {
                        step.description = m_host->snapshotName(step.snapshot).toStdString();
                        if (step.description.empty()) return true;
                    } else if (step.preset && m_host) {
                        if (const auto *preset = m_host->preset(step.preset)) step.description = preset->name;
                        else return true;
                    } else if (step.timeline && m_host) {
                        for (const auto &[id, name] : m_host->timelines())
                            if (id == step.timeline) step.description = name.toStdString();
                        if (step.description.empty()) return true;
                    } else return true;
                    auto after = sequence();
                    after.steps.insert(after.steps.begin() + target, step);
                    apply(after, QStringLiteral("Insert Step"));
                    m_table->selectRow(target);
                    d->acceptProposedAction();
                    return true;
                }
                moveSelection(target);
                d->setDropAction(Qt::CopyAction);
                d->accept();
                return true;
            }
        }
    }
    return QWidget::eventFilter(o, e);
}

} // namespace pxs::sequenceview
