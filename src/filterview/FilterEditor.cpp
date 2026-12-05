#include "pxs/FilterEditor.h"

#include "Fields.h"
#include "pxs/CurveLane.h"
#include "pxs/AdsrCurve.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <cmath>
#include <tuple>

namespace pxs::filterview {

namespace {
// The list of cards. A card dragged by its handle (or its name) is dropped between two others, where a line shows it: the list
// does not move the cards itself, it tells where the dragged one was dropped and the chain is rebuilt in its new order.
constexpr const char *kFilterMime = "application/x-pxs-filter";

class FilterList : public QListWidget {
public:
    std::function<void(int from, int insertBefore)> moved;

    FilterList()
    {
        setAcceptDrops(true);
        viewport()->setAcceptDrops(true);
        setDragEnabled(false);
        setDropIndicatorShown(false); // the line is drawn here
    }

protected:
    void dragEnterEvent(QDragEnterEvent *event) override { accept(event); }
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        if (!event->mimeData()->hasFormat(kFilterMime)) return;
        const int y = int(event->position().y());
        if (y < 24) verticalScrollBar()->setValue(verticalScrollBar()->value() - 12); // the list follows the drag at its edges
        else if (y > viewport()->height() - 24) verticalScrollBar()->setValue(verticalScrollBar()->value() + 12);
        dropRow = insertionRow(y);
        viewport()->update();
        event->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent *) override
    {
        dropRow = -1;
        viewport()->update();
    }
    void dropEvent(QDropEvent *event) override
    {
        if (!event->mimeData()->hasFormat(kFilterMime)) return;
        const int from = event->mimeData()->data(kFilterMime).toInt();
        const int before = insertionRow(int(event->position().y()));
        dropRow = -1;
        viewport()->update();
        event->acceptProposedAction();
        if (moved) moved(from, before);
    }
    void paintEvent(QPaintEvent *event) override
    {
        QListWidget::paintEvent(event);
        if (dropRow < 0) return;
        const int y = dropRow >= count() ? (count() ? visualItemRect(item(count() - 1)).bottom() + 2 : 0) : visualItemRect(item(dropRow)).top() - 2;
        QPainter painter(viewport());
        painter.setPen(Qt::NoPen);
        painter.setBrush(palette().color(QPalette::Link));
        painter.drawRoundedRect(QRect(2, y - 1, viewport()->width() - 4, 3), 1.5, 1.5);
    }

private:
    void accept(QDragEnterEvent *event)
    {
        if (event->mimeData()->hasFormat(kFilterMime)) event->acceptProposedAction();
    }
    // Between which cards the pointer is: the number of the card it would go before (the count: at the end)
    int insertionRow(int y) const
    {
        for (int row = 0; row < count(); ++row)
            if (y < visualItemRect(item(row)).center().y()) return row;
        return count();
    }
    int dropRow = -1;
};

// A setting's name: a double click brings the setting back to its default
class ResetLabel : public QLabel {
public:
    std::function<void()> reset;
    using QLabel::QLabel;

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && reset) reset();
        else QLabel::mouseDoubleClickEvent(event);
    }
};

constexpr int kCardMargin = 6;

QProgressBar *signalBar(const QString &name, const QString &tooltip)
{
    auto *bar = new QProgressBar;
    bar->setObjectName(name);
    bar->setProperty("role", "signalMeter");
    bar->setRange(0, 1000);
    bar->setFixedHeight(20);
    bar->setTextVisible(true);
    bar->setAlignment(Qt::AlignCenter);
    bar->setFormat(QStringLiteral("—"));
    bar->setToolTip(tooltip);
    return bar;
}

int signalLevel(double value, std::pair<double, double> span)
{
    const auto [low, high] = span;
    const double position = high > low ? (value - low) / (high - low) : 0.;
    return int(std::lround(1000 * std::clamp(position, 0., 1.)));
}

// What a card is made of: a fold button, its on / off box, its name, a remove button, then its settings
class FilterCard : public QWidget {
public:
    QToolButton *fold, *remove;
    QCheckBox *enabled;
    QLabel *name;
    QWidget *body;
    QProgressBar *level; // at its foot: the signal after this filter
    bool unfolded;

    // The height it takes: added up by hand, the layouts of a card that is not shown yet answer too small
    int rows = 0, extras = 0, extraHeight = 0; // setting rows (a line each), then the bigger things under them (a curve, an envelope)
    std::function<void()> rename;               // a double click on its name
    int height()
    {
        auto *outer = static_cast<QVBoxLayout *>(layout());
        auto *inner = static_cast<QVBoxLayout *>(body->layout());
        int total = outer->contentsMargins().top() + outer->contentsMargins().bottom() + outer->itemAt(0)->sizeHint().height()
                  + outer->spacing() + level->height(); // the level bar is always there
        const int items = rows + extras;
        if (unfolded && items > 0) total += outer->spacing() + rows * 26 + extraHeight + (items - 1) * inner->spacing();
        return total;
    }

