#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// ColorLane


ColorLane::ColorLane(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("colorLane"));
    setMinimumHeight(90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(QCoreApplication::translate("pxs", "Click an empty space: add a color key · drag a key: move in time · double-click: edit color\n"
                              "Right-click: color, time, transition, delete · Delete: remove selected key · Ctrl/⌘+wheel: zoom time"));
}

void ColorLane::setTrack(const pxs::core::animation::Track &track, double duration)
{
    if (track.holder != m_track.holder || qpath(track) != qpath(m_track)) m_live = track.capturedRgb;
    m_track = track;
    m_duration = std::max(.05, duration);
    if (m_selected >= int(track.keys.size())) m_selected = -1;
    update();
}

void ColorLane::setView(double t0, double t1) { m_t0 = t0; m_t1 = std::max(t0 + 1e-6, t1); update(); }
void ColorLane::setLive(const std::array<double, 3> &rgb)
{
    if (!startsFromCurrent(m_track) || rgb == m_live) return;
    m_live = rgb;
    update();
}

pxs::core::animation::Track ColorLane::shown() const
{
    pxs::core::animation::Track track = m_track;
    if (startsFromCurrent(track)) {
        if (std::all_of(m_live.begin(), m_live.end(), [](double v) { return std::isfinite(v); })) track.capturedRgb = m_live;
        else if (!std::isfinite(track.capturedRgb[0]) && m_current) track.capturedRgb = m_current();
    }
    return track;
}

void ColorLane::setPlayhead(double position, bool shown)
{
    if (position == m_playhead && shown == m_shown) return;
    m_playhead = position; m_shown = shown; update();
}
double ColorLane::xOf(double t) const { return CurveLane::kMargin + (t - m_t0) / (m_t1 - m_t0) * (width() - 2 * CurveLane::kMargin); }
double ColorLane::tOf(double x) const
{
    return std::clamp(m_t0 + (x - CurveLane::kMargin) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0), 0.0, m_duration);
}
int ColorLane::keyAt(QPointF pos) const
{
    int best = -1;
    double distance = 9;
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double d = std::abs(xOf(m_track.keys[i].t) - pos.x());
        if (d <= distance) best = int(i), distance = d;
    }
    return best;
}

void ColorLane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const pxs::core::animation::Track drawn = shown();
    p.fillRect(rect(), pxs::current().canvas);
    const QRect strip(CurveLane::kMargin, 38, std::max(1, width() - 2 * CurveLane::kMargin), std::max(20, height() - 60));
    p.setClipRect(strip);
    if (m_track.isEvents()) {
        p.fillRect(strip, pxs::current().base);
    } else if (!m_track.keys.empty()) {
        // Sample the engine's RGB interpolation: hold and easing previews cannot diverge from playback.
        for (int x = strip.left(); x <= strip.right(); ++x) {
            p.setPen(rgbColor(drawn.colorAt(tOf(x))));
            p.drawLine(x, strip.top(), x, strip.bottom());
        }
    } else {
        p.fillRect(strip, pxs::current().gridMinor);
        p.setPen(pxs::current().muted);
        p.drawText(strip, Qt::AlignCenter, QStringLiteral("Click to choose a color"));
    }
    p.setClipping(false);
    p.setPen(pxs::current().gridMajor);
    p.drawRect(strip.adjusted(0, 0, -1, -1));
    const double step = tickStep(m_t1 - m_t0, strip.width(), 70);
    for (double t = std::ceil(m_t0 / step) * step; t <= m_t1 + 1e-9; t += step) {
        p.setPen(pxs::current().gridMajor);
        p.drawLine(QPointF(xOf(t), height() - 18), QPointF(xOf(t), height()));
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const auto &key = m_track.keys[i];
        const double x = xOf(key.t);
        if (x < 0 || x > width()) continue;
        const bool selected = int(i) == m_selected;
        const bool current = i == 0 && key.isCurrentValue;
        p.setPen(QPen(current ? kCurrentStart() : selected ? pxs::current().text : pxs::current().placeholder, current ? 2.5 : selected ? 2 : 1));
        p.setBrush(rgbColor(drawn.keyColor(i)));
        if (current) {
            p.drawPolygon(QPolygonF({QPointF(x, 8), QPointF(x + 9, 21), QPointF(x, 34), QPointF(x - 9, 21)}));
            QFont bold = p.font(); bold.setBold(true); p.setFont(bold);
            p.drawText(QRectF(x + 14, 11, 100, 20), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("CURRENT"));
        } else p.drawRoundedRect(QRectF(x - 7, 11, 14, 21), 3, 3);
        p.drawLine(QPointF(x, 32), QPointF(x, strip.bottom()));
        p.setBrush(selected ? pxs::current().text : pxs::current().placeholder);
        p.drawPolygon(QPolygonF({QPointF(x - 4, 33), QPointF(x + 4, 33), QPointF(x, 38)}));
        if (selected) {
            p.setPen(pxs::current().text);
            p.drawText(QRectF(12, height() - 18, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1 s   %2%3").arg(key.t, 0, 'f', 2).arg(current ? QStringLiteral("CURRENT · ") : QString())
                           .arg(rgbColor(drawn.keyColor(i)).name().toUpper()));
        }
    }
    if (m_shown) {
        p.setPen(QPen(kPlayhead(), 1.5));
        p.drawLine(QPointF(xOf(m_playhead), 0), QPointF(xOf(m_playhead), height()));
    }
}

