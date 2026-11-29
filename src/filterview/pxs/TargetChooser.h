#pragma once
// The line that chooses what a track or an interaction drives, the same in every application: a list of its targets (the first
// one is the track's own), an "Add Target…" button that fills the menu the host gives, and "Remove Target" for the ones after the
// first (`setRemovableFrom`). The host names the entries and builds the menu; the line does the layout.
#include <QStringList>
#include <QWidget>

#include <functional>

class QComboBox;
class QMenu;
class QPushButton;

namespace pxs::filterview {

class TargetChooser : public QWidget
{
    Q_OBJECT
public:
    explicit TargetChooser(QWidget *parent = nullptr);

    // The entries, and the one shown
    void setEntries(const QStringList &labels, int current);
    int current() const;
    // From this entry on, "Remove Target" removes the entry shown (-1: none can be removed)
    void setRemovableFrom(int first);
    // The menu of "Add Target…", filled by the host when it opens
    void setAddMenu(std::function<void(QMenu *)> build);
    // The line's own labels (the host may translate them)
    void setAddLabel(const QString &text);

signals:
    void selected(int index);       // the entry shown was chosen
    void removeRequested(int index); // "Remove Target" on this entry

private:
    QComboBox *m_chain;
    QPushButton *m_add;
    QPushButton *m_remove;
    int m_removableFrom = -1;
    std::function<void(QMenu *)> m_build;
};

} // namespace pxs::filterview