    int index; // its place in the chain: what a drag carries

    FilterCard(const InteractionStage &stage, bool open, int place) : unfolded(open), index(place)
    {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(kCardMargin, 4, kCardMargin, 4);
        column->setSpacing(4);
        auto *header = new QHBoxLayout;
        auto *grip = new QLabel(QStringLiteral("⋮⋮"));
        grip->setCursor(Qt::OpenHandCursor);
        grip->setToolTip("Drag to put this filter in another place");
        grip->setAttribute(Qt::WA_TransparentForMouseEvents); // the card takes the drag
        setCursor(Qt::ArrowCursor);
        fold = new QToolButton;
        fold->setAutoRaise(true);
        fold->setArrowType(unfolded ? Qt::DownArrow : Qt::RightArrow);
        fold->setToolTip("Show or hide the settings");
        enabled = new QCheckBox;
        enabled->setChecked(stage.enabled);
        enabled->setToolTip("This filter on or off");
        enabled->setAccessibleName("Filter on");
        name = new QLabel(stage.name.isEmpty() ? stage.displayName() : QStringLiteral("%1 (%2)").arg(stage.name, interactionFilterName(stage.kind)));
        name->setToolTip("Double-click to rename");
        name->setAttribute(Qt::WA_TransparentForMouseEvents); // a drag from the name moves the card
        remove = new QToolButton;
        remove->setText(QStringLiteral("×"));
        remove->setAutoRaise(true);
        remove->setToolTip("Remove this filter");
        remove->setAccessibleName("Remove filter");
        header->addWidget(grip);
        header->addWidget(fold);
        header->addWidget(enabled);
        header->addWidget(name, 1);
        header->addWidget(remove);
        column->addLayout(header);
        body = new QWidget;
        new QVBoxLayout(body);
        body->layout()->setContentsMargins(24, 0, 0, 0);
        body->layout()->setSpacing(4);
        column->addWidget(body);
        body->setVisible(unfolded);
        level = signalBar(QStringLiteral("filterLevel"), QStringLiteral("The signal after this filter"));
        column->addWidget(level);
        // What the filter does is said in the status bar, as the pointer goes over its card
        const auto info = filterInfo(stage.kind);
        setToolTip(QStringLiteral("%1. %2").arg(info.summary, info.detail));
    }

protected:
    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && name->geometry().contains(event->position().toPoint()) && rename) rename();
        else QWidget::mouseDoubleClickEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) pressed = event->position().toPoint();
        else pressed = QPoint(-1, -1);
        QWidget::mousePressEvent(event);
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!(event->buttons() & Qt::LeftButton) || pressed.x() < 0 ||
            (event->position().toPoint() - pressed).manhattanLength() < QApplication::startDragDistance()) {
            QWidget::mouseMoveEvent(event);
            return;
        }
        // The card follows the pointer as a picture; where it would be dropped is shown by a line in the list
        auto *mime = new QMimeData;
        mime->setData(kFilterMime, QByteArray::number(index));
        auto *drag = new QDrag(this);
        drag->setMimeData(mime);
        QPixmap picture = grab();
        QPixmap faded(picture.size());
        faded.setDevicePixelRatio(picture.devicePixelRatio());
        faded.fill(Qt::transparent);
        QPainter painter(&faded);
        painter.setOpacity(0.7);
        painter.drawPixmap(0, 0, picture);
        painter.end();
        drag->setPixmap(faded);
        drag->setHotSpot(pressed);
        pressed = QPoint(-1, -1);
        drag->exec(Qt::MoveAction);
    }

private:
    QPoint pressed{-1, -1};
};
}


QStringList filterGroups() { return {QStringLiteral("Smooth"), QStringLiteral("Time"), QStringLiteral("Trigger"), QStringLiteral("Shape")}; }

