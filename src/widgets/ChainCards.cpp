#include <pxs/Theme.h>
#include <pxs/ChainCards.h>

#include <QApplication>
#include <QCheckBox>
#include <QDrag>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QScrollBar>
#include <QStyle>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace pxs {
namespace {
constexpr auto chainCardMime = "application/x-pxs-chain-card";
}

ChainCard::ChainCard(const QString &title)
{
    setProperty("role", "chainCard");
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(pxs::resolve(QStringLiteral("QWidget[role=chainCard] { border:1px solid palette(mid); border-radius:@radius-m; }"
                  "QWidget[role=chainCard][selected=true] { border:2px solid palette(highlight); }"), pxs::current()));
    column = new QVBoxLayout(this);
    column->setContentsMargins(sideMargin, pxs::tokens::kSpaceXs, sideMargin, pxs::tokens::kSpaceXs);
    column->setSpacing(pxs::tokens::kSpaceXs);
    auto *header = new QHBoxLayout;
    grip = new QLabel(QStringLiteral("⋮⋮"));
    grip->setObjectName("chainGrip");
    grip->setCursor(Qt::OpenHandCursor);
    grip->setFocusPolicy(Qt::StrongFocus);
    grip->setAccessibleName(tr("Reorder %1").arg(title));
    grip->setToolTip(tr("Drag to reorder, or press Up and Down when focused"));
    grip->installEventFilter(this);
    header->addWidget(grip);
    fold = new QToolButton;
    fold->setAutoRaise(true);
    fold->setCheckable(true);
    fold->setAccessibleName(tr("Show or hide %1 settings").arg(title));
    fold->setToolTip(fold->accessibleName());
    header->addWidget(fold);
    enabled = new QCheckBox;
    enabled->setAccessibleName(tr("Enable %1").arg(title));
    header->addWidget(enabled);
    name = new QLabel(title);
    name->setAttribute(Qt::WA_TransparentForMouseEvents);
    header->addWidget(name, 1);
    remove = new QToolButton;
    remove->setAutoRaise(true);
    remove->setText(QStringLiteral("×"));
    remove->setAccessibleName(tr("Remove %1").arg(title));
    remove->setToolTip(remove->accessibleName());
    header->addWidget(remove);
    column->addLayout(header);

    body = new QWidget;
    auto *settings = new QVBoxLayout(body);
    settings->setContentsMargins(pxs::tokens::kSpaceXl, 0, 0, 0);
    settings->setSpacing(pxs::tokens::kSpaceXs);
    column->addWidget(body);
    setExpanded(false);
}

void ChainCard::setExpanded(bool expanded)
{
    const QSignalBlocker blocker(fold);
    fold->setChecked(expanded);
    fold->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    body->setVisible(expanded);
}

bool ChainCard::expanded() const { return !body->isHidden(); }
int ChainCard::chainHeight() const { return column->sizeHint().height(); }

void ChainCard::addSettingRow(QWidget *label, QWidget *field)
{
    auto *row = new QHBoxLayout;
    label->setMinimumWidth(64);
    row->addWidget(label);
    row->addWidget(field, 1);
    static_cast<QVBoxLayout *>(body->layout())->addLayout(row);
}

QProgressBar *ChainCard::createMeter(const QString &name, const QString &tooltip)
{
    auto *meter = new QProgressBar;
    meter->setObjectName(name);
    meter->setProperty("role", "signalMeter");
    meter->setRange(0, 1000);
    meter->setFixedHeight(20);
    meter->setAlignment(Qt::AlignCenter);
    meter->setFormat(QStringLiteral("—"));
    meter->setToolTip(tooltip);
    return meter;
}

QProgressBar *ChainCard::addMeter(const QString &meterName, const QString &tooltip)
{
    auto *meter = createMeter(meterName, tooltip);
    column->addWidget(meter);
    return meter;
}

