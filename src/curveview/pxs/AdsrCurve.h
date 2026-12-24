#pragma once

// An envelope to take in the hand: a curve whose points are dragged. An instrument's, one of Faust's envelopes, drawn with their
// own equations (envelopes.lib), or an interaction's Envelope filter.
#include <QCoreApplication>
#include <pxs/Theme.h>
#include <pxs/core/frame_clock.h>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <utility>
#include <vector>

namespace pxs::curveview {

class AdsrCurve : public QWidget
{
public:
    // The shape of its segments. Straight: en.adsr. Exponential: en.adsre, en.ahdsre (an envelope of T60s), and the fall of the
    // Envelope filter. Biased: en.*_bias
    enum class Shape { Straight, Exponential, Biased };
    struct Values {
        double attack = 0.01, decay = 0.1, sustain = 0.8, release = 0.1; // seconds, and 0..1 for the sustain
        double hold = 0, finalLevel = 0;                                 // an AHDSR's, an *f_bias's
        double biasAttack = 0.5, biasDecay = 0.5, biasRelease = 0.5;     // 0.5: straight
    };
    std::function<void(const Values &)> edited; // as it is dragged
    std::function<void()> finished;             // the end of a drag that changed something, or of a key's step
    double longest = 10;                        // the longest attack, decay or release
    Shape shape = Shape::Exponential;
    bool hasHold = false, hasFinal = false;
    bool showScope = false; // a strip under the shape: the signal going in and the level coming out, over the last seconds

    explicit AdsrCurve(QWidget *parent = nullptr) : QWidget(parent)
    {
        setObjectName(QStringLiteral("adsrCurve"));
        setMinimumHeight(120);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(QCoreApplication::translate("pxs", "Envelope"));
        setToolTip(QCoreApplication::translate("pxs", "Drag the points: the top of the attack, the end of the hold and of the decay (and the level held), the end of the release; "
                                  "the points on the slopes bend them. Keyboard: Space picks a point, the arrows move it"));
    }
    void setValues(const Values &v)
    {
        if (m_drag >= 0) return; // the hand has it
        m_v = v;
        update();
    }
    Values values() const { return m_v; }