void ColorLane::editColor(int key, double time)
{
    const bool existing = key >= 0 && key < int(m_track.keys.size());
    const pxs::core::animation::Track drawn = shown();
    auto rgb = existing ? drawn.keyColor(size_t(key)) : drawn.colorAt(time);
    if (!std::isfinite(rgb[0])) rgb = m_current ? m_current() : std::array<double, 3>{1, 1, 1};
    const QPointer<ColorLane> guard(this);
    const QColor color = ColorPicker::getColor(rgbColor(rgb), window(), QStringLiteral("Color Key"),
                                               QStringLiteral("ui/colorPickerMode/timeline"), false);
    if (!guard || !color.isValid()) return;
    if (existing && key >= int(m_track.keys.size())) return; // reloaded meanwhile
    if (!existing) {
        pxs::core::timeline::Key added{time, 0, 0};
        auto it = std::lower_bound(m_track.keys.begin(), m_track.keys.end(), time, [](const pxs::core::timeline::Key &k, double t) { return k.t < t; });
        key = int(it - m_track.keys.begin());
        m_track.keys.insert(it, added);
        if (key == 0 && m_track.keys.size() > 1) m_track.keys[1].isCurrentValue = false; // only a first key
    }
    m_track.keys[size_t(key)].rgb = {color.redF(), color.greenF(), color.blueF()};
    m_track.keys[size_t(key)].isCurrentValue = false; // choosing an explicit color returns to a fixed key
    m_selected = key;
    update();
    emit edited(m_track, 0);
}

void ColorLane::removeKey(int key)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    m_track.keys.erase(m_track.keys.begin() + key);
    m_selected = m_drag = -1;
    update();
    emit edited(m_track, 0);
}

void ColorLane::mousePressEvent(QMouseEvent *e)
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

void ColorLane::mouseMoveEvent(QMouseEvent *e)
{
    if (m_panning) {
        emit panTime(-(e->position().x() - m_press.x()) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0));
        m_press = e->position();
    } else if (m_drag >= 0 && m_drag < int(m_track.keys.size())) {
        const double lo = m_drag > 0 ? m_track.keys[size_t(m_drag - 1)].t + 1e-6 : 0;
        const double hi = m_drag + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(m_drag + 1)].t - 1e-6 : m_duration;
        if (lo > hi) return;
        auto &key = m_track.keys[size_t(m_drag)];
        key.t = std::clamp(tOf(xOf(m_pressTime) + e->position().x() - m_press.x()), lo, hi);
        update();
        emit edited(m_track, m_gesture);
    }
}

