#pragma once

#include <QListWidget>
#include <functional>

class QCheckBox;
class QLabel;
class QProgressBar;
class QToolButton;
class QVBoxLayout;

namespace pxs {

class ChainCardList;

// The shared controls of a chain stage. Editors supply the settings and the
// value shown by the meter, and decide which cards are open.
class ChainCard : public QWidget {
public:
    explicit ChainCard(const QString &title);
    void setExpanded(bool expanded);
    bool expanded() const;
    virtual int chainHeight() const;
    void addSettingRow(QWidget *label, QWidget *field);
    static constexpr int sideMargin = 6;
    static QProgressBar *createMeter(const QString &name, const QString &tooltip);
    QProgressBar *addMeter(const QString &name, const QString &tooltip);
    // The card highlighted as part of the editor's selection
    void setSelected(bool selected);
    // A click that did not become a drag, with the keyboard modifiers held (the editor decides what it selects)
    std::function<void(Qt::KeyboardModifiers)> clicked;

protected:
    QToolButton *fold, *remove;
    QCheckBox *enabled;
    QLabel *name;
    QWidget *body;

    bool eventFilter(QObject *, QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    friend class ChainCardList;
    ChainCardList *list{};
    QLabel *grip;
    QVBoxLayout *column;
    QPoint pressed{-1, -1};
    bool clickPending{false};
    int dragTarget{-1};
};

class ChainCardList final : public QListWidget {
public:
    explicit ChainCardList(QWidget *parent = nullptr);
    void addCard(ChainCard *card);
    void fitCards();
    void revealCard(const ChainCard *card);
    std::function<void(int from, int to)> moveCard;

protected:
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    friend class ChainCard;
    ChainCard *sourceCard(const QDropEvent *) const;
    int insertionRow(int y) const;
    int rowOf(const ChainCard *card) const; // -1: taken out of the list, about to go
    void requestMove(ChainCard *, int to);
    int dropRow{-1};
};

}