    // Its level along a segment. u: 0 to 1 along the segment's time; from, to: its levels
    double along(int segment, double u, double from, double to) const
    {
        u = std::clamp(u, 0.0, 1.0);
        if (shape == Shape::Exponential) return to + (from - to) * std::exp(-6.91 * u);
        if (shape == Shape::Straight) return from + (to - from) * u;
        // bias_curve(b, x): x as a part of the way from the lower level to the higher. Above 0.5 it goes up sooner
        const double b = std::clamp(segment == 0 ? m_v.biasAttack : segment == 1 ? m_v.biasDecay : m_v.biasRelease, 0.03, 0.97);
        const double x = to >= from ? u : 1 - u;
        const double y = x / ((1.0 / b - 2.0) * (1.0 - x) + 1.0);
        return to >= from ? from + (to - from) * y : to + (from - to) * y;
    }
    // Where the points are, in its own pixels
    enum Point { AttackTop, HoldEnd, DecayEnd, ReleaseEnd, BendAttack, BendDecay, BendRelease, PointCount };
    QPointF point(int which) const
    {
        const QRectF r = area();
        const double held = yOf(m_v.sustain);
        const double xa = r.left() + span(m_v.attack), xh = xa + (hasHold ? span(m_v.hold) : 0), xd = xh + span(m_v.decay), xs = r.right() - slot();
        const double low = hasFinal ? m_v.finalLevel : 0;
        switch (which) {
        case AttackTop: return {xa, yOf(1)};
        case HoldEnd: return {xh, yOf(1)};
        case DecayEnd: return {xd, held};
        case ReleaseEnd: return {xs + span(m_v.release), yOf(low)};
        case BendAttack: return {(r.left() + xa) / 2, yOf(along(0, 0.5, low, 1))};
        case BendDecay: return {(xh + xd) / 2, yOf(along(1, 0.5, 1, m_v.sustain))};
        default: return {xs + span(m_v.release) / 2, yOf(along(2, 0.5, m_v.sustain, low))};
        }
    }
    // Its gate, to see the envelope run on the curve as it is heard
    void setPlaying(bool on)
    {
        if (on) {
            m_stage = 1;
            m_time = 0;
            m_level = hasFinal ? m_v.finalLevel : 0;
            if (!m_timer) {
                m_timer = new QTimer(this);
                m_timer->setInterval(16);
                connect(m_timer, &QTimer::timeout, this, [this] { step(); });
            }
            m_clock.start();
            m_timer->start();
        } else if (m_stage) {
            m_stage = 5;
            m_time = 0;
            m_fallFrom = m_level;
        }
        update();
    }
    // The live signal: what goes into the envelope and what it gives (0..1), as they are now. `available` false: the signal is not there.
    // Drawn as a level line across the shape, and (showScope) as a trace over the last seconds.
    void setLive(double in, double out, bool available)
    {
        const qint64 now = m_scopeClock.isValid() ? m_scopeClock.elapsed() : (m_scopeClock.start(), 0);
        m_liveOn = available;
        if (available) {
            m_history.push_back({now, std::clamp(in, 0.0, 1.0), std::clamp(out, 0.0, 1.0)});
            while (!m_history.empty() && now - m_history.front().ms > kScopeMs) m_history.pop_front();
        } else {
            m_history.clear();
        }
        update();
    }
    bool hasLive() const { return m_liveOn; }
    size_t liveSamples() const { return m_history.size(); }
    double playingLevel() const { return m_level; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = area();
        p.fillRect(rect(), pxs::current().canvas);
        p.setPen(pxs::current().gridMinor);
        p.drawLine(r.bottomLeft(), r.bottomRight());
        p.drawLine(r.topLeft(), r.topRight());
        const double low = hasFinal ? m_v.finalLevel : 0;
        const QPointF a = point(AttackTop), h = point(HoldEnd), d = point(DecayEnd), e = point(ReleaseEnd), hold(r.right() - slot(), d.y());
        QPainterPath line(QPointF(r.left(), yOf(low)));
        const auto segment = [&](int which, const QPointF &from, const QPointF &to, double levelFrom, double levelTo) {
            for (int k = 1; k <= 48; ++k) {
                const double u = k / 48.0;
                line.lineTo(from.x() + (to.x() - from.x()) * u, yOf(along(which, u, levelFrom, levelTo)));
            }
        };
        segment(0, QPointF(r.left(), yOf(low)), a, low, 1);
        line.lineTo(h);
        segment(1, h, d, 1, m_v.sustain);
        line.lineTo(hold);
        segment(2, hold, e, m_v.sustain, low);
        line.lineTo(r.right(), e.y());
        QPainterPath fill = line;
        fill.lineTo(r.bottomRight());
        fill.lineTo(r.bottomLeft());
        p.fillPath(fill, pxs::alpha(pxs::current().link, 55));
        p.setPen(QPen(pxs::current().link, 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(line);
        for (int k = 0; k < PointCount; ++k) {
            if (!shown(k)) continue;
            const bool bend = k >= BendAttack;
            p.setPen(QPen(bend ? pxs::current().muted : pxs::current().text, 1.5));
            p.setBrush(k == m_drag || k == m_over ? pxs::current().link : pxs::current().canvas);
            p.drawEllipse(point(k), bend ? 4 : 5, bend ? 4 : 5);
        }
        paintLive(p, r);
        if (m_stage) { // where it is now
            double x = hold.x();
            if (m_stage == 1) x = r.left() + (a.x() - r.left()) * std::min(1.0, m_time / std::max(0.001, m_v.attack));
            if (m_stage == 2) x = a.x() + (h.x() - a.x()) * std::min(1.0, m_time / std::max(0.001, m_v.hold));
            if (m_stage == 3) x = h.x() + (d.x() - h.x()) * std::min(1.0, m_time / std::max(0.001, m_v.decay));
            if (m_stage == 4) x = (d.x() + hold.x()) / 2;
            if (m_stage == 5) x = hold.x() + (e.x() - hold.x()) * std::min(1.0, m_time / std::max(0.001, m_v.release));
            const double y = yOf(m_level);
            p.setPen(Qt::NoPen);
            p.setBrush(pxs::alpha(pxs::current().text, 60));
            p.drawEllipse(QPointF(x, y), 11, 11);
            p.setBrush(pxs::current().text);
            p.drawEllipse(QPointF(x, y), 5, 5);
        }
        p.setPen(pxs::current().muted);
        QFont small = font();
        small.setPointSizeF(std::max(8.0, small.pointSizeF() - 2));
        p.setFont(small);
        QString text = QStringLiteral("A %1").arg(seconds(m_v.attack));
        if (hasHold) text += QStringLiteral("   H %1").arg(seconds(m_v.hold));
        text += QStringLiteral("   D %1   S %2   R %3").arg(seconds(m_v.decay)).arg(m_v.sustain, 0, 'f', 2).arg(seconds(m_v.release));
        p.drawText(rect().adjusted(6, 0, -6, -2), Qt::AlignBottom | Qt::AlignLeft, text);
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(pxs::current().text, 2));
            p.drawRect(QRectF(rect()).adjusted(1, 1, -1, -1));
        }
    }
    void keyPressEvent(QKeyEvent *e) override
    {
        if (e->key() == Qt::Key_Space) {
            do m_over = (m_over + 1) % PointCount;
            while (!shown(m_over));
            update();
            return;
        }
        const double step = e->modifiers() & Qt::ShiftModifier ? 10 : 2; // pixels
        const QPointF by = e->key() == Qt::Key_Left ? QPointF(-step, 0) : e->key() == Qt::Key_Right ? QPointF(step, 0)
            : e->key() == Qt::Key_Up ? QPointF(0, -step) : e->key() == Qt::Key_Down ? QPointF(0, step) : QPointF();
        if (by.isNull() || m_over < 0) {
            QWidget::keyPressEvent(e);
            return;
        }
        m_drag = m_over;
        drag(point(m_drag) + by);
        release();
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return e->ignore(); // the menu's: its release never comes back here
        m_drag = nearest(e->position());
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_drag >= 0 && !e->buttons().testFlag(Qt::LeftButton)) release(); // let go while it was hidden: nobody told
        if (m_drag < 0) {
            const int over = nearest(e->position());
            if (over != m_over) {
                m_over = over;
                update();
            }
            return;
        }
        drag(e->position());
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return e->ignore();
        release();
        update();
    }
    void leaveEvent(QEvent *) override
    {
        if (!hasFocus()) m_over = -1; // the point the keyboard picked stays
        update();
    }

private:
    void release()
    {
        m_drag = -1;
        if (std::exchange(m_changed, false) && finished) finished();
    }
    // The point in hand goes where the pointer (or an arrow) takes it
    void drag(const QPointF &q)
    {
        const QRectF r = area();
        const double level = std::clamp((r.bottom() - q.y()) / r.height(), 0.0, 1.0);
        const double low = hasFinal ? m_v.finalLevel : 0;
        // The bias that puts a segment's middle at this level
        const auto bias = [&](double from, double to, double current) {
            const double high = std::max(from, to), lower = std::min(from, to);
            if (high - lower < 1e-3) return current;
            const double y = std::clamp((level - lower) / (high - lower), 0.03, 0.97), x = 0.5;
            // y = x / ((1/b - 2)(1 - x) + 1), for b
            return std::clamp(1.0 / ((x / y - 1.0) / (1.0 - x) + 2.0), 0.03, 0.97);
        };
        switch (m_drag) {
        case AttackTop: m_v.attack = time(q.x() - r.left()); break;
        case HoldEnd: m_v.hold = std::max(0.0, time(q.x() - point(AttackTop).x())); break;
        case DecayEnd:
            m_v.decay = time(q.x() - point(HoldEnd).x());
            m_v.sustain = level;
            m_v.finalLevel = std::min(m_v.finalLevel, m_v.sustain); // never above it
            break;
        case ReleaseEnd:
            m_v.release = time(q.x() - (r.right() - slot()));
            if (hasFinal) m_v.finalLevel = std::min(level, m_v.sustain);
            break;
        case BendAttack: m_v.biasAttack = bias(low, 1, m_v.biasAttack); break;
        case BendDecay: m_v.biasDecay = bias(1, m_v.sustain, m_v.biasDecay); break;
        case BendRelease: m_v.biasRelease = bias(m_v.sustain, low, m_v.biasRelease); break;
        default: break;
        }
        update();
        m_changed = true;
        if (edited) edited(m_v);
    }
    void step()
    {
        const double dt = m_clock.tick();
        m_time += dt;
        const double low = hasFinal ? m_v.finalLevel : 0;
        if (m_stage == 1) {
            const double u = m_time / std::max(0.001, m_v.attack);
            m_level = along(0, u, low, 1);
            if (u >= 1) {
                m_stage = hasHold && m_v.hold > 0 ? 2 : 3;
                m_time = 0;
            }
        } else if (m_stage == 2 && m_time >= m_v.hold) {
            m_stage = 3;
            m_time = 0;
        } else if (m_stage == 3) {
            const double u = m_time / std::max(0.001, m_v.decay);
            m_level = along(1, u, 1, m_v.sustain);
            if (u >= 1) m_stage = 4;
        } else if (m_stage == 4) {
            m_level = m_v.sustain;
        } else if (m_stage == 5) {
            const double u = m_time / std::max(0.001, m_v.release);
            m_level = along(2, u, m_fallFrom, low);
            if (u >= 1) {
                m_level = low;
                m_stage = 0;
                m_timer->stop();
            }
        }
        update();
    }
    bool shown(int which) const
    {
        if (which == HoldEnd) return hasHold;
        if (which >= BendAttack) return shape == Shape::Biased;
        return true;
    }
    static constexpr qint64 kScopeMs = 4000;
    static constexpr int kScopeHeight = 46;
    QRectF area() const { return QRectF(rect()).adjusted(8, 10, -8, -22 - (showScope ? kScopeHeight + 8 : 0)); }
    QRectF scopeArea() const { return QRectF(8, height() - 22 - kScopeHeight, width() - 16, kScopeHeight); }
    void paintLive(QPainter &p, const QRectF &r)
    {
        if (showScope) {
            const QRectF s = scopeArea();
            p.fillRect(s, pxs::current().dark);
            p.setPen(pxs::current().gridMinor);
            p.drawRect(s);
        }
        if (!m_liveOn || m_history.empty()) return;
        const auto palette = pxs::current();
        const QColor in = palette.in, out = palette.out;
        const auto last = m_history.back();
        // across the shape: the level the envelope gives now
        p.setPen(QPen(out, 1, Qt::DashLine));
        p.drawLine(QPointF(r.left(), yOf(last.out)), QPointF(r.right(), yOf(last.out)));
        p.setPen(Qt::NoPen);
        p.setBrush(out);
        p.drawEllipse(QPointF(r.right(), yOf(last.out)), 4, 4);
        if (!showScope) return;
        // the trace: time runs to the right, the newest at the right edge
        const QRectF s = scopeArea().adjusted(1, 3, -1, -3);
        const auto trace = [&](bool output, const QColor &c) {
            QPainterPath path;
            bool first = true;
            for (const Sample &k : m_history) {
                const double x = s.right() - s.width() * double(last.ms - k.ms) / double(kScopeMs);
                const QPointF pt(x, s.bottom() - (output ? k.out : k.in) * s.height());
                if (first) path.moveTo(pt);
                else path.lineTo(pt);
                first = false;
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c, 1.6));
            p.drawPath(path);
        };
        p.save();
        p.setClipRect(s);
        trace(false, in);
        trace(true, out);
        p.restore();
        p.setPen(in);
        p.drawText(QRectF(s.left() + 3, s.top(), 60, 12), Qt::AlignLeft | Qt::AlignTop, QStringLiteral("in"));
        p.setPen(out);
        p.drawText(QRectF(s.left() + 22, s.top(), 60, 12), Qt::AlignLeft | Qt::AlignTop, QStringLiteral("out"));
    }
    double yOf(double level) const { return area().bottom() - std::clamp(level, 0.0, 1.0) * area().height(); }
    double slot() const { return area().width() * (hasHold ? 0.23 : 0.3); } // each of them: what its time takes
    // The short times, those that count, get the room: the root of the time
    double span(double seconds) const { return slot() * std::sqrt(std::clamp(seconds / longest, 0.0, 1.0)); }
    double time(double pixels) const
    {
        const double u = std::clamp(pixels / std::max(1.0, slot()), 0.0, 1.0);
        return std::max(0.001, u * u * longest);
    }
    static QString seconds(double s) { return s < 1 ? QStringLiteral("%1 ms").arg(s * 1000, 0, 'f', 0) : QStringLiteral("%1 s").arg(s, 0, 'f', 2); }
    int nearest(const QPointF &q) const
    {
        int best = -1;
        double distance = 14;
        for (int k = 0; k < PointCount; ++k) {
            if (!shown(k)) continue;
            const QPointF d = point(k) - q;
            const double length = std::hypot(d.x(), d.y());
            if (length < distance) {
                distance = length;
                best = k;
            }
        }
        return best;
    }
    Values m_v;
    int m_drag = -1, m_over = -1;
    bool m_changed = false; // since the point was taken
    int m_stage = 0; // playing: 1 attack, 2 hold, 3 decay, 4 sustain, 5 release
    double m_level = 0, m_fallFrom = 1, m_time = 0;
    QTimer *m_timer = nullptr;
    pxs::core::FrameClock m_clock;
    QElapsedTimer m_scopeClock;
    struct Sample {
        qint64 ms;
        double in, out;
    };
    std::deque<Sample> m_history;
    bool m_liveOn = false;
};

} // namespace pxs::curveview
