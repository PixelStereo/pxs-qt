#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

using Key = pxs::core::timeline::Key;

KeyLane::KeyLane(QWidget *parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
}

void KeyLane::took()
{
    if (!hasKey(m_selected)) m_selected = -1;
    update();
}

void KeyLane::setView(double t0, double t1)
{
    m_t0 = t0;
    m_t1 = std::max(t0 + 1e-6, t1);
    update();
}

void KeyLane::setPlayhead(double position, bool shown)
{
    if (position == m_playhead && shown == m_shown) return;
    m_playhead = position;
    m_shown = shown;
    update();
}

double KeyLane::xOf(double t) const { return CurveLane::kMargin + (t - m_t0) / (m_t1 - m_t0) * (width() - 2 * CurveLane::kMargin); }

double KeyLane::tOf(double x) const
{
    return std::clamp(m_t0 + (x - CurveLane::kMargin) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0), 0.0, m_duration);
}

int KeyLane::keyAt(QPointF pos) const
{
    int best = -1;
    double distance = 9;
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double d = std::abs(xOf(m_track.keys[i].t) - pos.x());
        if (d <= distance) best = int(i), distance = d;
    }
    return best;
}

double KeyLane::before(int key) const { return key > 0 ? m_track.keys[size_t(key - 1)].t + 1e-6 : 0; }
double KeyLane::after(int key) const { return hasKey(key + 1) ? m_track.keys[size_t(key + 1)].t - 1e-6 : m_duration; }

void KeyLane::changed()
{
    update();
    emit edited(m_track, 0);
}

int KeyLane::insertKey(const Key &key)
{
    const auto at = std::lower_bound(m_track.keys.begin(), m_track.keys.end(), key.t, [](const Key &k, double t) { return k.t < t; });
    const auto added = m_track.keys.insert(at, key); // before begin(): it may move them all
    return m_selected = int(added - m_track.keys.begin());
}

void KeyLane::removeKey(int key)
{
    if (!hasKey(key)) return;
    m_track.keys.erase(m_track.keys.begin() + key);
    m_selected = m_drag = -1;
    changed();
}

void KeyLane::mousePressEvent(QMouseEvent *e)
{
    m_press = e->position();
    m_panning = e->button() == Qt::MiddleButton;
    if (e->button() != Qt::LeftButton) return;
    setFocus();
    m_selected = m_drag = keyAt(e->position());
    m_add = m_drag < 0;
    if (m_drag >= 0) {
        m_pressTime = m_track.keys[size_t(m_drag)].t;
        m_gesture = ++s_gestures;
    }
    update();
}

void KeyLane::mouseMoveEvent(QMouseEvent *e)
{
    if (m_panning) {
        emit panTime(-(e->position().x() - m_press.x()) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0));
        m_press = e->position();
    } else if (hasKey(m_drag)) {
        const double lo = before(m_drag), hi = after(m_drag);
        if (lo > hi) return;
        m_track.keys[size_t(m_drag)].t = std::clamp(tOf(xOf(m_pressTime) + e->position().x() - m_press.x()), lo, hi);
        update();
        emit edited(m_track, m_gesture);
    }
}

void KeyLane::mouseReleaseEvent(QMouseEvent *e)
{
    const bool click = m_add && e->button() == Qt::LeftButton && (e->position() - m_press).manhattanLength() < QApplication::startDragDistance();
    m_add = m_panning = false;
    m_drag = -1;
    if (click) add(tOf(e->position().x()));
}

void KeyLane::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_add = false;
    m_drag = -1;
    if (const int key = keyAt(e->position()); key >= 0) activate(key);
}

void KeyLane::keyPressEvent(QKeyEvent *e)
{
    if (e->key() != Qt::Key_Delete && e->key() != Qt::Key_Backspace) return QWidget::keyPressEvent(e);
    removeKey(m_selected);
    e->accept();
}

void KeyLane::wheelEvent(QWheelEvent *e)
{
    const QPoint a = e->angleDelta();
    const double steps = (a.y() ? a.y() : a.x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else if ((e->modifiers() & Qt::ShiftModifier) || std::abs(a.x()) > std::abs(a.y())) emit panTime(-steps * .1 * (m_t1 - m_t0));
    else return e->ignore();
    e->accept();
}

void KeyLane::contextMenuEvent(QContextMenuEvent *e)
{
    const int key = keyAt(e->pos());
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (key >= 0) {
        m_selected = key;
        update();
    }
    fillMenu(menu, key, tOf(e->pos().x()));
    menu->popup(e->globalPos());
}

void KeyLane::addTimeAction(QMenu *menu, int key, const QString &title)
{
    menu->addAction(QCoreApplication::translate("pxs", "Time…"), this, [this, key, title] {
        if (!hasKey(key)) return; // reloaded meanwhile
        const double lo = before(key), hi = after(key);
        if (lo > hi) return;
        bool ok = false;
        const QPointer<KeyLane> guard(this);
        const double t = QInputDialog::getDouble(window(), title, QStringLiteral("Time (s)"), m_track.keys[size_t(key)].t, lo, hi, 3, &ok);
        if (!guard || !ok || !hasKey(key)) return;
        m_track.keys[size_t(key)].t = t;
        changed();
    });
}

void KeyLane::drawScale(QPainter &p) const
{
    const double step = tickStep(m_t1 - m_t0, std::max(1, width() - 2 * CurveLane::kMargin), 70);
    p.setPen(pxs::current().gridMajor);
    for (double t = std::ceil(m_t0 / step) * step; t <= m_t1 + 1e-9; t += step)
        p.drawLine(QPointF(xOf(t), height() - 18), QPointF(xOf(t), height()));
}

void KeyLane::drawPlayhead(QPainter &p) const
{
    if (!m_shown) return;
    p.setPen(QPen(kPlayhead(), 1.5));
    p.drawLine(QPointF(xOf(m_playhead), 0), QPointF(xOf(m_playhead), height()));
}

void KeyLane::drawReadout(QPainter &p, const QString &text) const
{
    p.setPen(pxs::current().text);
    p.drawText(QRectF(12, height() - 18, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter, text);
}

} // namespace pxs::timelineview