FilterInfo filterInfo(InteractionFilter kind)
{
    using F = InteractionFilter;
    const auto make = [](const char *group, const char *summary, const char *detail) {
        return FilterInfo{QString::fromUtf8(group), QString::fromUtf8(summary), QString::fromUtf8(detail)};
    };
    switch (kind) {
    case F::Average: return make("Smooth", "mean of the last moments", "Calms a jittery signal: the longer the window, the smoother and the later. On a switch it is a vote: on when it was on most of the window.");
    case F::WeightedAverage: return make("Smooth", "smooths, reacts at once", "A gentle smoothing that starts moving immediately. The setting is about the time it takes to arrive. The first one to try on an expression.");
    case F::AttackRelease: return make("Smooth", "its own speed up and down", "Rises and falls at different speeds: quick to rise and slow to fall makes a blink or a smile linger. Good for expressions and gestures.");
    case F::Damper: return make("Smooth", "a spring, may overshoot", "Follows like a spring: lively and natural. Damping 1 never overshoots, lower swings past the value.");
    case F::Delay: return make("Time", "the value of N seconds ago", "Waits before passing the value on. Works on switches and counts: a gesture that starts a second later.");
    case F::Hold: return make("Time", "keeps a fall for N seconds", "A rise goes through at once, a fall waits: a switch stays on a moment after it went off, a measure holds its peak. Keeps a lost hand from flickering.");
    case F::Debounce: return make("Time", "ignores what does not last", "A change is followed only once it has stayed for N seconds. Removes the flicker of a switch or a count that the tracking hesitates on.");
    case F::AutoReturn: return make("Time", "back to rest after N seconds", "Goes back to off (or 0, or the value you set) after a while, even if the signal stays up. It is armed again when the signal is at rest.");
    case F::Envelope: return make("Trigger", "a hit becomes a fading pulse", "Each rise starts an attack / decay / sustain / release shape. Turns a gesture or a blink into a flash that fades by itself.");
    case F::PulseDetection: return make("Trigger", "a pulse at each sudden rise", "Fires 1 when the value jumps up quickly, then decays. Reacts to the movement, not to the level.");
    case F::Toggle: return make("Trigger", "flips on / off at each rise", "Each time the value goes up past the threshold the output changes: on, then off at the next one. A gesture as a push button.");
    case F::Threshold: return make("Trigger", "on or off around a level", "Gives 0 or 1 depending on a level, with a margin so it does not flicker around it.");
    case F::Math: return make("Shape", "add, multiply, round, power…", "An operation on the value: x + a, x × a, absolute value, 1 − x, rounding to a step…");
    case F::Remap: return make("Shape", "one range onto another", "Maps In Min..In Max to Out Min..Out Max. Use it to widen a small range (a mouth that barely opens) to 0..1.");
    case F::Clamp: return make("Shape", "keeps between two values", "Cuts what is below Min or above Max.");
    case F::Steps: return make("Shape", "only a few levels", "Rounds the value to N levels between 0 and 1: a staircase instead of a slope.");
    case F::Speed: return make("Shape", "how fast it moves", "Gives 0..1 from the speed of the signal, whatever its level: still is 0, a quick move is 1.");
    case F::Curve: return make("Shape", "a drawn curve", "A curve from 0..1 to 0..1.");
    default: break;
    }
    return make("Shape", "", "");
}

namespace {
std::function<void(QMenu *)> menuWatcher;
}
void setMenuWatcher(std::function<void(QMenu *)> watcher) { menuWatcher = std::move(watcher); }

void addFilterActions(QMenu *menu, const std::vector<InteractionFilter> &kinds, const std::function<void(InteractionFilter)> &chosen)
{
    if (menuWatcher) menuWatcher(menu);
    // A search field at the top: typing narrows the filters to those whose name, group or description holds the text, in one flat list
    // (Return adds the first one); empty, the groups are back
    auto *search = new QLineEdit(menu);
    search->setObjectName(QStringLiteral("filterMenuSearch"));
    search->setPlaceholderText(QStringLiteral("Search filters"));
    search->setClearButtonEnabled(true);
    auto *field = new QWidgetAction(menu);
    field->setDefaultWidget(search);
    menu->addAction(field);
    menu->addSeparator();
    std::vector<QAction *> groups;
    std::vector<std::pair<QAction *, QString>> found; // each filter once more, flat, with the text it is found by
    for (const auto &group : filterGroups()) {
        QMenu *sub = nullptr;
        for (auto kind : kinds) {
            const auto info = filterInfo(kind);
            if (info.group != group) continue;
            if (!sub) {
                sub = menu->addMenu(group);
                groups.push_back(sub->menuAction());
                if (menuWatcher) menuWatcher(sub);
            }
            const QString tip = QStringLiteral("%1. %2").arg(info.summary, info.detail);
            auto *action = sub->addAction(interactionFilterName(kind));
            action->setToolTip(tip);
            QObject::connect(action, &QAction::triggered, menu, [chosen, kind] { chosen(kind); });
            auto *flat = menu->addAction(interactionFilterName(kind));
            flat->setObjectName(QStringLiteral("filterMenuResult"));
            flat->setToolTip(tip);
            flat->setVisible(false);
            QObject::connect(flat, &QAction::triggered, menu, [chosen, kind] { chosen(kind); });
            found.push_back({flat, interactionFilterName(kind) + QLatin1Char(' ') + info.group + QLatin1Char(' ') + info.summary});
        }
    }
    QObject::connect(search, &QLineEdit::textChanged, menu, [groups, found](const QString &text) {
        const QString wanted = text.trimmed();
        for (QAction *group : groups) group->setVisible(wanted.isEmpty());
        for (const auto &[flat, words] : found) flat->setVisible(!wanted.isEmpty() && words.contains(wanted, Qt::CaseInsensitive));
    });
    QObject::connect(search, &QLineEdit::returnPressed, menu, [menu, found] {
        for (const auto &[flat, words] : found)
            if (flat->isVisible()) {
                menu->close();
                flat->trigger();
                return;
            }
    });
    // Typed at once: the field has the keys as the menu opens
    QObject::connect(menu, &QMenu::aboutToShow, search, [search] {
        search->clear();
        QTimer::singleShot(0, search, [search] { search->setFocus(Qt::PopupFocusReason); });
    });
}

