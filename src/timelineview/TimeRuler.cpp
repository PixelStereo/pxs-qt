#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// TimeRuler

TimeRuler::TimeRuler(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(22);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QCoreApplication::translate("pxs", "Click or drag: go to that time (the values follow) · ⌘/Ctrl+wheel: zoom · wheel: move"));
}

void TimeRuler::setDuration(double d)
{
    m_duration = std::max(0.05, d);
    update();
}

void TimeRuler::setView(double t0, double t1)
{
    m_t0 = t0;
    m_t1 = std::max(t0 + 1e-6, t1);
    update();
}

void TimeRuler::setPlayhead(double position, bool shown)
{
    if (std::abs(position - m_playhead) < 1e-6 && shown == m_shown) return;
    m_playhead = position;
    m_shown = shown;
    update();
}

double TimeRuler::tOf(double x) const
{
    const double m = CurveLane::kMargin;
    return std::clamp(m_t0 + (x - m) / std::max(1.0, width() - 2 * m) * (m_t1 - m_t0), 0.0, m_duration);
}

void TimeRuler::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), pxs::current().alternate);
    const double m = CurveLane::kMargin, w = width() - 2 * m;
    auto x = [&](double t) { return m + (t - m_t0) / (m_t1 - m_t0) * w; };
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.8);
    p.setFont(f);
    const int labelSpace = p.fontMetrics().horizontalAdvance(QString::number(std::max(std::abs(m_t0), std::abs(m_t1)), 'f', 2)) + 12;
    const double step = tickStep(m_t1 - m_t0, w, std::max(50, labelSpace));
    const int decimals = step < 0.5 ? 2 : step < 1 ? 1 : 0;
    double lastLabelRight = -10;
    for (long long i = std::max(0LL, (long long)std::ceil(m_t0 / step)); double(i) * step <= std::min(m_t1, m_duration) + 1e-9; ++i) {
        const double t = double(i) * step;
        p.setPen(pxs::current().gridMajor);
        p.drawLine(QPointF(x(t), height() - 6), QPointF(x(t), height()));
        const QString label = QString::number(t, 'f', decimals);
        const int labelWidth = p.fontMetrics().horizontalAdvance(label);
        const double labelX = std::clamp(x(t) + 2, 0.0, std::max(0.0, double(width() - labelWidth - 2)));
        if (labelX >= lastLabelRight + 8) {
            p.setPen(pxs::current().muted);
            p.drawText(QRectF(labelX, 0, labelWidth + 1, height() - 4), Qt::AlignLeft | Qt::AlignVCenter, label);
            lastLabelRight = labelX + labelWidth;
        }
    }
    if (m_shown) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(kPlayhead());
        p.setPen(Qt::NoPen);
        const double px = x(m_playhead);
        p.drawPolygon(QPolygonF({QPointF(px - 5, 0), QPointF(px + 5, 0), QPointF(px, 8)}));
        p.fillRect(QRectF(px - 0.75, 0, 1.5, height()), kPlayhead());
    }
}

void TimeRuler::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton) emit seekRequested(tOf(e->position().x()));
}

void TimeRuler::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons() & Qt::LeftButton) emit seekRequested(tOf(e->position().x()));
}

void TimeRuler::wheelEvent(QWheelEvent *e)
{
    const QPoint a = e->angleDelta();
    const double steps = (a.y() != 0 ? a.y() : a.x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else emit panTime(-steps * 0.1 * (m_t1 - m_t0));
    e->accept();
}

} // namespace pxs::timelineview
