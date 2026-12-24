#include <pxs/Scenario.h>
#include <pxs/Theme.h>

#include <QFontDatabase>
#include <QMouseEvent>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <QPainter>
#include <QScrollArea>
#include <cmath>

namespace pxs::scenario {
namespace {
class Trace final : public QWidget
{
public:
    explicit Trace(Scenario &show, QWidget *parent) : QWidget(parent), m_show(show)
    {
        setMinimumWidth(360);
        setFont(QFontDatabase::systemFont(QFontDatabase::SmallestReadableFont));
        setAccessibleName(tr("Timeline execution trace"));
        setToolTip(tr("Click an event marker to inspect it. Click a track name to select its timeline. Ctrl+wheel zooms."));
        auto *timer = new QTimer(this);
        timer->setInterval(100);
        connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) update(); });
        connect(&show, &Scenario::changed, this, &Trace::resizeForTracks);
        connect(&show, &Scenario::eventAdded, this, [this] { update(); });
        timer->start();
        resizeForTracks();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto palette = current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), palette.canvas);
        const auto lanes = m_show.timelines();
        const auto xAt = [this](double sec) { return gutter + (sec - start()) * span() / m_seconds; };
        for (int y = 0; y < int(lanes.size()); ++y) {
            const auto &[id, name] = lanes[size_t(y)];
            const QRect label(0, header + y * pitch, gutter, pitch);
            p.fillRect(label, id == m_show.currentTimeline() ? palette.button : palette.alternate);
            p.setPen(palette.text);
            p.drawText(label.adjusted(8, 0, -6, 0), Qt::AlignVCenter,
                       p.fontMetrics().elidedText(name, Qt::ElideRight, gutter - 14));
            p.setPen(palette.gridMinor);
            p.drawLine(0, label.bottom(), width(), label.bottom());
        }
        const int interval = m_seconds <= 15 ? 2 : m_seconds <= 45 ? 5 : 10;
        for (int t = int(start() / interval) * interval; t <= start() + m_seconds; t += interval) {
            const int x = int(xAt(t));
            if (x < gutter) continue;
            p.setPen(palette.gridMajor);
            p.drawLine(x, header - 9, x, height() - 3);
            p.setPen(palette.muted);
            p.drawText(x + 4, 14, tr("%1 s").arg(t));
        }
        drawSignal(p, palette, xAt);
        p.save();
        p.setClipRect(QRect(gutter, header, span(), height() - header));
        for (const auto &run : m_show.runs()) {
            const auto lane = std::ranges::find_if(lanes, [&](const auto &item) { return item.first == run.timeline; });
            if (lane == lanes.end()) continue;
            const double end = run.end < 0 ? m_show.elapsed() : run.end;
            if (end < start()) continue;
            const double x = xAt(run.start);
            const int y = header + int(lane - lanes.begin()) * pitch;
            const QRectF bar(x, y + 4, std::max(2.0, xAt(end) - x), pitch - 8);
            const QColor tone = run.end < 0 ? palette.live : palette.secondaryAccent;
            p.setPen(Qt::NoPen);
            p.setBrush(alpha(tone, run.end < 0 ? 110 : 62));
            p.drawRoundedRect(bar, 3, 3);
            p.setPen(tone);
            if (run.passDuration > 0) {
                const double spacing = run.passDuration * span() / m_seconds;
                if (spacing >= 8) {
                    for (int step = std::max(1, int((gutter - x) / spacing)); x + step * spacing < bar.right(); ++step) {
                        if (run.passes > 0 && step >= run.passes) break;
                        const int marker = int(x + step * spacing);
                        p.drawLine(marker, y + 5, marker, y + pitch - 6);
                    }
                }
            }
            if (bar.width() > 70)
                p.drawText(bar.adjusted(5, 0, -3, 0), Qt::AlignVCenter, run.passes ? tr("×%1").arg(run.passes) : "∞");
        }
        p.restore();

        for (const auto &event : m_show.events()) {
            if (!event.cause || event.time < start()) continue;
            const int x = int(xAt(event.time));
            p.setPen(QPen(event.cause == m_selected ? palette.warn : alpha(palette.warn, 105),
                          event.cause == m_selected ? 2 : 1));
            p.drawLine(x, header - 6, x, height() - 4);
        }
        if (m_selected) {
            const auto &events = m_show.events();
            const auto first = std::ranges::find_if(events, [this](const Event &e) { return e.cause == m_selected; });
            if (first != events.end()) {
                const QRect footer(0, height() - 24, width(), 24);
                p.fillRect(footer, palette.alternate);
                p.setPen(palette.text);
                QStringList reasons;
                for (const auto &event : events)
                    if (event.cause == m_selected) reasons << event.source + " · " + event.result;
                p.drawText(footer.adjusted(8, 0, -6, 0), Qt::AlignVCenter,
                           p.fontMetrics().elidedText(reasons.join("  →  "), Qt::ElideRight, width() - 14));
            }
        }
    }

    void wheelEvent(QWheelEvent *event) override
    {
        if (!event->modifiers().testFlag(Qt::ControlModifier)) {
            event->ignore();
            return;
        }
        m_seconds = qBound(8.0, m_seconds * std::pow(1.25, -event->angleDelta().y() / 120.0), 90.0); // sideways: as it is
        event->accept();
        update();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return event->ignore();
        const auto point = event->position();
        if (point.x() < gutter && point.y() >= header) {
            const auto lanes = m_show.timelines();
            const int row = int(point.y() - header) / pitch;
            if (row >= 0 && row < int(lanes.size())) m_show.setCurrentTimeline(lanes[size_t(row)].first);
            update();
            return;
        }
        const double time = start() + (point.x() - gutter) * m_seconds / span();
        m_selected = 0;
        double distance = 10.0 * m_seconds / span();
        for (const auto &e : m_show.events()) {
            if (e.cause && std::abs(e.time - time) <= distance) {
                distance = std::abs(e.time - time);
                m_selected = e.cause;
            }
        }
        update();
    }