FilterEditor::FilterEditor(QWidget *parent) : QWidget(parent)
{
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(6, 0, 0, 0);
    title = new QLabel;
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // The group: its arrow folds the whole list of filters under the title, as a card folds its settings
    groupFold = new QToolButton;
    groupFold->setAutoRaise(true);
    groupFold->setArrowType(Qt::DownArrow);
    groupFold->setObjectName(QStringLiteral("filtersGroupFold"));
    groupFold->setToolTip("Show or hide the filters");
    connect(groupFold, &QToolButton::clicked, this, [this] { setGroupFolded(!groupUnfolded); });
    auto *head = new QHBoxLayout;
    head->addWidget(groupFold);
    head->addWidget(title, 1);
    column->addLayout(head);
    auto *tools = new QHBoxLayout;
    add = new QPushButton(QStringLiteral("Add filter"));
    add->setObjectName("addFilter");
    add->setToolTip("Add a filter at the end of the chain");
    clear = new QToolButton;
    clear->setText(QStringLiteral("Clear"));
    clear->setToolTip("Remove every filter");
    search = new QLineEdit;
    search->setObjectName(QStringLiteral("filterSearch"));
    search->setPlaceholderText(QStringLiteral("Search filters"));
    search->setClearButtonEnabled(true);
    search->setMaximumWidth(160);
    connect(search, &QLineEdit::textChanged, this, [this] { applySearch(); });
    tools->addWidget(add);
    tools->addWidget(clear);
    tools->addStretch();
    tools->addWidget(search); // at the right: it narrows the cards by their names
    column->addLayout(tools);
    input = signalBar(QStringLiteral("signalValue"), QStringLiteral("The signal as it comes in, before the filters"));
    inputRow = new QHBoxLayout;
    inputRow->addWidget(input);
    column->addLayout(inputRow);
    auto *cards = new FilterList;
    list = cards;
    list->setProperty("role", "filterCards");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setSpacing(3);
    list->viewport()->installEventFilter(this);
    column->addWidget(list, 1);
    connect(clear, &QToolButton::clicked, this, [this] {
        filters.clear();
        open.clear();
        rebuild();
        edited(true, "Clear Filters");
    });
    // A card dropped between two others: the chain follows (rebuilt once the drag is over: the card dragged is one of the list's)
    cards->moved = [this](int from, int before) {
        QTimer::singleShot(0, this, [this, from, before] {
            const int to = before > from ? before - 1 : before;
            if (from < 0 || from >= int(filters.size()) || to < 0 || to >= int(filters.size()) || to == from) return;
            const auto stage = filters[size_t(from)];
            const bool unfolded = open[size_t(from)];
            filters.erase(filters.begin() + from);
            open.erase(open.begin() + from);
            filters.insert(filters.begin() + to, stage);
            open.insert(open.begin() + to, unfolded);
            rebuild();
            edited(true, "Move Filter");
        });
    };
    clearSignal();
}

void FilterEditor::clearSignal()
{
    active = false;
    spec = {};
    filters.clear();
    open.clear();
    title->clear();
    title->setToolTip({});
    add->setEnabled(false);
    clear->setEnabled(false);
    list->setVisible(false);
    input->setVisible(false);
    rebuild();
}