void ColorLane::mouseReleaseEvent(QMouseEvent *e)
{
    const bool add = m_add && e->button() == Qt::LeftButton && (e->position() - m_press).manhattanLength() < QApplication::startDragDistance();
    m_add = m_panning = false;
    m_drag = -1;
    if (add) editColor(-1, tOf(e->position().x()));
}
void ColorLane::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_add = false; m_drag = -1;
    const int key = keyAt(e->position());
    if (key >= 0) editColor(key);
}
void ColorLane::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { removeKey(m_selected); e->accept(); }
    else QWidget::keyPressEvent(e);
}
void ColorLane::wheelEvent(QWheelEvent *e)
{
    const QPoint a = e->angleDelta();
    const double steps = (a.y() ? a.y() : a.x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else if ((e->modifiers() & Qt::ShiftModifier) || std::abs(a.x()) > std::abs(a.y())) emit panTime(-steps * .1 * (m_t1 - m_t0));
    else { e->ignore(); return; }
    e->accept();
}
void ColorLane::contextMenuEvent(QContextMenuEvent *e)
{
    const int key = keyAt(e->pos());
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (key < 0) menu->addAction(QCoreApplication::translate("pxs", "Add Color Key…"), this, [this, t = tOf(e->pos().x())] { editColor(-1, t); });
    else {
        m_selected = key; update();
        if (key == 0 && !m_track.isEvents()) {
            auto *current = menu->addAction(QCoreApplication::translate("pxs", "Start from the current value"), this, [this](bool on) {
                if (m_track.keys.empty()) return; // reloaded meanwhile
                m_track.keys.front().isCurrentValue = on;
                if (on && m_current) m_live = m_track.keys.front().rgb = m_current();
                update(); emit edited(m_track, 0);
            });
            current->setCheckable(true);
            current->setChecked(m_track.keys.front().isCurrentValue);
            current->setToolTip(QCoreApplication::translate("pxs", "Capture the full RGB color when playback starts; keep Alpha independent"));
            menu->addSeparator();
        }
        menu->addAction(QCoreApplication::translate("pxs", "Color…"), this, [this, key] { editColor(key); });
        menu->addAction(QCoreApplication::translate("pxs", "Time…"), this, [this, key] {
            if (key < 0 || key >= int(m_track.keys.size())) return; // reloaded meanwhile
            const double lo = key > 0 ? m_track.keys[size_t(key - 1)].t + 1e-6 : 0;
            const double hi = key + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(key + 1)].t - 1e-6 : m_duration;
            if (lo > hi) return;
            bool ok = false;
            const QPointer<ColorLane> guard(this);
            const double t = QInputDialog::getDouble(window(), QStringLiteral("Color Key"), QStringLiteral("Time (s)"),
                                                     m_track.keys[size_t(key)].t, lo, hi, 3, &ok);
            if (!guard || !ok || key >= int(m_track.keys.size())) return;
            m_track.keys[size_t(key)].t = t;
            update(); emit edited(m_track, 0);
        });
        auto *curve = menu->addMenu(QCoreApplication::translate("pxs", "Transition to the next key"));
        curve->menuAction()->setVisible(m_track.mode == pxs::core::animation::Mode::Interpolated);
        for (int c : {0, 1, 2, 3, 4, 5, int(pxs::core::timeline::kHold)}) {
            auto *action = curve->addAction(animCurveName(c), this, [this, key, c] {
                if (key < 0 || key >= int(m_track.keys.size())) return;
                m_track.keys[size_t(key)].curve = c;
                update(); emit edited(m_track, 0);
            });
            action->setCheckable(true);
            action->setChecked(m_track.keys[size_t(key)].curve == c);
        }
        menu->addSeparator();
        menu->addAction(QCoreApplication::translate("pxs", "Delete Key"), this, [this, key] { removeKey(key); });
    }
    menu->popup(e->globalPos());
}

} // namespace pxs::timelineview