private:
    void drawSignal(QPainter &p, const Palette &palette, const std::function<double(double)> &xAt) const
    {
        const auto &samples = m_show.samples();
        const auto chosen = std::ranges::find_if(samples, [this](const Sample &sample) { return sample.cause == m_selected; });
        const Sample *selected = chosen != samples.end() ? &*chosen : samples.isEmpty() ? nullptr : &samples.last();
        p.fillRect(QRect(0, ruler, gutter, header - ruler), palette.alternate);
        p.setPen(palette.muted);
        const auto name = selected ? selected->source.path : tr("Sensor input");
        p.drawText(QRect(8, ruler, gutter - 12, header - ruler), Qt::AlignVCenter,
                   p.fontMetrics().elidedText(name, Qt::ElideRight, gutter - 12));
        if (!selected) return;

        double low = std::min(0.0, selected->threshold), high = std::max(1.0, selected->threshold);
        for (const auto &sample : samples) {
            if (sample.source != selected->source || sample.time < start()) continue;
            low = std::min(low, sample.value);
            high = std::max(high, sample.value);
        }
        const auto yAt = [=](double value) { return header - 6 - (value - low) / (high - low) * (header - ruler - 12); };
        p.save();
        p.setClipRect(QRect(gutter, ruler, span(), header - ruler));
        const double thresholdY = yAt(selected->threshold);
        p.setPen(QPen(alpha(palette.warn, 145), 1, Qt::DashLine));
        p.drawLine(QPointF(gutter, thresholdY), QPointF(width(), thresholdY));
        p.setPen(palette.warn);
        QPainterPath signal;
        bool started = false;
        for (const auto &sample : samples) {
            if (sample.source != selected->source || sample.time < start()) continue;
            const QPointF point(xAt(sample.time), yAt(sample.value));
            if (!started) signal.moveTo(point);
            else signal.lineTo(point);
            p.drawEllipse(point, 2, 2);
            started = true;
        }
        p.drawPath(signal);
        p.restore();
    }

    void resizeForTracks() { setMinimumHeight(header + int(m_show.timelines().size()) * pitch + 28); }
    int span() const { return std::max(1, width() - gutter - 12); }
    double start() const { return std::max(0.0, m_show.elapsed() - m_seconds); }

    static constexpr int gutter = 132, ruler = 24, header = 70, pitch = 25;
    double m_seconds = 15;
    Scenario &m_show;
    quint64 m_selected = 0;
};
} // namespace

QWidget *Scenario::traceView(QWidget *parent)
{
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(new Trace(*this, scroll));
    return scroll;
}

} // namespace pxs::scenario