void FilterEditor::setSignal(const Signal &signal, const FilterChain &chain)
{
    active = true;
    spec = signal;
    filters = chain;
    open.assign(filters.size(), spec.unfolded);
    title->setText(spec.title);
    title->setToolTip(spec.tooltip);
    add->setEnabled(true);
    clear->setEnabled(true);
    list->setVisible(groupUnfolded);
    input->setVisible(true);
    showInput(false, 0);
    auto *menu = new QMenu(add);
    if (!spec.invert.empty()) {
        auto *invert = menu->addAction("Invert", this, [this] {
            for (const auto &stage : spec.invert) {
                filters.push_back(stage);
                open.push_back(false);
            }
            rebuild();
            edited(true, "Add Filter");
        });
        invert->setToolTip("Flips the signal");
        if (menuWatcher) menuWatcher(menu);
        menu->addSeparator();
    }
    std::vector<InteractionFilter> kinds = spec.offered;
    if (kinds.empty())
        for (int k = 0; k < kInteractionFilterCount; ++k) kinds.push_back(InteractionFilter(k));
    addFilterActions(menu, kinds, [this](InteractionFilter filter) { addFilter(filter); });
    delete add->menu();
    add->setMenu(menu);
    rebuild();
}

void FilterEditor::showInput(bool available, double value)
{
    if (!available) {
        input->setFormat(QStringLiteral("—"));
        input->setValue(input->minimum());
        return;
    }
    const double sent = spec.sent ? spec.sent(value) : value;
    input->setFormat(spec.text ? spec.text(sent) : QString::number(sent, 'f', 3));
    input->setValue(signalLevel(sent, {spec.lo, spec.hi}));
}

void FilterEditor::setTrace(bool available, double value, const std::vector<double> &afterEach)
{
    showInput(available, value);
    // Each card's own bar: the signal after its filter
    std::pair<double, double> span{spec.lo, spec.hi};
    for (int row = 0; row < list->count(); ++row) {
        auto *card = dynamic_cast<FilterCard *>(list->itemWidget(list->item(row)));
        if (!card) continue;
        const size_t index = size_t(card->index);
        span = filters[index].outputSpan(span);
        const double v = index < afterEach.size() ? afterEach[index] : value;
        const bool last = index + 1 == filters.size();
        const double sent = last && spec.sent ? spec.sent(v) : v;
        const auto text = last && spec.text ? spec.text(sent) : QString::number(sent, 'f', 3);
        card->level->setFormat(available ? text : QStringLiteral("—"));
        card->level->setValue(available ? signalLevel(sent, span) : 0);
    }
    // A curve's own square shows where the signal that goes into it stands
    for (const auto &[index, lane] : curveLanes) {
        const double in = index == 0 ? value : index - 1 < int(afterEach.size()) ? afterEach[size_t(index - 1)] : value;
        lane->setPlayhead(in, available);
        // and what the curve makes of it: the signal after this filter
        lane->setProbe(index < int(afterEach.size()) ? afterEach[size_t(index)] : in, available);
    }
    // An envelope shows the signal going into it and the level it gives
    for (const auto &[index, curve] : envelopeCurves) {
        const double in = index == 0 ? value : index - 1 < int(afterEach.size()) ? afterEach[size_t(index - 1)] : value;
        curve->setLive(in, index < int(afterEach.size()) ? afterEach[size_t(index)] : in, available);
    }
}

void FilterEditor::addFilter(InteractionFilter kind)
{
    const auto [lo, hi] = spanAfter(filters, spec.lo, spec.hi, filters.size());
    const double tgtLo = std::isnan(spec.targetLo) ? spec.lo : spec.targetLo, tgtHi = std::isnan(spec.targetHi) ? spec.hi : spec.targetHi;
    filters.push_back(kind == InteractionFilter::Remap ? InteractionStage::remap(lo, hi, tgtLo, tgtHi) : InteractionStage::made(kind));
    open.push_back(true);
    rebuild();
    edited(true, "Add Filter");
}

void FilterEditor::edited(bool final, const QString &text, const QString &merge)
{
    emit chainEdited(filters, text, merge);
    emit chainChanged(filters, final);
}

void FilterEditor::fitItems()
{
    alignInputBar();
    for (int row = 0; row < list->count(); ++row) {
        auto *item = list->item(row);
        auto *card = dynamic_cast<FilterCard *>(list->itemWidget(item));
        if (!card) continue;
        const int width = std::max(120, list->viewport()->width() - 2 * list->spacing());
        item->setSizeHint(QSize(width, card->height()));
    }
    if (fitContent) { // the list as high as its cards: the one that holds the editor scrolls
        int total = 2 * list->frameWidth() + list->spacing();
        for (int row = 0; row < list->count(); ++row) total += list->item(row)->sizeHint().height() + list->spacing();
        list->setFixedHeight(std::max(total, 4));
        updateGeometry();
    }
}

