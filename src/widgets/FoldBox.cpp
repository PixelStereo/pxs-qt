#include "pxs/FoldBox.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QSettings>
#include <QStyleOptionGroupBox>

namespace pxs {

namespace {
// The box's option, as the style lays its frame, title and contents out
QStyleOptionGroupBox optionOf(const QGroupBox *box)
{
    QStyleOptionGroupBox opt;
    opt.initFrom(box);
    opt.rect = box->rect();
    opt.text = box->title();
    opt.lineWidth = 1;
    opt.midLineWidth = 0;
    opt.textAlignment = Qt::AlignLeft;
    opt.subControls = QStyle::SC_GroupBoxFrame | QStyle::SC_GroupBoxLabel | QStyle::SC_GroupBoxContents;
    return opt;
}
} // namespace

FoldBox::FoldBox(const QString &title, bool foldedByDefault, QWidget *parent)
    : QGroupBox(title, parent)
{
    // The sheets leave room for the chevron before the title (QGroupBox[foldBox="true"]::title { left: ... })
    setProperty("foldBox", true);
    setMouseTracking(true);
    setFolded(QSettings().value(settingsKey(), foldedByDefault).toBool());
}

QString FoldBox::settingsKey() const { return QStringLiteral("fold/") + title(); }

void FoldBox::setFolded(bool folded)
{
    m_folded = folded;
    if (folded) {
        setMinimumHeight(headerHeight() + 2);
        setMaximumHeight(headerHeight() + 2);
    } else {
        setMinimumHeight(0);
        setMaximumHeight(QWIDGETSIZE_MAX);
    }
    updateGeometry();
    update();
}

int FoldBox::headerHeight() const
{
    const QStyleOptionGroupBox opt = optionOf(this);
    return style()->subControlRect(QStyle::CC_GroupBox, &opt, QStyle::SC_GroupBoxContents, this).top();
}

QRect FoldBox::labelRect() const
{
    const QStyleOptionGroupBox opt = optionOf(this);
    return style()->subControlRect(QStyle::CC_GroupBox, &opt, QStyle::SC_GroupBoxLabel, this);
}

void FoldBox::paintEvent(QPaintEvent *event)
{
    QGroupBox::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(palette().color(QPalette::Link), 1.6));
    // The chevron stands before the title, as a disclosure triangle does: right when folded, down when open
    const QRect label = labelRect();
    const QPointF c(label.left() - 10, label.center().y());
    if (m_folded)
        painter.drawPolyline(QPolygonF({QPointF(c.x() - 2, c.y() - 4), QPointF(c.x() + 2, c.y()), QPointF(c.x() - 2, c.y() + 4)}));
    else
        painter.drawPolyline(QPolygonF({QPointF(c.x() - 4, c.y() - 2), QPointF(c.x(), c.y() + 2), QPointF(c.x() + 4, c.y() - 2)}));
}

void FoldBox::mouseMoveEvent(QMouseEvent *event)
{
    setCursor(event->position().y() < headerHeight() ? Qt::PointingHandCursor : Qt::ArrowCursor); // the title row folds
    QGroupBox::mouseMoveEvent(event);
}

void FoldBox::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->position().y() < headerHeight()) {
        setFolded(!m_folded);
        QSettings().setValue(settingsKey(), m_folded);
        event->accept();
        return;
    }
    QGroupBox::mousePressEvent(event);
}

} // namespace pxs
