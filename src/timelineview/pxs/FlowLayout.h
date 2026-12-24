#pragma once
// A row of widgets that wraps onto further rows when the width runs out: its minimum width is the widest
// widget's, not the sum of them all, so a toolbar in a narrow pane wraps instead of forcing the pane wider.

#include <QLayout>
#include <QWidget>
#include <QWidgetItem>

namespace pxs {

class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(QWidget *parent = nullptr, int spacing = 6) : QLayout(parent) { setSpacing(spacing); }
    ~FlowLayout() override
    {
        while (QLayoutItem *item = takeAt(0)) delete item;
    }

    void addItem(QLayoutItem *item) override { m_items.append(item); }
    void addWidget(QWidget *w)
    {
        addChildWidget(w);
        m_items.append(new QWidgetItem(w));
    }
    int count() const override { return int(m_items.size()); }
    QLayoutItem *itemAt(int i) const override { return i >= 0 && i < m_items.size() ? m_items.at(i) : nullptr; }
    QLayoutItem *takeAt(int i) override { return i >= 0 && i < m_items.size() ? m_items.takeAt(i) : nullptr; }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return layoutRows(QRect(0, 0, width, 0), true); }
    void setGeometry(const QRect &rect) override
    {
        QLayout::setGeometry(rect);
        layoutRows(rect, false);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override
    {
        QSize size;
        for (const QLayoutItem *item : m_items) size = size.expandedTo(item->minimumSize());
        const QMargins m = contentsMargins();
        return size + QSize(m.left() + m.right(), m.top() + m.bottom());
    }

private:
    // Places the items row by row inside rect; returns the height used (only measured when testOnly)
    int layoutRows(const QRect &rect, bool testOnly) const
    {
        const QMargins m = contentsMargins();
        const QRect area = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
        int x = area.x(), y = area.y(), rowHeight = 0;
        for (QLayoutItem *item : m_items) {
            if (item->isEmpty()) continue; // hidden
            const QSize hint = item->sizeHint();
            // Too wide for the row: start a new one, unless it is the first item of the row
            if (x > area.x() && x + hint.width() > area.right() + 1) {
                x = area.x();
                y += rowHeight + spacing();
                rowHeight = 0;
            }
            const int width = qMin(hint.width(), qMax(area.width(), item->minimumSize().width()));
            if (!testOnly) item->setGeometry(QRect(QPoint(x, y), QSize(width, hint.height())));
            x += width + spacing();
            rowHeight = qMax(rowHeight, hint.height());
        }
        return y + rowHeight - rect.y() + m.bottom();
    }

    QList<QLayoutItem *> m_items;
};

} // namespace pxs
