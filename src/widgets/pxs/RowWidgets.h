#pragma once
// The widgets in the rows of a tree, made when a row is first on screen. A tree of thousands of parameters costs what is seen of it, not
// what it holds; a row that is not asked yet has no widget, and once it has one it keeps it. Where the tree is scrolled, expanded, resized,
// filled or emptied, the rows on screen are asked; what hides rows without telling the tree (a filter calling setHidden) calls `schedule`.
// The wheel over a widget of a row scrolls the tree: it never moves a value passing under the pointer.
#include <QObject>
#include <functional>

class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace pxs {

class RowWidgets : public QObject
{
    Q_OBJECT
public:
    // `make` gives the widget of a row in `column`, or none for a row that has none. It is asked once for each row, and the row's text in that
    // column is cleared when it has one. The widget belongs to the tree.
    using Maker = std::function<QWidget *(QTreeWidgetItem *)>;
    RowWidgets(QTreeWidget &tree, int column, Maker make);

    void furnish();                       // the rows on screen that were not asked yet, now
    void furnish(QTreeWidgetItem *item);  // this row, now, whether on screen or not
    void schedule();                      // furnish() at the next turn of the event loop, once however many times it is called

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QTreeWidget &m_tree;
    int m_column;
    Maker m_make;
    bool m_scheduled = false;
};

} // namespace pxs