bool ChainCard::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != grip) return QWidget::eventFilter(watched, event);
    if (event->type() == QEvent::KeyPress && list) {
        const auto key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            list->requestMove(this, list->rowOf(this) + (key == Qt::Key_Up ? -1 : 1));
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ChainCard::setSelected(bool selected)
{
    if (property("selected").toBool() == selected) return;
    setProperty("selected", selected);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void ChainCard::mouseReleaseEvent(QMouseEvent *event)
{
    const bool click = clickPending && event->button() == Qt::LeftButton;
    clickPending = false;
    pressed = {-1, -1};
    if (click && clicked) clicked(event->modifiers());
    QWidget::mouseReleaseEvent(event);
}

void ChainCard::mousePressEvent(QMouseEvent *event)
{
    const auto at = event->position().toPoint();
    clickPending = event->button() == Qt::LeftButton;
    pressed = {-1, -1};
    if (event->button() == Qt::LeftButton) {
        if (grip->geometry().contains(at) || name->geometry().contains(at)) pressed = at;
        event->accept(); // the release tells it was a click
        return;
    }
    QWidget::mousePressEvent(event);
}

void ChainCard::mouseMoveEvent(QMouseEvent *event)
{
    if (!list || !(event->buttons() & Qt::LeftButton) || pressed.x() < 0
        || (event->position().toPoint() - pressed).manhattanLength() < QApplication::startDragDistance()) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    clickPending = false;
    auto *mime = new QMimeData;
    mime->setData(chainCardMime, QByteArray{});
    auto *drag = new QDrag(this);
    drag->setMimeData(mime);
    const QPixmap picture = grab();
    QPixmap faded(picture.size());
    faded.setDevicePixelRatio(picture.devicePixelRatio());
    faded.fill(Qt::transparent);
    {
        QPainter painter(&faded);
        painter.setOpacity(0.7);
        painter.drawPixmap(0, 0, picture);
    }
    drag->setPixmap(faded);
    drag->setHotSpot(pressed);
    pressed = {-1, -1};
    dragTarget = -1;
    const QPointer<ChainCard> source(this);
    const QPointer<QDrag> pendingDrag(drag);
    const auto action = drag->exec(Qt::MoveAction);
    if (pendingDrag) pendingDrag->deleteLater();
    if (action == Qt::MoveAction && source)
        list->requestMove(this, dragTarget);
}

ChainCardList::ChainCardList(QWidget *parent) : QListWidget(parent)
{
    setProperty("role", "chainCards");
    setSelectionMode(NoSelection);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setSpacing(pxs::tokens::kSpaceXs);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDragEnabled(false);
    setDropIndicatorShown(false);
}

void ChainCardList::addCard(ChainCard *card)
{
    card->list = this;
    setItemWidget(new QListWidgetItem(this), card);
    card->show();
}

void ChainCardList::fitCards()
{
    const int width = std::max(120, viewport()->width() - 2 * spacing());
    for (int row = 0; row < count(); ++row)
        if (auto *card = dynamic_cast<ChainCard *>(itemWidget(item(row))))
            item(row)->setSizeHint(QSize(width, card->chainHeight()));
}

void ChainCardList::revealCard(const ChainCard *card) { scrollToItem(item(rowOf(card))); }

int ChainCardList::rowOf(const ChainCard *card) const
{
    for (int row = 0; row < count(); ++row)
        if (itemWidget(item(row)) == card) return row;
    return -1;
}

void ChainCardList::resizeEvent(QResizeEvent *event)
{
    QListWidget::resizeEvent(event);
    fitCards();
}

ChainCard *ChainCardList::sourceCard(const QDropEvent *event) const
{
    auto *card = dynamic_cast<ChainCard *>(event->source());
    return card && card->list == this && event->mimeData()->hasFormat(chainCardMime) ? card : nullptr;
}

void ChainCardList::dragEnterEvent(QDragEnterEvent *event)
{
    if (sourceCard(event)) event->acceptProposedAction();
}

void ChainCardList::dragMoveEvent(QDragMoveEvent *event)
{
    if (!sourceCard(event)) return;
    const int y = int(event->position().y());
    if (y < 24) verticalScrollBar()->setValue(verticalScrollBar()->value() - 12);
    else if (y > viewport()->height() - 24) verticalScrollBar()->setValue(verticalScrollBar()->value() + 12);
    dropRow = insertionRow(y);
    viewport()->update();
    event->acceptProposedAction();
}

void ChainCardList::dragLeaveEvent(QDragLeaveEvent *)
{
    dropRow = -1;
    viewport()->update();
}

void ChainCardList::dropEvent(QDropEvent *event)
{
    auto *card = sourceCard(event);
    if (!card) return;
    const int before = insertionRow(int(event->position().y()));
    dropRow = -1;
    viewport()->update();
    event->acceptProposedAction();
    card->dragTarget = before > rowOf(card) ? before - 1 : before;
}

void ChainCardList::requestMove(ChainCard *card, int to)
{
    const int from = rowOf(card);
    if (from < 0 || to < 0 || to >= count() || to == from) return;
    const bool hadFocus = card->grip->hasFocus();
    // Let the drag finish before the host replaces its widgets.
    QTimer::singleShot(0, card, [this, from, to, hadFocus] {
        const QPointer<ChainCardList> active(this);
        if (moveCard) moveCard(from, to);
        if (active && hadFocus && to < count())
            if (auto *moved = dynamic_cast<ChainCard *>(itemWidget(item(to)))) moved->grip->setFocus();
    });
}

int ChainCardList::insertionRow(int y) const
{
    for (int row = 0; row < count(); ++row)
        if (!item(row)->isHidden() && y < visualItemRect(item(row)).center().y()) return row;
    return count();
}

void ChainCardList::paintEvent(QPaintEvent *event)
{
    QListWidget::paintEvent(event);
    if (dropRow < 0) return;
    int previous = count() - 1;
    while (previous >= 0 && item(previous)->isHidden()) --previous;
    const int y = dropRow < count() ? visualItemRect(item(dropRow)).top() - 2
                                   : previous >= 0 ? visualItemRect(item(previous)).bottom() + 2 : 0;
    QPainter painter(viewport());
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::Link));
    painter.drawRoundedRect(QRect(2, y - 1, viewport()->width() - 4, 3), 1.5, 1.5);
}

}
