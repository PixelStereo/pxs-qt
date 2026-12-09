#include "pxs/RowWidgets.h"

#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QTreeWidget>
#include <QWheelEvent>

namespace pxs {

namespace {
constexpr int kAsked = Qt::UserRole + 77; // in the item, so that it goes with it when the tree is cleared
}

RowWidgets::RowWidgets(QTreeWidget &tree, int column, Maker make) : QObject(&tree), m_tree(tree), m_column(column), m_make(std::move(make))
{
    const auto later = [this] { schedule(); };
    connect(tree.verticalScrollBar(), &QScrollBar::valueChanged, this, later);
    connect(&tree, &QTreeWidget::itemExpanded, this, later);
    connect(&tree, &QTreeWidget::itemCollapsed, this, later);
    connect(tree.model(), &QAbstractItemModel::rowsInserted, this, later);
    connect(tree.model(), &QAbstractItemModel::modelReset, this, later);
    tree.viewport()->installEventFilter(this);
    tree.installEventFilter(this);
    schedule();
}

void RowWidgets::schedule()
{
    if (m_scheduled) return;
    m_scheduled = true;
    QTimer::singleShot(0, this, [this] {
        m_scheduled = false;
        furnish();
    });
}

void RowWidgets::furnish()
{
    if (!m_tree.isVisible()) return;
    m_tree.doItemsLayout(); // the heights of the rows with their widgets, the rows a filter hid: the tree lays them out late
    const int bottom = m_tree.viewport()->height();
    bool made = false;
    for (QTreeWidgetItem *item = m_tree.itemAt(0, 0); item && m_tree.visualItemRect(item).top() < bottom; item = m_tree.itemBelow(item)) {
        if (item->data(m_column, kAsked).toBool()) continue;
        furnish(item);
        made = true;
    }
    if (made) schedule(); // the rows are taller with their widgets: more or fewer are on screen
}

void RowWidgets::furnish(QTreeWidgetItem *item)
{
    if (item->data(m_column, kAsked).toBool()) return;
    item->setData(m_column, kAsked, true);
    QWidget *widget = m_make(item);
    if (!widget) return;
    widget->installEventFilter(this);
    const QList<QWidget *> inside = widget->findChildren<QWidget *>();
    for (QWidget *w : inside)
        if (w->window() == widget->window()) w->installEventFilter(this); // not the list of a menu, a window of its own
    item->setText(m_column, QString());
    m_tree.setItemWidget(item, m_column, widget);
}

bool RowWidgets::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Resize:
    case QEvent::Show:
        if (watched == &m_tree || watched == m_tree.viewport()) schedule();
        return false;
    case QEvent::Wheel: {
        if (watched == &m_tree || watched == m_tree.viewport()) return false;
        // To the tree, as if it were over its own rows
        const auto *wheel = static_cast<QWheelEvent *>(event);
        QWidget *view = m_tree.viewport();
        QWheelEvent copy(view->mapFromGlobal(wheel->globalPosition()), wheel->globalPosition(), wheel->pixelDelta(), wheel->angleDelta(),
                         wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source());
        QCoreApplication::sendEvent(view, &copy);
        event->accept();
        return true;
    }
    default: return false;
    }
}

} // namespace pxs
