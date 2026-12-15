#pragma once
// A titled group whose contents fold away, as filter cards do: a click on its title row, or on the chevron at its
// right, shows or hides them. Folded, the box is as high as its title row and the contents are clipped: they keep their state, and
// they are laid out as they were when it opens again. The fold is kept per title (or per settings key), and `foldedByDefault` holds
// until the user folds or unfolds it.
#include <QGroupBox>

namespace pxs {

class FoldBox : public QGroupBox
{
public:
    explicit FoldBox(const QString &title, bool foldedByDefault = false, QWidget *parent = nullptr);

    bool folded() const { return m_folded; }
    void setFolded(bool folded); // stores nothing: the state is kept when the user clicks the title

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    bool event(QEvent *event) override; // Space or Enter on the title folds, as a click does (a checkable box: Enter only)

private:
    void toggle(); // by the user: kept
    int headerHeight() const; // the title row: the contents start below it
    QRect labelRect() const;
    QString settingsKey() const;
    bool m_folded = false;
};

} // namespace pxs
