#pragma once
// The targets of a track or an interaction, the same in every application: one tab per target, the first one the track's own
// ("Shared filters" for a timeline). A right-click on a tab adds a target (the menu the host gives) or removes it (from
// `setRemovableFrom` on); a "+" beside the tabs adds one too. The host names the tabs and builds the add menu.
#include <QStringList>
#include <QWidget>

#include <functional>

class QMenu;
class QTabBar;

namespace pxs::filterview {

class TargetChooser : public QWidget
{
    Q_OBJECT
public:
    explicit TargetChooser(QWidget *parent = nullptr);

    // The tabs, and the one shown
    void setEntries(const QStringList &labels, int current);
    int current() const;
    // From this tab on, the right-click removes it (-1: none can be removed)
    void setRemovableFrom(int first);
    // The menu that adds a target, filled by the host when it opens (right-click on a tab, or the "+")
    void setAddMenu(std::function<void(QMenu *)> build);

signals:
    void selected(int index);        // a tab was chosen
    void removeRequested(int index); // "Remove Target" on this tab

private:
    void showAddMenu(QWidget *anchor, const QPoint &at);

    QTabBar *m_tabs;
    int m_removableFrom = -1;
    std::function<void(QMenu *)> m_build;
};

} // namespace pxs::filterview
