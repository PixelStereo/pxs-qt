#include <QCoreApplication>
#include <pxs/Theme.h>
#include "TimelineInternal.h"

namespace pxs::timelineview {

// ---------------------------------------------------------------------------
// ColorLane


ColorLane::ColorLane(QWidget *parent) : KeyLane(parent)
{
    setObjectName(QStringLiteral("colorLane"));
    setMinimumHeight(90);
    setToolTip(QCoreApplication::translate("pxs", "Click an empty space: add a color key · drag a key: move in time · double-click: edit color\n"
                              "Right-click: color, time, transition, delete · Delete: remove selected key · Ctrl/⌘+wheel: zoom time"));
}

void ColorLane::setTrack(const pxs::core::animation::Track &track, double duration)
{
    if (track.holder != m_track.holder || qpath(track) != qpath(m_track)) m_live = track.capturedRgb;
    m_track = track;
    m_duration = std::max(.05, duration);
    took();
}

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
    drawScale(p);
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
            drawReadout(p, QStringLiteral("%1 s   %2%3").arg(key.t, 0, 'f', 2).arg(current ? QStringLiteral("CURRENT · ") : QString())
                               .arg(rgbColor(drawn.keyColor(i)).name().toUpper()));
        }
    }
    drawPlayhead(p);
}

void ColorLane::editColor(int key, double time)
{
    const bool existing = hasKey(key);
    const pxs::core::animation::Track drawn = shown();
    auto rgb = existing ? drawn.keyColor(size_t(key)) : drawn.colorAt(time);
    if (!std::isfinite(rgb[0])) rgb = m_current ? m_current() : std::array<double, 3>{1, 1, 1};
    const QPointer<ColorLane> guard(this);
    const QColor color = ColorPicker::getColor(rgbColor(rgb), window(), QStringLiteral("Color Key"),
                                               QStringLiteral("ui/colorPickerMode/timeline"), false);
    if (!guard || !color.isValid()) return;
    if (existing && key >= int(m_track.keys.size())) return; // reloaded meanwhile
    if (!existing) {
        key = insertKey({time, 0, 0});
        if (key == 0 && m_track.keys.size() > 1) m_track.keys[1].isCurrentValue = false; // only a first key
    }
    m_track.keys[size_t(key)].rgb = {color.redF(), color.greenF(), color.blueF()};
    m_track.keys[size_t(key)].isCurrentValue = false; // choosing an explicit color returns to a fixed key
    m_selected = key;
    changed();
}

void ColorLane::fillMenu(QMenu *menu, int key, double time)
{
    if (key < 0) menu->addAction(QCoreApplication::translate("pxs", "Add Color Key…"), this, [this, time] { editColor(-1, time); });
    else {
        if (key == 0 && !m_track.isEvents()) {
            auto *current = menu->addAction(QCoreApplication::translate("pxs", "Start from the current value"), this, [this](bool on) {
                if (m_track.keys.empty()) return; // reloaded meanwhile
                m_track.keys.front().isCurrentValue = on;
                if (on && m_current) m_live = m_track.keys.front().rgb = m_current();
                changed();
            });
            current->setCheckable(true);
            current->setChecked(m_track.keys.front().isCurrentValue);
            current->setToolTip(QCoreApplication::translate("pxs", "Capture the full RGB color when playback starts; keep Alpha independent"));
            menu->addSeparator();
        }
        menu->addAction(QCoreApplication::translate("pxs", "Color…"), this, [this, key] { editColor(key); });
        addTimeAction(menu, key, QStringLiteral("Color Key"));
        auto *curve = menu->addMenu(QCoreApplication::translate("pxs", "Transition to the next key"));
        curve->menuAction()->setVisible(m_track.mode == pxs::core::animation::Mode::Interpolated);
        for (int c : {0, 1, 2, 3, 4, 5, int(pxs::core::timeline::kHold)}) {
            auto *action = curve->addAction(animCurveName(c), this, [this, key, c] {
                if (!hasKey(key)) return;
                m_track.keys[size_t(key)].curve = c;
                changed();
            });
            action->setCheckable(true);
            action->setChecked(m_track.keys[size_t(key)].curve == c);
        }
        menu->addSeparator();
        menu->addAction(QCoreApplication::translate("pxs", "Delete Key"), this, [this, key] { removeKey(key); });
    }
}

} // namespace pxs::timelineview