void FilterEditor::alignInputBar()
{
    const auto viewport = list->viewport()->geometry();
    const int inset = list->spacing() + kCardMargin;
    inputRow->setContentsMargins(viewport.left() + inset, 0, list->width() - viewport.right() - 1 + inset, 0);
}

bool FilterEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == list->viewport() && event->type() == QEvent::Resize) fitItems();
    return QWidget::eventFilter(watched, event);
}

void FilterEditor::setGroupFolded(bool unfolded)
{
    groupUnfolded = unfolded;
    groupFold->setArrowType(unfolded ? Qt::DownArrow : Qt::RightArrow);
    list->setVisible(unfolded && active);
}

// The cards whose name holds the search text stay; the others are hidden (not removed: their settings and order stay)
void FilterEditor::applySearch()
{
    const QString text = search->text().trimmed();
    for (int row = 0; row < list->count(); ++row) {
        const auto *card = dynamic_cast<const FilterCard *>(list->itemWidget(list->item(row)));
        list->item(row)->setHidden(!text.isEmpty() && !(card && card->name->text().contains(text, Qt::CaseInsensitive)));
    }
}

void FilterEditor::setFitContent(bool on)
{
    fitContent = on;
    if (!on) {
        list->setMinimumHeight(0);
        list->setMaximumHeight(QWIDGETSIZE_MAX);
    }
    fitItems();
}

void FilterEditor::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitItems();
}

void FilterEditor::rebuild()
{
    rebuilding = true;
    list->clear();
    curveLanes.clear();
    envelopeCurves.clear();
    for (size_t i = 0; i < filters.size(); ++i) addCard(int(i));
    fitItems();
    applySearch();
    rebuilding = false;
}

void FilterEditor::addCard(int index)
{
    auto *item = new QListWidgetItem(list);
    item->setData(Qt::UserRole, index);
    auto *card = new FilterCard(filters[size_t(index)], open[size_t(index)], index);
    card->setObjectName("filterCard");
    card->name->setObjectName(QStringLiteral("filterName%1").arg(index));
    card->enabled->setObjectName(QStringLiteral("filterOn%1").arg(index));
    card->remove->setObjectName(QStringLiteral("removeFilter%1").arg(index));
    card->setAttribute(Qt::WA_StyledBackground);
    card->setStyleSheet("QWidget#filterCard { border:1px solid palette(mid); border-radius:5px; }");
    list->setItemWidget(item, card);
    connect(card->fold, &QToolButton::clicked, this, [this, card, index] {
        const bool unfolded = !card->unfolded;
        card->unfolded = unfolded;
        open[size_t(index)] = unfolded;
        card->body->setVisible(unfolded);
        card->fold->setArrowType(unfolded ? Qt::DownArrow : Qt::RightArrow);
        card->layout()->activate();
        fitItems();
    });
    if (spec.decorate) spec.decorate(index, "enable", nullptr, card->enabled);
    connect(card->enabled, &QCheckBox::toggled, this, [this, index](bool on) {
        filters[size_t(index)].enabled = on;
        edited(true, "Change Filter");
    });
    connect(card->remove, &QToolButton::clicked, this, [this, index] {
        QTimer::singleShot(0, this, [this, index] {
            filters.erase(filters.begin() + index);
            open.erase(open.begin() + index);
            rebuild();
            edited(true, "Remove Filter");
        });
    });
    card->rename = [this, index] {
        if (index >= int(filters.size())) return;
        bool ok = false;
        const QString text = QInputDialog::getText(this, "Rename Filter", "Name (empty: its type)", QLineEdit::Normal, filters[size_t(index)].name, &ok);
        if (ok) renameFilter(index, text.trimmed());
    };
    const auto &stage = filters[size_t(index)];
    auto *body = static_cast<QVBoxLayout *>(card->body->layout());
    const auto addRow = [&](QWidget *label, QWidget *field) {
        auto *row = new QHBoxLayout;
        label->setMinimumWidth(64);
        row->addWidget(label);
        row->addWidget(field, 1);
        body->addLayout(row);
        ++card->rows;
    };
    const auto addExtra = [&](QWidget *widget, int height) {
        body->addWidget(widget);
        ++card->extras;
        card->extraHeight += height;
    };
    if (stage.kind == InteractionFilter::Math) {
        auto *operation = new QComboBox;
        for (int op = 0; op < kMathOpCount; ++op) operation->addItem(mathOpName(MathOp(op)), op);
        operation->setCurrentIndex(int(stage.op));
        operation->setObjectName(QStringLiteral("filterOp%1").arg(index));
        addRow(new QLabel("Operation"), operation);
        if (spec.decorate) spec.decorate(index, "op", nullptr, operation);
        connect(operation, &QComboBox::activated, this, [this, index, operation](int) {
            filters[size_t(index)].op = MathOp(operation->currentData().toInt());
            edited(true, "Change Filter");
            QTimer::singleShot(0, this, [this] { rebuild(); }); // its value is there only for the operations that use one
        });
    }
    const auto [srcLo, srcHi] = spanBefore(index);
    const double tgtLo = std::isnan(spec.targetLo) ? spec.lo : spec.targetLo, tgtHi = std::isnan(spec.targetHi) ? spec.hi : spec.targetHi;
    for (int k = 0; k < kFilterSettingCount; ++k) {
        const auto setting = interactionFilterSetting(stage.kind, k);
        if (setting.name.isEmpty()) continue;
        if (stage.kind == InteractionFilter::Math && !mathOpUsesValue(stage.op)) continue;
        // A Remap's In slides over the range of what comes in, its Out over the signal's own range
        const bool remap = stage.kind == InteractionFilter::Remap;
        const double from = remap ? (k < 2 ? srcLo : tgtLo) : setting.min, to = remap ? (k < 2 ? srcHi : tgtHi) : setting.max;
        auto *field = new SliderField;
        field->setMutedFill(true);
        field->setDecimals(stage.kind == InteractionFilter::Steps ? 0 : 3);
        field->setRange(std::min(from, to), std::max(from, to));
        field->setTypedRange(-1e6, 1e6); // any value can be typed: a filter's setting has no limit of its own
        field->setSingleStep(std::max(0.001, std::abs(to - from) / 100));
        field->setSuffix(setting.suffix);
        field->setValue(stage.setting(k));
        field->setObjectName(QStringLiteral("filter%1%2").arg(index).arg(QChar('a' + k)));
        const double def = !remap ? setting.def : k == 0 ? srcLo : k == 1 ? srcHi : k == 2 ? tgtLo : tgtHi;
        auto *label = new ResetLabel(setting.name);
        label->setToolTip("Double-click: back to its default");
        label->reset = [this, index, k, def, field] {
            field->setValue(def);
            editStage(index, [k, def](InteractionStage &s) { s.setting(k) = def; }, "Reset Filter", {}, true);
        };
        addRow(label, field);
        if (spec.decorate) spec.decorate(index, QString(QChar('a' + k)), label, field);
        connect(field, &SliderField::valueEdited, this, [this, index, k](double v) {
            editStage(index, [k, v](InteractionStage &s) { s.setting(k) = v; }, "Change Filter", QStringLiteral("filter%1/%2").arg(index).arg(k), false);
        });
        connect(field, &SliderField::editingFinished, this, [this, index, k](double v) {
            editStage(index, [k, v](InteractionStage &s) { s.setting(k) = v; }, "Change Filter", QStringLiteral("filter%1/%2").arg(index).arg(k), true);
        });
    }
    if (stage.kind == InteractionFilter::Envelope) { // in the hand: the four settings above follow it
        auto *curve = new curveview::AdsrCurve;
        curve->longest = 5;
        curve->showScope = true;
        curve->setMinimumHeight(curve->minimumHeight() + 54);
        envelopeCurves.push_back({index, curve});
        curveview::AdsrCurve::Values shape;
        shape.attack = stage.a;
        shape.decay = stage.b;
        shape.sustain = stage.c;
        shape.release = stage.d;
        curve->setValues(shape);
        curve->edited = [this, card, index](const curveview::AdsrCurve::Values &v) {
            const double values[4] = {v.attack, v.decay, v.sustain, v.release};
            for (int which = 0; which < 4; ++which)
                if (auto *field = card->body->findChild<SliderField *>(QStringLiteral("filter%1%2").arg(index).arg(QChar('a' + which)))) {
                    const QSignalBlocker quiet(field);
                    field->setValue(values[which]);
                }
            editStage(index, [v](InteractionStage &s) {
                s.a = v.attack;
                s.b = v.decay;
                s.c = v.sustain;
                s.d = v.release;
            }, "Change Filter", QStringLiteral("filter%1/curve").arg(index), false);
        };
        addExtra(curve, curve->minimumHeight());
    }
    if (stage.kind == InteractionFilter::Curve) {
        // The curve editor, its whole square shown (0..1 in, 0..1 out, a margin around); the signal that goes in marks it
        auto *straight = new QPushButton("Straight");
        straight->setToolTip("Back to a straight line");
        addExtra(straight, 26);
        connect(straight, &QPushButton::clicked, this, [this, index] {
            editStage(index, [](InteractionStage &s) { s.curve = Interaction::straightCurve(); }, "Reset Curve", {}, true);
            QTimer::singleShot(0, this, [this] { rebuild(); });
        });
        auto *lane = new curveview::CurveLane;
        lane->setObjectName(QStringLiteral("filterCurve%1").arg(index));
        lane->setTrack(stage.curve, 1.0, 0.0, 1.0);
        lane->setView(-0.03, 1.03, -0.08, 1.08);
        lane->setOwnView(true); // the zoom and the pan are kept by the card
        lane->setFixedHeight(200);
        lane->setToolTip("Across: what comes in · up: what goes out. Click to add a key, drag it, "
                         "Ctrl/⌘+click or Shift+drag to select several, double-click to remove it; right-click: its curve (easing, Bézier, hold)");
        addExtra(lane, 200);
        // The value axis, its min and max: the wheel's zoom and the middle drag's pan move the same two numbers
        auto *range = new QWidget;
        auto *line = new QHBoxLayout(range);
        line->setContentsMargins(0, 0, 0, 0);
        auto *low = new QDoubleSpinBox;
        auto *high = new QDoubleSpinBox;
        low->setObjectName(QStringLiteral("filterCurveMin%1").arg(index));
        high->setObjectName(QStringLiteral("filterCurveMax%1").arg(index));
        for (QDoubleSpinBox *box : {low, high}) {
            box->setRange(-1e6, 1e6);
            box->setDecimals(3);
            box->setKeyboardTracking(false);
        }
        low->setToolTip("The lowest value shown");
        high->setToolTip("The highest value shown");
        const auto showRange = [lane, low, high] {
            const QSignalBlocker a(low), b(high);
            low->setValue(lane->visibleLo());
            high->setValue(lane->visibleHi());
        };
        showRange();
        const auto applyRange = [lane, low, high, showRange] {
            lane->setValueRange(low->value(), high->value());
            showRange(); // an empty range (min not below max) is refused: the lane's own shown
        };
        connect(low, qOverload<double>(&QDoubleSpinBox::valueChanged), lane, applyRange);
        connect(high, qOverload<double>(&QDoubleSpinBox::valueChanged), lane, applyRange);
        auto *fit = new QPushButton("Fit");
        fit->setObjectName(QStringLiteral("filterCurveFit%1").arg(index));
        fit->setToolTip("Show the whole curve: across 0..1, the values from the lowest key to the highest");
        line->addWidget(new QLabel("Min"));
        line->addWidget(low, 1);
        line->addWidget(new QLabel("Max"));
        line->addWidget(high, 1);
        line->addWidget(fit);
        addExtra(range, 26);
        connect(lane, &curveview::CurveLane::zoomValue, lane, [showRange](double, double) { showRange(); });
        connect(lane, &curveview::CurveLane::panValue, lane, [showRange](double) { showRange(); });
        connect(fit, &QPushButton::clicked, lane, [lane, showRange] {
            lane->fitView();
            showRange();
        });
        curveLanes.push_back({index, lane});
        connect(lane, &curveview::CurveLane::edited, this, [this, index](const AnimTrack &t, int gesture) {
            editStage(index, [t](InteractionStage &s) {
                s.curve.keys = t.keys;
                for (AnimKey &key : s.curve.keys) key.t = std::clamp(key.t, 0.0, 1.0);
            }, "Edit Curve", gesture ? QStringLiteral("curve%1/%2").arg(index).arg(gesture) : QString(), true);
        });
    }
    if (spec.extra) {
        if (auto *widget = spec.extra(index, stage)) addExtra(widget, widget->sizeHint().height());
    }
    card->layout()->activate();
}

void FilterEditor::editStage(int index, const std::function<void(InteractionStage &)> &fn, const QString &text, const QString &merge, bool final)
{
    if (index < 0 || index >= int(filters.size())) return;
    fn(filters[size_t(index)]);
    edited(final, text, merge);
}

void FilterEditor::renameFilter(int index, const QString &name)
{
    if (index < 0 || index >= int(filters.size())) return;
    filters[size_t(index)].name = name;
    rebuild();
    edited(true, "Rename Filter");
}

// What a filter does to the range of the signal: a Remap writes its Out range, a Clamp keeps its two ends, the filters that
// give 0 to 1 give that; the others leave it as it is
std::pair<double, double> FilterEditor::spanAfter(const FilterChain &chain, double lo, double hi, size_t count)
{
    std::pair<double, double> span{lo, hi};
    for (size_t k = 0; k < chain.size() && k < count; ++k)
        span = chain[k].outputSpan(span);
    return span;
}

std::pair<double, double> FilterEditor::spanBefore(int index) const { return spanAfter(filters, spec.lo, spec.hi, size_t(index)); }

} // namespace pxs::filterview
