#include <pxs/TimelineEditor.h>
#include <pxs/FlowLayout.h>

#include <ColorPicker.h>
#include <Fields.h>
#include <Interactions.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QStatusTipEvent>
#include <QVBoxLayout>

#include <memory>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace pxs::timelineview {

namespace {

// A setting's name that puts its default back when it is clicked (underlined, in the accent, under the pointer)
class ResetLabel : public QLabel
{
public:
    ResetLabel(const QString &text, std::function<void()> reset, QWidget *parent = nullptr) : QLabel(text, parent), m_reset(std::move(reset))
    {
        setCursor(Qt::PointingHandCursor);
        setToolTip(QStringLiteral("Click to reset \"%1\" to its default value").arg(text));
        setProperty("resetLabel", true);
    }

protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton && isEnabled() && m_reset) {
            m_reset();
            e->accept();
            return;
        }
        QLabel::mousePressEvent(e);
    }
    void enterEvent(QEnterEvent *e) override
    {
        if (isEnabled()) {
            QFont f = font();
            f.setUnderline(true);
            setFont(f);
            setForegroundRole(QPalette::Link);
        }
        QLabel::enterEvent(e);
    }
    void leaveEvent(QEvent *e) override
    {
        QFont f = font();
        f.setUnderline(false);
        setFont(f);
        setForegroundRole(QPalette::WindowText);
        QLabel::leaveEvent(e);
    }

private:
    std::function<void()> m_reset;
};

} // namespace

static const QColor kCurve(86, 196, 255);
static const QColor kWave(224, 180, 58);
static const QColor kHandle(235, 235, 240);
static const QColor kPlayhead(76, 217, 100);
static const QColor kCurrentStart(246, 196, 83);
static int s_gestures = 0; // numbers the drags of the colour and event lanes
constexpr int kLaneHeight = 100; // pt: a curve, colour or event lane, whatever the number of tracks
constexpr int kMeterHeight = 36; // pt: the output meter under a curve lane, counted in its height
static constexpr int kPlaybackSteps = 1000000;

static QString playbackTime(double seconds)
{
    if (!std::isfinite(seconds)) return QStringLiteral("—");
    const qint64 ticks = std::llround(std::clamp(seconds, 0.0, 1e9) * 100);
    return QStringLiteral("%1:%2.%3").arg(ticks / 6000, 2, 10, QLatin1Char('0'))
        .arg((ticks / 100) % 60, 2, 10, QLatin1Char('0')).arg(ticks % 100, 2, 10, QLatin1Char('0'));
}

static double playbackClockAt(const Animation &a, double position)
{
    const bool backwards = a.state != AnimState::Stopped && a.backwardsAt(a.clock);
    double clock = a.state == AnimState::Stopped ? position : a.clockAt(position);
    // An exact loop boundary belongs to the next pass in the engine. Leave the
    // handle at the end of this pass rather than wrapping/flipping it on release.
    if (a.loop != AnimLoop::Once && position == (backwards ? 0.0 : a.duration) && clock > 0)
        clock = std::nextafter(clock, 0.0);
    return clock;
}

QString animWaveName(AnimWave w)
{
    switch (w) {
    case AnimWave::Sine: return QStringLiteral("Sine");
    case AnimWave::Triangle: return QStringLiteral("Triangle");
    case AnimWave::Saw: return QStringLiteral("Saw");
    case AnimWave::Square: return QStringLiteral("Step (square)");
    case AnimWave::Random: return QStringLiteral("Random");
    case AnimWave::SmoothRandom: return QStringLiteral("Smooth random");
    }
    return {};
}


void addParamMenu(QMenu *menu, const std::vector<ParamInfo> &params,
                  const std::function<void(QMenu *, const ParamInfo &, const QString &)> &item,
                  bool nested)
{
    const QString separator = QStringLiteral(" › ");
    QHash<QMenu *, QHash<QString, QMenu *>> submenus;
    for (const auto &p : params) {
        QMenu *into = menu;
        const auto cut = p.label.lastIndexOf(separator);
        if (cut >= 0) {
            const QString category = p.label.left(cut);
            const auto parts = nested ? category.split(separator) : QStringList{category};
            for (const auto &part : parts) {
                auto &submenu = submenus[into][part];
                if (!submenu) submenu = into->addMenu(part);
                into = submenu;
            }
        }
        item(into, p, p.label.mid(cut < 0 ? 0 : cut + separator.size()));
    }
}

static QString num(double v)
{
    return std::abs(v) >= 100 ? QString::number(v, 'f', 0) : QString::number(v, 'f', std::abs(v) >= 10 ? 1 : 2);
}

std::vector<ParamInfo> animationMenuParams(const TimelineHost *host, quint64 layer)
{
    const auto colors = host->animatableColors(layer);
    const auto points = host->animatablePoints(layer);
    std::vector<ParamInfo> out;
    for (const auto &p : host->animatableParams(layer)) {
        for (const auto &color : colors)
            if (p.path == color.path + "/r") out.push_back(color);
        for (const auto &point : points)
            if (p.path == point.path + "/x") out.push_back(point);
        out.push_back(p);
    }
    return out;
}

// A step between the ticks of the seconds, at least `px` pixels apart
static double tickStep(double duration, double width, double px)
{
    const double minimum = std::max(0.0, duration) * px / std::max(1.0, width);
    for (double s : {0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0,
                     1200.0, 1800.0, 3600.0, 7200.0, 14400.0, 21600.0, 43200.0, 86400.0})
        if (s >= minimum) return s;
    double step = 86400;
    while (step < minimum && std::isfinite(step * 2)) step *= 2;
    return step;
}

static bool sameKeys(const std::vector<AnimKey> &a, const std::vector<AnimKey> &b)
{
    if (a.size() != b.size()) return false;
    for (size_t k = 0; k < a.size(); ++k) {
        const AnimKey &x = a[k], &y = b[k];
        if (x.t != y.t || x.v != y.v || x.curve != y.curve || x.isCurrentValue != y.isCurrentValue || x.inDt != y.inDt ||
            x.inDv != y.inDv || x.outDt != y.outDt || x.outDv != y.outDv || x.rgb != y.rgb || x.args != y.args)
            return false;
    }
    return true;
}

static bool sameTrack(const AnimTrack &a, const AnimTrack &b)
{
    if (a.name != b.name || a.slug != b.slug || a.layer != b.layer || a.param != b.param || a.enabled != b.enabled || a.oscillator != b.oscillator || a.unitCurve != b.unitCurve ||
        a.color != b.color || a.event != b.event || a.wave != b.wave || a.period != b.period || a.center != b.center ||
        a.amplitude != b.amplitude || a.phase != b.phase || a.seed != b.seed || !sameKeys(a.keys, b.keys) ||
        a.axes.size() != b.axes.size() || a.dataFilters != b.dataFilters ||
        a.targetFilters != b.targetFilters || a.additionalTargets != b.additionalTargets)
        return false;
    for (size_t i = 0; i < a.axes.size(); ++i) if (!sameTrack(a.axes[i], b.axes[i])) return false;
    return true;
}

bool sameAnimation(const Animation &a, const Animation &b)
{
    if (a.duration != b.duration || a.loop != b.loop || a.repeat != b.repeat || a.speed != b.speed ||
        a.tracks.size() != b.tracks.size()) return false;
    for (size_t i = 0; i < a.tracks.size(); ++i) if (!sameTrack(a.tracks[i], b.tracks[i])) return false;
    return true;
}

// ---------------------------------------------------------------------------
// CurveLane

static bool startsFromCurrent(const AnimTrack &t) { return !t.oscillator && !t.keys.empty() && t.keys.front().isCurrentValue; }

XyPathPreview::XyPathPreview(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("xyPathPreview"));
    setFixedHeight(150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::CrossCursor);
    setAccessibleName(QStringLiteral("XY path preview"));
    setToolTip(QStringLiteral("Sampled XY path for the current pass. Click or drag along the path to seek both axes.\n"
                              "Blue: start. Gold: end. Green: playhead. Disabled axes use their current parameter value.\n"
                              "X and Y use the ranges shown; this is a parameter plot, not a composition view."));
}

void XyPathPreview::setTrack(const AnimTrack &track, double duration,
                           const std::array<std::pair<double, double>, 2> &ranges)
{
    m_track = track;
    m_duration = std::max(.05, duration);
    m_ranges = ranges;
    m_dirty = true;
    updateCaptures();
    update();
}

void XyPathPreview::setPlayhead(double position, double played, bool backwards, bool running)
{
    // Waves follow elapsed time, even when the pass wraps or runs backwards.
    const double origin = running ? played + (backwards ? position : -position) : 0;
    const bool moved = std::abs(position - m_position) > 1e-7;
    if (std::abs(origin - m_origin) > 1e-7 || backwards != m_backwards || running != m_running) m_dirty = true;
    m_position = position;
    m_origin = origin;
    m_backwards = backwards;
    m_running = running;
    updateCaptures();
    if (moved || m_dirty) update();
}

void XyPathPreview::setLive(const std::array<double, 2> &captured, const std::array<double, 2> &live)
{
    if (m_track.isPoint()) for (size_t c = 0; c < 2; ++c)
        if (!m_track.axes[c].enabled && live[c] != m_live[c]) m_dirty = true;
    m_live = live;
    m_captured = captured;
    updateCaptures();
    if (m_dirty) update();
}

void XyPathPreview::updateCaptures()
{
    if (!m_track.isPoint()) return;
    for (size_t c = 0; c < 2; ++c) {
        auto &axis = m_track.axes[c];
        if (!startsFromCurrent(axis)) continue;
        const double value = m_running ? (std::isfinite(m_captured[c]) ? m_captured[c] : axis.keys.front().v) : m_live[c];
        if (axis.captured != value) { axis.captured = value; m_dirty = true; }
    }
}

std::array<double, 2> XyPathPreview::valueAt(double position) const
{
    if (!m_track.isPoint()) return {NAN, NAN};
    const double time = std::clamp(position, 0.0, m_duration);
    const double played = m_running ? std::max(0.0, m_origin + (m_backwards ? -time : time)) : time;
    return {m_track.axes[0].enabled ? m_track.axes[0].valueAt(time, played) : m_live[0],
            m_track.axes[1].enabled ? m_track.axes[1].valueAt(time, played) : m_live[1]};
}

void XyPathPreview::samplePath()
{
    if (!m_dirty) return;
    m_dirty = false;
    const double infinity = std::numeric_limits<double>::infinity();
    for (auto &[lo, hi] : m_bounds) { lo = infinity; hi = -infinity; }
    // Bounded work, cached between edits/passes. Points do not draw false lines
    // across jumps in held keys, square waves or sample-and-hold random waves.
    constexpr int steps = 384;
    m_samples.clear();
    m_samples.reserve(steps + 1);
    for (int k = 0; k <= steps; ++k) {
        const auto value = valueAt(m_duration * k / steps);
        m_samples.push_back(value);
        for (size_t c = 0; c < 2; ++c) if (std::isfinite(value[c])) {
            m_bounds[c].first = std::min(m_bounds[c].first, value[c]);
            m_bounds[c].second = std::max(m_bounds[c].second, value[c]);
        }
    }
    for (size_t c = 0; c < 2; ++c) {
        auto &[lo, hi] = m_bounds[c];
        if (!std::isfinite(lo) || !std::isfinite(hi)) { lo = 0; hi = 1; }
        if (hi - lo < 1e-9) {
            double span = std::abs(m_ranges[c].second - m_ranges[c].first) * .02;
            if (!std::isfinite(span)) span = 1;
            span = std::max({span, std::abs(lo) * 1e-6, 1e-6});
            lo -= span / 2; hi += span / 2;
        }
        const double padding = (hi - lo) * .04;
        lo -= padding; hi += padding;
    }
}

QRectF XyPathPreview::plotRect() const { return QRectF(rect()).adjusted(38, 22, -12, -24); }

QPointF XyPathPreview::mapPoint(const std::array<double, 2> &value) const
{
    const auto area = plotRect();
    return {area.left() + (value[0] - m_bounds[0].first) / (m_bounds[0].second - m_bounds[0].first) * area.width(),
            area.bottom() - (value[1] - m_bounds[1].first) / (m_bounds[1].second - m_bounds[1].first) * area.height()};
}

void XyPathPreview::paintEvent(QPaintEvent *)
{
    samplePath();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(26, 26, 30));
    const auto area = plotRect();
    if (area.width() <= 0 || area.height() <= 0) return;
    p.setPen(QColor(70, 70, 80)); p.drawRect(area);
    p.setPen(QColor(44, 44, 50));
    for (int k = 1; k < 4; ++k) {
        const double x = area.left() + area.width() * k / 4;
        const double y = area.top() + area.height() * k / 4;
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    }
    QFont f = font(); f.setPointSizeF(f.pointSizeF() * .8); p.setFont(f);
    p.setPen(QColor(185, 185, 195));
    p.drawText(QRectF(5, 1, width() - 10, 18), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("XY path · current pass"));
    p.drawText(QRectF(0, area.top() - 4, 35, 16), Qt::AlignRight, num(m_bounds[1].second));
    p.drawText(QRectF(0, area.bottom() - 12, 35, 16), Qt::AlignRight, num(m_bounds[1].first));
    p.drawText(QRectF(0, area.center().y() - 8, 35, 16), Qt::AlignCenter, QStringLiteral("Y"));
    p.drawText(QRectF(area.left(), area.bottom() + 4, area.width() / 2, 16), Qt::AlignLeft, num(m_bounds[0].first));
    p.drawText(QRectF(area.center().x(), area.bottom() + 4, area.width() / 2, 16), Qt::AlignRight, num(m_bounds[0].second));
    p.drawText(QRectF(area.center().x() - 10, area.bottom() + 4, 20, 16), Qt::AlignCenter, QStringLiteral("X"));
    if (!m_track.isPoint()) return;
    const bool finite = std::any_of(m_samples.begin(), m_samples.end(), [](const auto &v) { return std::isfinite(v[0]) && std::isfinite(v[1]); });
    if (!finite) {
        p.drawText(area, Qt::AlignCenter, QStringLiteral("Both axes need values"));
        return;
    }
    QString held;
    if (!m_track.axes[0].enabled) held = QStringLiteral("X held");
    if (!m_track.axes[1].enabled) held += held.isEmpty() ? QStringLiteral("Y held") : QStringLiteral(" · Y held");
    p.drawText(QRectF(5, 1, width() - 10, 18), Qt::AlignRight | Qt::AlignVCenter, held);
    p.save(); p.setClipRect(area.adjusted(-4, -4, 4, 4));
    for (size_t k = 0; k < m_samples.size(); ++k) {
        if (!std::isfinite(m_samples[k][0]) || !std::isfinite(m_samples[k][1])) continue;
        const double t = double(k) / (m_samples.size() - 1);
        QColor color = QColor::fromRgbF((1 - t) * kCurve.redF() + t * kWave.redF(),
                                       (1 - t) * kCurve.greenF() + t * kWave.greenF(),
                                       (1 - t) * kCurve.blueF() + t * kWave.blueF());
        if (!m_track.enabled) color.setAlphaF(.35f);
        p.setPen(QPen(color, 2.3, Qt::SolidLine, Qt::RoundCap));
        p.drawPoint(mapPoint(m_samples[k]));
    }
    auto marker = [&](double time, const QColor &color, bool square) {
        const auto value = valueAt(time);
        if (!std::isfinite(value[0]) || !std::isfinite(value[1])) return;
        const auto point = mapPoint(value);
        p.setPen(QPen(color, 1.8)); p.setBrush(QColor(26, 26, 30));
        if (square) p.drawRect(QRectF(point.x() - 3, point.y() - 3, 6, 6));
        else p.drawEllipse(point, 4, 4);
    };
    marker(0, kCurve, false); marker(m_duration, kWave, true);
    marker(m_position, m_running ? kPlayhead : kHandle, false);
    p.restore();
}

void XyPathPreview::seekAt(QPointF position)
{
    samplePath();
    if (!plotRect().contains(position) || m_samples.size() < 2) return;
    double best = std::numeric_limits<double>::infinity(), time = 0;
    bool found = false;
    for (size_t k = 0; k < m_samples.size(); ++k) {
        const auto &value = m_samples[k];
        if (!std::isfinite(value[0]) || !std::isfinite(value[1])) continue;
        const auto delta = mapPoint(value) - position;
        const double distance = QPointF::dotProduct(delta, delta), candidate = m_duration * k / (m_samples.size() - 1);
        if (distance < best - 1e-6 || (std::abs(distance - best) <= 1e-6 && std::abs(candidate - m_position) < std::abs(time - m_position))) {
            best = distance; time = candidate; found = true;
        }
    }
    if (found) emit seekRequested(time);
}

void XyPathPreview::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !plotRect().contains(event->position())) return;
    m_dragging = true;
    seekAt(event->position());
}

void XyPathPreview::mouseMoveEvent(QMouseEvent *event) { if (m_dragging) seekAt(event->position()); }
void XyPathPreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) { if (m_dragging) seekAt(event->position()); m_dragging = false; }
}


// ---------------------------------------------------------------------------
// TimeRuler

TimeRuler::TimeRuler(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(22);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Click or drag: go to that time (the values follow) · ⌘/Ctrl+wheel: zoom · wheel: move"));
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
    p.fillRect(rect(), QColor(34, 34, 38));
    const double m = CurveLane::kMargin, w = width() - 2 * m;
    auto x = [&](double t) { return m + (t - m_t0) / (m_t1 - m_t0) * w; };
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.8);
    p.setFont(f);
    const int labelSpace = p.fontMetrics().horizontalAdvance(QString::number(std::max(std::abs(m_t0), std::abs(m_t1)), 'f', 2)) + 12;
    const double step = tickStep(m_t1 - m_t0, w, std::max(50, labelSpace));
    const int decimals = step < 0.5 ? 2 : step < 1 ? 1 : 0;
    double lastLabelRight = -10;
    for (long long i = std::max(0LL, (long long)std::ceil(m_t0 / step)); i * step <= std::min(m_t1, m_duration) + 1e-9; ++i) {
        const double t = i * step;
        p.setPen(QColor(90, 90, 98));
        p.drawLine(QPointF(x(t), height() - 6), QPointF(x(t), height()));
        const QString label = QString::number(t, 'f', decimals);
        const int labelWidth = p.fontMetrics().horizontalAdvance(label);
        const double labelX = std::clamp(x(t) + 2, 0.0, std::max(0.0, double(width() - labelWidth - 2)));
        if (labelX >= lastLabelRight + 8) {
            p.setPen(QColor(194, 194, 204));
            p.drawText(QRectF(labelX, 0, labelWidth + 1, height() - 4), Qt::AlignLeft | Qt::AlignVCenter, label);
            lastLabelRight = labelX + labelWidth;
        }
    }
    if (m_shown) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(kPlayhead);
        p.setPen(Qt::NoPen);
        const double px = x(m_playhead);
        p.drawPolygon(QPolygonF({QPointF(px - 5, 0), QPointF(px + 5, 0), QPointF(px, 8)}));
        p.fillRect(QRectF(px - 0.75, 0, 1.5, height()), kPlayhead);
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

// ---------------------------------------------------------------------------
// ColorLane

static QColor rgbColor(const std::array<double, 3> &rgb)
{
    return QColor::fromRgbF(std::clamp(rgb[0], 0.0, 1.0), std::clamp(rgb[1], 0.0, 1.0),
                            std::clamp(rgb[2], 0.0, 1.0));
}

ColorLane::ColorLane(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("colorLane"));
    setMinimumHeight(90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(QStringLiteral("Click an empty space: add a color key · drag a key: move in time · double-click: edit color\n"
                              "Right-click: color, time, transition, delete · Delete: remove selected key · Ctrl/⌘+wheel: zoom time"));
}

void ColorLane::setTrack(const AnimTrack &track, double duration)
{
    if (track.layer != m_track.layer || track.param != m_track.param) m_live = track.capturedRgb;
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

AnimTrack ColorLane::shown() const
{
    AnimTrack track = m_track;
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
    const AnimTrack drawn = shown();
    p.fillRect(rect(), QColor(26, 26, 30));
    const QRect strip(CurveLane::kMargin, 38, std::max(1, width() - 2 * CurveLane::kMargin), std::max(20, height() - 60));
    p.setClipRect(strip);
    if (!m_track.keys.empty()) {
        // Sample the engine's RGB interpolation: hold and easing previews cannot diverge from playback.
        for (int x = strip.left(); x <= strip.right(); ++x) {
            p.setPen(rgbColor(drawn.colorAt(tOf(x))));
            p.drawLine(x, strip.top(), x, strip.bottom());
        }
    } else {
        p.fillRect(strip, QColor(44, 44, 50));
        p.setPen(QColor(175, 175, 182));
        p.drawText(strip, Qt::AlignCenter, QStringLiteral("Click to choose a color"));
    }
    p.setClipping(false);
    p.setPen(QColor(74, 74, 82));
    p.drawRect(strip.adjusted(0, 0, -1, -1));
    const double step = tickStep(m_t1 - m_t0, strip.width(), 70);
    for (double t = std::ceil(m_t0 / step) * step; t <= m_t1 + 1e-9; t += step) {
        p.setPen(QColor(65, 65, 73));
        p.drawLine(QPointF(xOf(t), height() - 18), QPointF(xOf(t), height()));
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const auto &key = m_track.keys[i];
        const double x = xOf(key.t);
        if (x < 0 || x > width()) continue;
        const bool selected = int(i) == m_selected;
        const bool current = i == 0 && key.isCurrentValue;
        p.setPen(QPen(current ? kCurrentStart : selected ? QColor(Qt::white) : QColor(110, 110, 120), current ? 2.5 : selected ? 2 : 1));
        p.setBrush(rgbColor(drawn.keyColor(i)));
        if (current) {
            p.drawPolygon(QPolygonF({QPointF(x, 8), QPointF(x + 9, 21), QPointF(x, 34), QPointF(x - 9, 21)}));
            QFont bold = p.font(); bold.setBold(true); p.setFont(bold);
            p.drawText(QRectF(x + 14, 11, 100, 20), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("CURRENT"));
        } else p.drawRoundedRect(QRectF(x - 7, 11, 14, 21), 3, 3);
        p.drawLine(QPointF(x, 32), QPointF(x, strip.bottom()));
        p.setBrush(selected ? Qt::white : QColor(160, 160, 170));
        p.drawPolygon(QPolygonF({QPointF(x - 4, 33), QPointF(x + 4, 33), QPointF(x, 38)}));
        if (selected) {
            p.setPen(QColor(210, 210, 220));
            p.drawText(QRectF(12, height() - 18, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1 s   %2%3").arg(key.t, 0, 'f', 2).arg(current ? QStringLiteral("CURRENT · ") : QString())
                           .arg(rgbColor(drawn.keyColor(i)).name().toUpper()));
        }
    }
    if (m_shown) {
        p.setPen(QPen(kPlayhead, 1.5));
        p.drawLine(QPointF(xOf(m_playhead), 0), QPointF(xOf(m_playhead), height()));
    }
}

void ColorLane::editColor(int key, double time)
{
    const bool existing = key >= 0 && key < int(m_track.keys.size());
    const AnimTrack drawn = shown();
    auto rgb = existing ? drawn.keyColor(size_t(key)) : drawn.colorAt(time);
    if (!std::isfinite(rgb[0])) rgb = m_current ? m_current() : std::array<double, 3>{1, 1, 1};
    const QPointer<ColorLane> guard(this);
    const QColor color = ColorPicker::getColor(rgbColor(rgb), window(), QStringLiteral("Color Key"),
                                               QStringLiteral("ui/colorPickerMode/timeline"), false);
    if (!guard || !color.isValid()) return;
    if (!existing) {
        AnimKey added{time, 0, 0};
        auto it = std::lower_bound(m_track.keys.begin(), m_track.keys.end(), time, [](const AnimKey &k, double t) { return k.t < t; });
        key = int(it - m_track.keys.begin());
        m_track.keys.insert(it, added);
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
    const double steps = (e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else if ((e->modifiers() & Qt::ShiftModifier) || e->angleDelta().x()) emit panTime(-steps * .1 * (m_t1 - m_t0));
    else { e->ignore(); return; }
    e->accept();
}
void ColorLane::contextMenuEvent(QContextMenuEvent *e)
{
    const int key = keyAt(e->pos());
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (key < 0) menu->addAction(QStringLiteral("Add Color Key…"), this, [this, t = tOf(e->pos().x())] { editColor(-1, t); });
    else {
        m_selected = key; update();
        if (key == 0) {
            auto *current = menu->addAction(QStringLiteral("Start from the current value"), this, [this](bool on) {
                m_track.keys.front().isCurrentValue = on;
                if (on && m_current) m_live = m_track.keys.front().rgb = m_current();
                update(); emit edited(m_track, 0);
            });
            current->setCheckable(true);
            current->setChecked(m_track.keys.front().isCurrentValue);
            current->setToolTip(QStringLiteral("Capture the full RGB color when playback starts; keep Alpha independent"));
            menu->addSeparator();
        }
        menu->addAction(QStringLiteral("Color…"), this, [this, key] { editColor(key); });
        menu->addAction(QStringLiteral("Time…"), this, [this, key] {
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
        auto *curve = menu->addMenu(QStringLiteral("Transition to the next key"));
        for (int c : {0, 1, 2, 3, 4, 5, int(kAnimHold)}) {
            auto *action = curve->addAction(animCurveName(c), this, [this, key, c] {
                if (key < 0 || key >= int(m_track.keys.size())) return;
                m_track.keys[size_t(key)].curve = c;
                update(); emit edited(m_track, 0);
            });
            action->setCheckable(true);
            action->setChecked(m_track.keys[size_t(key)].curve == c);
        }
        menu->addSeparator();
        menu->addAction(QStringLiteral("Delete Key"), this, [this, key] { removeKey(key); });
    }
    menu->popup(e->globalPos());
}

// ---------------------------------------------------------------------------
// EventLane

static const QColor kEventFlag(255, 140, 66);

EventLane::EventLane(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("eventLane"));
    setMinimumHeight(56);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setToolTip(QStringLiteral("Click an empty space: add an event · drag a flag: move in time · double-click: delete\n"
                              "Right-click: time, value, delete · Delete: remove selected flag · Ctrl/⌘+wheel: zoom time"));
}

void EventLane::setTrack(const AnimTrack &track, double duration, const ParamInfo &target)
{
    m_track = track;
    m_target = target;
    m_duration = std::max(.05, duration);
    if (m_selected >= int(track.keys.size())) m_selected = -1;
    update();
}

// What one typed argument reads as on a flag
static QString argumentText(const pxs::core::Value &a)
{
    if (a.isNil()) return QStringLiteral("nil");
    if (const auto *blob = a.get<pxs::core::Blob>()) return QStringLiteral("blob %1 B").arg(blob->size());
    if (a.get<pxs::core::Vec2>() || a.get<pxs::core::Vec3>() || a.get<pxs::core::Vec4>()) return QStringLiteral("floats");
    return QString::fromStdString(a.text());
}

QString EventLane::valueText(int key) const
{
    if (key >= 0 && key < int(m_track.keys.size()) && !m_track.keys[size_t(key)].args.empty()) {
        QStringList parts;
        for (const pxs::core::Value &a : m_track.keys[size_t(key)].args) parts << argumentText(a);
        return parts.join(QStringLiteral(", "));
    }
    if (!valued() || key < 0 || key >= int(m_track.keys.size())) return {};
    const double v = m_track.keys[size_t(key)].v;
    switch (m_target.type) {
    case ParamInfo::Type::Bool: return v >= .5 ? QStringLiteral("On") : QStringLiteral("Off");
    case ParamInfo::Type::Choice:
        return m_target.choices.value(std::clamp(int(std::lround(v)), 0, std::max(0, int(m_target.choices.size()) - 1)));
    default: return QString::number(v, 'g', 5);
    }
}

void EventLane::setKeyValue(int key, double v)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    m_track.keys[size_t(key)].v = v;
    update();
    emit edited(m_track, 0);
}

void EventLane::setView(double t0, double t1) { m_t0 = t0; m_t1 = std::max(t0 + 1e-6, t1); update(); }
void EventLane::setPlayhead(double position, bool shown)
{
    if (position == m_playhead && shown == m_shown) return;
    m_playhead = position; m_shown = shown; update();
}
double EventLane::xOf(double t) const { return CurveLane::kMargin + (t - m_t0) / (m_t1 - m_t0) * (width() - 2 * CurveLane::kMargin); }
double EventLane::tOf(double x) const
{
    return std::clamp(m_t0 + (x - CurveLane::kMargin) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0), 0.0, m_duration);
}
int EventLane::keyAt(QPointF pos) const
{
    int best = -1;
    double distance = 9;
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double d = std::abs(xOf(m_track.keys[i].t) - pos.x());
        if (d <= distance) best = int(i), distance = d;
    }
    return best;
}

void EventLane::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(26, 26, 30));
    const double step = tickStep(m_t1 - m_t0, width() - 2 * CurveLane::kMargin, 70);
    for (double t = std::ceil(m_t0 / step) * step; t <= m_t1 + 1e-9; t += step) {
        p.setPen(QColor(65, 65, 73));
        p.drawLine(QPointF(xOf(t), height() - 18), QPointF(xOf(t), height()));
    }
    p.setPen(QColor(74, 74, 82));
    p.drawLine(QPointF(CurveLane::kMargin, height() - 18), QPointF(width() - CurveLane::kMargin, height() - 18));
    if (m_track.keys.empty()) {
        p.setPen(QColor(175, 175, 182));
        p.drawText(rect().adjusted(0, 0, 0, -18), Qt::AlignCenter, QStringLiteral("Click to add an event"));
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i = 0; i < m_track.keys.size(); ++i) {
        const double x = xOf(m_track.keys[i].t);
        if (x < -20 || x > width() + 20) continue;
        const bool selected = int(i) == m_selected;
        // A flag: its pole down to the time line, its pennant at the top
        p.setPen(QPen(selected ? QColor(Qt::white) : kEventFlag, selected ? 2 : 1.5));
        p.drawLine(QPointF(x, 6), QPointF(x, height() - 18));
        p.setBrush(selected ? QColor(Qt::white) : kEventFlag);
        p.drawPolygon(QPolygonF({QPointF(x, 6), QPointF(x + 14, 12), QPointF(x, 18)}));
        if (valued()) { // what it sets, beside its pennant
            p.setPen(selected ? QColor(Qt::white) : QColor(225, 225, 232));
            p.drawText(QPointF(x + 17, 16), valueText(int(i)));
        }
        if (selected) {
            p.setPen(QColor(210, 210, 220));
            p.drawText(QRectF(12, height() - 18, width() - 24, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1 s").arg(m_track.keys[i].t, 0, 'f', 2));
        }
    }
    if (m_shown) {
        p.setPen(QPen(kPlayhead, 1.5));
        p.drawLine(QPointF(xOf(m_playhead), 0), QPointF(xOf(m_playhead), height()));
    }
}

void EventLane::addKey(double time)
{
    auto it = std::lower_bound(m_track.keys.begin(), m_track.keys.end(), time, [](const AnimKey &k, double t) { return k.t < t; });
    m_selected = int(it - m_track.keys.begin());
    double v = 0; // a switch: the other state than the flag before it (on, off, on…); else as the flag before it
    if (valued() && it != m_track.keys.begin()) v = m_target.type == ParamInfo::Type::Bool ? ((it - 1)->v >= .5 ? 0 : 1) : (it - 1)->v;
    else if (m_target.type == ParamInfo::Type::Bool) v = 1;
    else if (valued() && m_target.isNumber()) v = std::clamp(0.0, m_target.lo, m_target.hi);
    m_track.keys.insert(it, AnimKey{time, v, 0});
    update();
    emit edited(m_track, 0);
}

void EventLane::removeKey(int key)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    m_track.keys.erase(m_track.keys.begin() + key);
    m_selected = m_drag = -1;
    update();
    emit edited(m_track, 0);
}

void EventLane::mousePressEvent(QMouseEvent *e)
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

void EventLane::mouseMoveEvent(QMouseEvent *e)
{
    if (m_panning) {
        emit panTime(-(e->position().x() - m_press.x()) / std::max(1, width() - 2 * CurveLane::kMargin) * (m_t1 - m_t0));
        m_press = e->position();
    } else if (m_drag >= 0 && m_drag < int(m_track.keys.size())) {
        const double lo = m_drag > 0 ? m_track.keys[size_t(m_drag - 1)].t + 1e-6 : 0;
        const double hi = m_drag + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(m_drag + 1)].t - 1e-6 : m_duration;
        if (lo > hi) return;
        m_track.keys[size_t(m_drag)].t = std::clamp(tOf(xOf(m_pressTime) + e->position().x() - m_press.x()), lo, hi);
        update();
        emit edited(m_track, m_gesture);
    }
}

void EventLane::mouseReleaseEvent(QMouseEvent *e)
{
    const bool add = m_add && e->button() == Qt::LeftButton && (e->position() - m_press).manhattanLength() < QApplication::startDragDistance();
    m_add = m_panning = false;
    m_drag = -1;
    if (add) addKey(tOf(e->position().x()));
}
void EventLane::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    m_add = false; m_drag = -1;
    removeKey(keyAt(e->position()));
}
void EventLane::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { removeKey(m_selected); e->accept(); }
    else QWidget::keyPressEvent(e);
}
void EventLane::wheelEvent(QWheelEvent *e)
{
    const double steps = (e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x()) / 120.0;
    if (e->modifiers() & Qt::ControlModifier) emit zoomTime(std::pow(1.2, steps), tOf(e->position().x()));
    else if ((e->modifiers() & Qt::ShiftModifier) || e->angleDelta().x()) emit panTime(-steps * .1 * (m_t1 - m_t0));
    else { e->ignore(); return; }
    e->accept();
}
// The typed arguments a flag sends, one row each: a type, its text. With none, the flag sends its number
void EventLane::editArguments(int key)
{
    if (key < 0 || key >= int(m_track.keys.size())) return;
    static const QStringList kTypes{QStringLiteral("Float"), QStringLiteral("Double"), QStringLiteral("Integer"),
                                    QStringLiteral("Integer 64"), QStringLiteral("Text"), QStringLiteral("Blob (base64)"),
                                    QStringLiteral("Bool")};
    QDialog dialog(window());
    dialog.setWindowTitle(QStringLiteral("Event arguments"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral("Sent once, each time the flag fires. With no argument, the flag sends its number."));
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *rows = new QVBoxLayout;
    layout->addLayout(rows);
    struct Row { QWidget *box; QComboBox *type; QLineEdit *text; bool removed; };
    auto fields = std::make_shared<std::vector<Row>>();
    const auto addRow = [rows, fields, &dialog](int type, const QString &text) {
        auto *box = new QWidget;
        auto *line = new QHBoxLayout(box);
        line->setContentsMargins(0, 0, 0, 0);
        auto *combo = new QComboBox;
        combo->addItems(kTypes);
        combo->setCurrentIndex(type);
        auto *edit = new QLineEdit(text);
        auto *remove = new QPushButton(QStringLiteral("×"));
        remove->setToolTip(QStringLiteral("Remove this argument"));
        line->addWidget(combo);
        line->addWidget(edit, 1);
        line->addWidget(remove);
        rows->addWidget(box);
        fields->push_back({box, combo, edit, false});
        const size_t at = fields->size() - 1;
        QObject::connect(remove, &QPushButton::clicked, &dialog, [fields, at] {
            (*fields)[at].removed = true;
            (*fields)[at].box->hide();
        });
    };
    // What the key sends now, as rows
    for (const pxs::core::Value &a : m_track.keys[size_t(key)].args) {
        if (a.isNil()) continue;
        if (const auto *b = a.get<bool>()) addRow(6, *b ? QStringLiteral("true") : QStringLiteral("false"));
        else if (const auto *i = a.get<std::int32_t>()) addRow(2, QString::number(*i));
        else if (const auto *h = a.get<std::int64_t>()) addRow(3, QString::number(*h));
        else if (const auto *f = a.get<float>()) addRow(0, QString::number(*f, 'g', 9));
        else if (const auto *d = a.get<double>()) addRow(1, QString::number(*d, 'g', 17));
        else if (const auto *s = a.get<std::string>()) addRow(4, QString::fromStdString(*s));
        else if (const auto *blob = a.get<pxs::core::Blob>())
            addRow(5, QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(blob->data()), qsizetype(blob->size())).toBase64()));
        else if (const auto *v3 = a.get<pxs::core::Vec3>()) for (const float f : *v3) addRow(0, QString::number(f, 'g', 9));
        else if (const auto *v2 = a.get<pxs::core::Vec2>()) for (const float f : *v2) addRow(0, QString::number(f, 'g', 9));
        else if (const auto *v4 = a.get<pxs::core::Vec4>()) for (const float f : *v4) addRow(0, QString::number(f, 'g', 9));
    }
    auto *add = new QPushButton(QStringLiteral("Add argument"));
    QObject::connect(add, &QPushButton::clicked, &dialog, [addRow] { addRow(0, {}); });
    layout->addWidget(add);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    const QPointer<EventLane> guard(this);
    if (dialog.exec() != QDialog::Accepted || !guard || key >= int(m_track.keys.size())) return;
    std::vector<pxs::core::Value> args;
    for (const Row &r : *fields) {
        if (r.removed) continue;
        const QString text = r.text->text();
        switch (r.type->currentIndex()) {
        case 0: args.emplace_back(float(text.toDouble())); break;
        case 1: args.emplace_back(text.toDouble()); break;
        case 2: args.emplace_back(text.toInt()); break;
        case 3: args.emplace_back(std::int64_t(text.toLongLong())); break;
        case 4: args.emplace_back(text.toStdString()); break;
        case 5: {
            const QByteArray bytes = QByteArray::fromBase64(text.toLatin1());
            args.emplace_back(pxs::core::Blob(bytes.cbegin(), bytes.cend()));
            break;
        }
        default: {
            const QString word = text.trimmed().toLower();
            args.emplace_back(word == QLatin1String("1") || word == QLatin1String("true") || word == QLatin1String("on"));
            break;
        }
        }
    }
    m_track.keys[size_t(key)].args = std::move(args);
    update();
    emit edited(m_track, 0);
}

void EventLane::contextMenuEvent(QContextMenuEvent *e)
{
    const int key = keyAt(e->pos());
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (key < 0) menu->addAction(QStringLiteral("Add Event"), this, [this, t = tOf(e->pos().x())] { addKey(t); });
    else {
        m_selected = key; update();
        menu->addAction(QStringLiteral("Time…"), this, [this, key] {
            if (key < 0 || key >= int(m_track.keys.size())) return; // reloaded meanwhile
            const double lo = key > 0 ? m_track.keys[size_t(key - 1)].t + 1e-6 : 0;
            const double hi = key + 1 < int(m_track.keys.size()) ? m_track.keys[size_t(key + 1)].t - 1e-6 : m_duration;
            if (lo > hi) return;
            bool ok = false;
            const QPointer<EventLane> guard(this);
            const double t = QInputDialog::getDouble(window(), QStringLiteral("Event"), QStringLiteral("Time (s)"),
                                                     m_track.keys[size_t(key)].t, lo, hi, 3, &ok);
            if (!guard || !ok || key >= int(m_track.keys.size())) return;
            m_track.keys[size_t(key)].t = t;
            update(); emit edited(m_track, 0);
        });
        if (valued()) { // what it sets
            const double v = m_track.keys[size_t(key)].v;
            if (m_target.type == ParamInfo::Type::Bool) {
                for (int on = 1; on >= 0; --on) {
                    auto *a = menu->addAction(on ? QStringLiteral("Sets On") : QStringLiteral("Sets Off"), this,
                                              [this, key, on] { setKeyValue(key, on); });
                    a->setCheckable(true);
                    a->setChecked((v >= .5) == bool(on));
                }
            } else if (m_target.type == ParamInfo::Type::Choice) {
                auto *sets = menu->addMenu(QStringLiteral("Sets"));
                for (int c = 0; c < m_target.choices.size(); ++c) {
                    auto *a = sets->addAction(m_target.choices[c], this, [this, key, c] { setKeyValue(key, c); });
                    a->setCheckable(true);
                    a->setChecked(int(std::lround(v)) == c);
                }
            } else {
                menu->addAction(QStringLiteral("Value…"), this, [this, key] {
                    if (key < 0 || key >= int(m_track.keys.size())) return;
                    bool ok = false;
                    const QPointer<EventLane> guard(this);
                    const double x = QInputDialog::getDouble(window(), QStringLiteral("Event"), m_target.name(),
                                                             m_track.keys[size_t(key)].v, m_target.lo, m_target.hi, 3, &ok);
                    if (guard && ok) setKeyValue(key, x);
                });
            }
        }
        menu->addAction(QStringLiteral("Arguments…"), this, [this, key] { editArguments(key); });
        menu->addSeparator();
        menu->addAction(QStringLiteral("Delete Event"), this, [this, key] { removeKey(key); });
    }
    menu->popup(e->globalPos());
}

// ---------------------------------------------------------------------------
// TrackRow

static NumberBox *numberBox(double lo, double hi, int decimals, double step, const QString &suffix = {})
{
    auto *b = new NumberBox;
    b->setKeyboardTracking(false); // a value typed is taken once it is complete
    b->setRange(lo, hi);
    b->setDecimals(decimals);
    b->setSingleStep(step);
    b->setSuffix(suffix);
    return b;
}

TrackRow::TrackRow(AnimEditor *editor, int index) : m_ed(editor), m_host(editor->host()), m_i(index) {}

AnimTrack &TrackRow::track() { return m_ed->m_edit.tracks[size_t(m_i)]; }
const AnimTrack &TrackRow::track() const { return m_ed->m_edit.tracks[size_t(m_i)]; }
AnimTrack &TrackRow::editedTrack() { return track().isPoint() ? track().axes[size_t(m_axisIndex)] : track(); }
const AnimTrack &TrackRow::editedTrack() const { return track().isPoint() ? track().axes[size_t(m_axisIndex)] : track(); }


class TrackSignalMeter : public QWidget
{
public:
    TrackSignalMeter(const QString &label, const QString &objectName)
    {
        // Its name, its limits and its value on one line; the bar under them takes the whole width
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 4, 0);
        column->setSpacing(0);
        auto *texts = new QHBoxLayout;
        texts->addWidget(new QLabel(label));
        m_low = new QLabel;
        m_high = new QLabel;
        texts->addWidget(m_low);
        texts->addStretch(1);
        texts->addWidget(m_high);
        m_value = new QLabel(QStringLiteral("—"));
        m_value->setMinimumWidth(54);
        m_value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        texts->addWidget(m_value);
        column->addLayout(texts);
        m_bar = new QSlider(Qt::Horizontal);
        m_bar->setObjectName(objectName);
        m_bar->setRange(0, 1000);
        m_bar->setFocusPolicy(Qt::NoFocus);
        m_bar->setAttribute(Qt::WA_TransparentForMouseEvents);
        column->addWidget(m_bar);
    }

    void showValue(double value, std::pair<double, double> span)
    {
        const bool known = std::isfinite(value);
        const auto [lo, hi] = span;
        const double fraction = hi > lo ? std::clamp((value - lo) / (hi - lo), 0.0, 1.0) : 0.5;
        m_bar->setValue(known ? int(std::lround(1000 * fraction)) : 0);
        m_value->setText(known ? QString::number(value, 'g', 5) : QStringLiteral("—"));
        const QString low = QString::number(lo, 'g', 5), high = QString::number(hi, 'g', 5);
        if (m_low->text() != low) m_low->setText(low);
        if (m_high->text() != high) m_high->setText(high);
        const QString limits = QStringLiteral("Range: %1 to %2").arg(low, high);
        if (toolTip() != limits) {
            setToolTip(limits);
            m_bar->setAccessibleDescription(limits);
        }
    }

private:
    QSlider *m_bar;
    QLabel *m_low, *m_high, *m_value;
};

void TrackRow::build()
{
    const bool side = m_ed->layout() == AnimEditor::Layout::Side;
    // Its height is what its lanes and settings need: the spare height of the list never grows it
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    m_outer = new QVBoxLayout(this);
    m_outer->setContentsMargins(0, 0, 0, 0);
    QBoxLayout *box = side ? static_cast<QBoxLayout *>(new QHBoxLayout) : new QVBoxLayout;
    m_outer->addLayout(box);
    box->setContentsMargins(0, 2, 0, 2);
    box->setSpacing(side ? 0 : 3);
    auto *head = new QWidget;
    if (side) {
        head->setFixedWidth(m_ed->headerWidth());
        head->setObjectName("trackHead");
        head->setStyleSheet("#trackHead { background:#27272e; border-right:1px solid #62626e; }");
        head->setAttribute(Qt::WA_StyledBackground);
    }
    auto *g = new QGridLayout(head);
    g->setContentsMargins(side ? 6 : 0, side ? 4 : 0, side ? 6 : 0, side ? 4 : 0);
    g->setHorizontalSpacing(4);
    g->setVerticalSpacing(3);
    // The track's own line: on, its name, delete. A subclass adds its own rows under it (buildHeader)
    m_on = new QCheckBox;
    m_on->setToolTip(QStringLiteral("On: the track drives its lane while the timeline plays"));
    m_trackName = new QLineEdit;
    m_trackName->setMaxLength(32);
    m_trackName->setPlaceholderText(QStringLiteral("Track name"));
    m_trackName->setAccessibleName(QStringLiteral("Track name"));
    auto *del = new QPushButton(QStringLiteral("×"));
    del->setFixedWidth(26);
    del->setToolTip(QStringLiteral("Delete the track"));
    g->addWidget(m_on, 0, 0);
    g->addWidget(m_trackName, 0, 1, 1, 2);
    g->addWidget(del, 0, 3);
    connect(m_on, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling) return;
        track().enabled = on;
        changed();
    });
    connect(m_trackName, &QLineEdit::editingFinished, this, [this] {
        const auto name = m_trackName->text().simplified();
        if (!name.isEmpty() && track().name != name) {
            track().name = name;
            changed(false);
        }
        m_trackName->setText(track().name);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        QTimer::singleShot(0, m_ed, [ed = m_ed, i = m_i] { ed->deleteTrack(i); }); // not from inside this row
    });
    buildHeader(g);
    int r = g->count() ? g->rowCount() : 0;
    m_axisIndex = m_ed->laneView(m_i).axis;
    m_axis = new QComboBox;
    m_axis->setObjectName(QStringLiteral("xyAnimationAxis"));
    m_axis->addItems({QStringLiteral("X"), QStringLiteral("Y")});
    m_axis->setToolTip(QStringLiteral("One XY track, two independent curves or waves sharing the same transport"));
    m_axisOn = new QCheckBox(QStringLiteral("Drive axis"));
    m_axisOn->setObjectName(QStringLiteral("xyAnimationAxisEnabled"));
    g->addWidget(m_axis, r, 0, 1, 2);
    g->addWidget(m_axisOn, r, 2, 1, 2);
    ++r;
    connect(m_axis, qOverload<int>(&QComboBox::activated), this, [this](int axis) {
        m_axisIndex = axis;
        const bool preview = m_ed->laneView(m_i).xyPreview;
        m_ed->laneView(m_i) = {};
        m_ed->laneView(m_i).axis = axis;
        m_ed->laneView(m_i).xyPreview = preview;
        fill();
        m_ed->poll();
    });
    connect(m_axisOn, &QCheckBox::toggled, this, [this](bool on) {
        if (m_filling || !track().isPoint()) return;
        editedTrack().enabled = on;
        changed();
    });

    m_kind = new QComboBox;
    m_kind->addItem(QStringLiteral("Keys"));
    m_kind->addItem(QStringLiteral("Wave"));
    m_kind->addItem(QStringLiteral("Events"));
    m_kind->setToolTip(QStringLiteral("Keys: drawn over the duration (the pattern repeats when it loops; Bézier, easings, holds)\n"
                                      "Wave: a waveform of its own period, going on without a jump across the loops\n"
                                      "Events: sends a value (or fires an action) at each flag, once per flag; pick the target in the menu"));
    m_wave = new QComboBox;
    for (int w = 0; w < kAnimWaveCount; ++w) m_wave->addItem(animWaveName(AnimWave(w)));
    m_wave->setToolTip(QStringLiteral("Saw from -amplitude to +amplitude: on a rotation of 180°, the layer turns round and round.\n"
                                      "Random: a new value each period, held; Smooth random: gliding from one to the next"));
    m_reseed = new QPushButton(QStringLiteral("⟳"));
    m_reseed->setFixedWidth(28);
    m_reseed->setToolTip(QStringLiteral("Other random values"));
    m_osc = new QWidget;
    auto *og = new QGridLayout(m_osc);
    og->setContentsMargins(0, 0, 0, 0);
    og->setHorizontalSpacing(4);
    og->setVerticalSpacing(3);
    m_period = numberBox(0.01, 36000, 2, 0.1, QStringLiteral(" s"));
    m_period->setToolTip(QStringLiteral("Seconds for one wave"));
    m_phase = numberBox(0, 1, 2, 0.05);
    m_phase->setObjectName(QStringLiteral("animationPhase"));
    m_phase->setToolTip(QStringLiteral("Phase in cycles (0..1). For XY: Y phase 0.25 relative to X 0 creates a quarter-cycle offset."));
    m_center = numberBox(-1e6, 1e6, 3, 0.01);
    m_center->setToolTip(QStringLiteral("The value the wave goes around"));
    m_amp = numberBox(-1e6, 1e6, 3, 0.01);
    m_amp->setToolTip(QStringLiteral("How far it goes each way"));
    auto small = [](const QString &t, std::function<void()> reset) {
        auto *l = new ResetLabel(t, std::move(reset));
        l->setStyleSheet("color:#9a9aa0;");
        return l;
    };
    // Their resets: a period of a second, no phase, the way a wave goes around this number (Engine::waveAround)
    auto around = [this](bool center) {
        double c = 0, a = 0;
        m_host->waveAround(editedTrack().layer, editedTrack().param, &c, &a);
        (center ? m_center : m_amp)->setValue(center ? c : a);
    };
    og->addWidget(small(QStringLiteral("Period"), [this] { m_period->setValue(AnimTrack().period); }), 0, 0);
    og->addWidget(m_period, 0, 1);
    og->addWidget(small(QStringLiteral("Phase"), [this] { m_phase->setValue(AnimTrack().phase); }), 0, 2);
    og->addWidget(m_phase, 0, 3);
    og->addWidget(small(QStringLiteral("Center"), [around] { around(true); }), 1, 0);
    og->addWidget(m_center, 1, 1);
    og->addWidget(small(QStringLiteral("Amplitude"), [around] { around(false); }), 1, 2);
    og->addWidget(m_amp, 1, 3);
    og->setColumnStretch(1, 1);
    og->setColumnStretch(3, 1);
    auto *kindRow = new QHBoxLayout;
    kindRow->setSpacing(4);
    kindRow->addWidget(m_kind, 1);
    kindRow->addWidget(m_wave, 2);
    kindRow->addWidget(m_reseed);
    g->addLayout(kindRow, r, 0, 1, 4);
    g->addWidget(m_osc, r + 1, 0, 1, 4);
    m_startCurrent = new QPushButton;
    m_startCurrent->setObjectName(QStringLiteral("startFromCurrent"));
    m_startCurrent->setCheckable(true);
    m_startCurrent->setToolTip(QStringLiteral("Start from the current value: capture the parameter when playback starts, instead of using a fixed first key"));
    g->addWidget(m_startCurrent, r + 2, 0, 1, 4);
    connect(m_startCurrent, &QPushButton::clicked, this, [this](bool on) {
        if (editedTrack().oscillator || editedTrack().keys.empty()) return;
        auto &key = editedTrack().keys.front();
        key.isCurrentValue = on;
        if (on) {
            if (editedTrack().color) m_host->animColorValue(editedTrack().layer, editedTrack().param, &key.rgb);
            else key.v = currentValue();
        }
        updateStartMode();
        changed();
    });
    m_showPath = new QPushButton(QStringLiteral("XY path"));
    m_showPath->setObjectName(QStringLiteral("showXyPath"));
    m_showPath->setCheckable(true);
    m_showPath->setToolTip(QStringLiteral("Show the XY trajectory and seek both axes along it"));
    m_pointPreview = new XyPathPreview;
    g->addWidget(m_showPath, r + 3, 0, 1, 4);
    g->addWidget(m_pointPreview, r + 4, 0, 1, 4);
    connect(m_showPath, &QPushButton::toggled, this, [this](bool on) {
        m_ed->laneView(m_i).xyPreview = on;
        m_pointPreview->setVisible(on && track().isPoint());
        if (on) m_ed->poll();
    });
    connect(m_pointPreview, &XyPathPreview::seekRequested, this, [this](double position) {
        Animation current;
        if (!m_ed->fetch(&current)) return;
        m_ed->control(AnimAction::Seek, playbackClockAt(current, position));
        m_ed->poll();
    });
    if (side) g->setRowStretch(r + 5, 1);
    g->setColumnStretch(1, 1);
    m_lane = new CurveLane;
    m_lane->setFixedHeight(kLaneHeight - kMeterHeight); // with the meter under it, every lane is kLaneHeight, however many tracks there are
    m_lane->setCurrentValue([this] { return currentValue(); });
    box->addWidget(head);
    auto *curveColumn = new QVBoxLayout;
    curveColumn->setContentsMargins(0, 0, 0, 0);
    curveColumn->setSpacing(2);
    box->addLayout(curveColumn, 1);
    curveColumn->addWidget(m_lane);
    m_rawMeter = new TrackSignalMeter(QStringLiteral("Timeline out"), QStringLiteral("animationTimelineSignal"));
    m_rawMeter->setFixedHeight(kMeterHeight);
    curveColumn->addWidget(m_rawMeter);
    m_colorLane = new ColorLane;
    m_colorLane->setCurrentColor([this] {
        std::array<double, 3> rgb{1, 1, 1};
        m_host->animColorValue(editedTrack().layer, editedTrack().param, &rgb);
        return rgb;
    });
    m_colorLane->setFixedHeight(kLaneHeight);
    curveColumn->addWidget(m_colorLane);
    connect(m_colorLane, &ColorLane::edited, this, [this](const AnimTrack &t, int gesture) {
        editedTrack().keys = t.keys;
        updateStartMode();
        changed(false, gesture ? QStringLiteral("track%1/curve%2/axis%3").arg(m_i).arg(gesture).arg(m_axisIndex) : QString());
    });
    connect(m_colorLane, &ColorLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_colorLane, &ColorLane::panTime, m_ed, &AnimEditor::panTime);
    m_eventLane = new EventLane;
    m_eventLane->setFixedHeight(kLaneHeight);
    curveColumn->addWidget(m_eventLane);
    curveColumn->addStretch(1); // the spare height of the row goes under the lanes, not between them
    connect(m_eventLane, &EventLane::edited, this, [this](const AnimTrack &t, int gesture) {
        track().keys = t.keys;
        changed(false, gesture ? QStringLiteral("track%1/lane%2/events").arg(m_i).arg(gesture) : QString());
    });
    connect(m_eventLane, &EventLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_eventLane, &EventLane::panTime, m_ed, &AnimEditor::panTime);

    connect(m_kind, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        AnimTrack &t = editedTrack();
        if (k == 2) { // Events: a track that fires at each flag; where its events go is decided apart from the track
            t.event = true;
            t.oscillator = t.color = false;
            t.axes.clear();
            if (t.keys.empty()) t.keys = {AnimKey{0, 1, 0}}; // one flag at the start
            fill();
            changed();
            return;
        }
        const bool wasEvent = t.event;
        if (wasEvent) { // back to a number: the flags go, the target picker of the application gives a number again
            t.event = false;
            t.param.clear();
            t.keys.clear();
        }
        const bool osc = k == 1;
        if (osc == t.oscillator && !wasEvent) { fill(); return; }
        t.oscillator = osc;
        fill();
        changed();
    });
    connect(m_wave, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        editedTrack().wave = AnimWave(k);
        fill();
        changed();
    });
    connect(m_reseed, &QPushButton::clicked, this, [this] {
        editedTrack().seed = QRandomGenerator::global()->generate() | 1u;
        changed();
    });
    auto value = [this](NumberBox *b, double AnimTrack::*field, const char *name) {
        connect(b, &QDoubleSpinBox::valueChanged, this, [this, field, name](double v) {
            if (m_filling) return;
            editedTrack().*field = v;
            changed(true, QStringLiteral("osc%1/%2/axis%3").arg(m_i).arg(QLatin1String(name)).arg(m_axisIndex)); // the arrows: one step
        });
    };
    value(m_period, &AnimTrack::period, "period");
    value(m_phase, &AnimTrack::phase, "phase");
    value(m_center, &AnimTrack::center, "center");
    value(m_amp, &AnimTrack::amplitude, "amplitude");
    connect(m_lane, &CurveLane::edited, this, [this](const AnimTrack &t, int gesture) {
        editedTrack().keys = t.keys;
        updateStartMode();
        changed(false, gesture ? QStringLiteral("track%1/lane%2/axis%3").arg(m_i).arg(gesture).arg(m_axisIndex) : QString());
    });
    connect(m_lane, &CurveLane::zoomTime, m_ed, &AnimEditor::zoomTime);
    connect(m_lane, &CurveLane::panTime, m_ed, &AnimEditor::panTime);
    connect(m_lane, &CurveLane::zoomValue, this, [this](double factor, double anchor) {
        AnimEditor::LaneView &lv = m_ed->laneView(m_i);
        double vlo = 0, vhi = 1;
        const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
        const double nlo = anchor - (anchor - vlo) / factor, nhi = anchor + (vhi - anchor) / factor;
        lv.zoom = std::clamp(lv.zoom * factor, 1.0, 1e6);
        lv.center = (nlo + nhi) / 2;
        applyView();
    });
    connect(m_lane, &CurveLane::panValue, this, [this](double dv) {
        AnimEditor::LaneView &lv = m_ed->laneView(m_i);
        double vlo = 0, vhi = 1;
        const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
        lv.center = (vlo + vhi) / 2 + dv;
        applyView();
    });
    fill();
}

QJsonArray &TrackRow::editedFilters()
{
    if (m_filterTarget < 0) return editedTrack().dataFilters;
    if (m_filterTarget == 0) return track().targetFilters;
    return track().additionalTargets[size_t(m_filterTarget - 1)].filters;
}

namespace {

// A track's filters as the shared editor shows them (the same stages, in the same order)
pxs::filterview::FilterChain chainOf(const QJsonArray &array)
{
    pxs::filterview::FilterChain chain;
    for (const auto &value : array) chain.push_back(InteractionStage::fromJson(value.toObject()));
    return chain;
}

QJsonArray jsonOf(const pxs::filterview::FilterChain &chain)
{
    QJsonArray array;
    for (const InteractionStage &stage : chain) array.append(stage.toJson());
    return array;
}

} // namespace

void TrackRow::rebuildFilters()
{
    if (m_filters) {
        m_filters->hide();
        m_filters->deleteLater();
        m_filters = nullptr;
    }
    m_filterEditor = nullptr;
    m_targets = nullptr;
    // Only the selected track's filters exist: they are shown in the inspector's panel, not in the track's row
    if (m_ed->selectedTrack() != m_i) return;
    m_filters = new QWidget;
    m_filters->setObjectName("animationDataFilters");
    m_ed->m_filterHost->addWidget(m_filters);
    auto *layout = new QVBoxLayout(m_filters);
    layout->setContentsMargins(4, 2, 4, 2);
    const int axis = track().isPoint() ? m_axisIndex : -1;
    if (editedTrack().event) {
        m_filters->hide();
        m_filterEditor = nullptr;
        m_targets = nullptr;
        return;
    }
    const auto holders = track().supportsMultipleTargets() ? m_ed->targetHolders()
                                                          : std::vector<std::pair<quint64, QString>>{};
    if (holders.empty() || m_filterTarget > int(track().additionalTargets.size())) m_filterTarget = -1;
    const auto label = [&](quint64 layer, const QString &path) {
        for (const auto &[id, name] : holders) if (id == layer) return name + QStringLiteral(" › ") + path;
        return path;
    };
    // The target row: what the filters are for (the shared ones, or one target), its add and remove, in every application
    m_targets = nullptr;
    if (!holders.empty()) {
        m_targets = new pxs::filterview::TargetChooser;
        // The tabs are the targets only: the shared filters are the editor's own, shown when no tab is chosen
        QStringList labels{label(track().layer, track().param)};
        for (const auto &target : track().additionalTargets) labels << label(target.layer, target.param);
        m_targets->setEntries(labels, m_filterTarget);
        m_targets->setRemovableFrom(1);
        m_targets->setAddMenu([this, holders](QMenu *menu) {
            for (const auto &[layer, name] : holders) {
                const quint64 holder = layer;
                auto params = m_host->animatableParams(holder);
                params.erase(std::remove_if(params.begin(), params.end(), [&](const auto &param) {
                    if (holder == track().layer && param.path == track().param) return true;
                    return std::any_of(track().additionalTargets.begin(), track().additionalTargets.end(), [&](const auto &target) {
                        return holder == target.layer && param.path == target.param;
                    });
                }), params.end());
                if (params.empty()) continue;
                addParamMenu(menu->addMenu(name), params, [this, holder](QMenu *into, const ParamInfo &param, const QString &text) {
                    into->addAction(text, this, [this, holder, path = param.path] {
                        track().additionalTargets.push_back({holder, path, {}});
                        m_filterTarget = int(track().additionalTargets.size());
                        changed(false);
                        rebuildFilters();
                    });
                });
            }
        });
        connect(m_targets, &pxs::filterview::TargetChooser::selected, this, [this](int index) {
            m_filterTarget = m_filterTarget == index ? -1 : index; // the tab chosen again: back to the shared filters
            rebuildFilters();
        });
        connect(m_targets, &pxs::filterview::TargetChooser::removeRequested, this, [this](int index) {
            auto &targets = track().additionalTargets;
            if (index >= 1 && index - 1 < int(targets.size())) targets.erase(targets.begin() + index - 1);
            m_filterTarget = -1;
            changed(false);
            rebuildFilters();
        });
    }
    // The chain: the shared editor (cards, folds, the bars in and out, the add), with the track's driver bindings
    auto *editor = new pxs::filterview::FilterEditor;
    editor->setObjectName(QStringLiteral("animationFilters"));
    editor->setFitContent(true);
    const auto [lo, hi] = m_lane->signalSpan(range());
    pxs::filterview::Signal signal;
    // The title says whose filters the editor shows: the shared ones, or a target's
    if (m_filterTarget < 0) signal.title = QStringLiteral("Shared Filters");
    else if (m_filterTarget == 0) signal.title = label(track().layer, track().param);
    else signal.title = label(track().additionalTargets[size_t(m_filterTarget - 1)].layer, track().additionalTargets[size_t(m_filterTarget - 1)].param);
    signal.tooltip = QStringLiteral("Applied one after the other, from the top, between the track's range and its value");
    signal.unfolded = true;
    signal.lo = lo;
    signal.hi = hi;
    signal.text = [](double v) { return QString::number(v, 'g', 5); };
    signal.decorate = [this, axis](int index, const QString &key, QWidget *, QWidget *field) {
        if (m_filterTarget >= 0 || !field) return; // a target's own filters are not driven
        const QString base = QStringLiteral("filters/%1/").arg(index + 1);
        if (key == QLatin1String("enable")) m_ed->bindDriverWidget(field, axis, base + QStringLiteral("enable"));
        else if (key == QLatin1String("op")) m_ed->bindDriverWidget(field, axis, base + QStringLiteral("operation"));
        else m_ed->bindDriverWidget(field, axis, base + key);
    };
    editor->setSignal(signal, chainOf(editedFilters()));
    connect(editor, &pxs::filterview::FilterEditor::chainEdited, this,
            [this](const pxs::filterview::FilterChain &chain, const QString &, const QString &merge) {
                editedFilters() = jsonOf(chain);
                changed(false, merge.isEmpty() ? merge : QString::number(m_filterTarget) + QLatin1Char(':') + merge);
            });
    // The filters are always there; the targets are tabs under them, to choose whose filters show
    layout->addWidget(editor, 1);
    if (m_targets) layout->addWidget(m_targets);
    m_filterEditor = editor;
}

void TrackRow::showSignals()
{
    if (!isVisible() || track().color || track().event) return;
    const AnimTrack &t = editedTrack();
    double input = m_lane->sampleAtPlayhead();
    QString filterPath = t.param;
    if (m_filterTarget == 0) filterPath = t.targetFilterPath(t.layer, t.param);
    if (m_filterTarget > 0 && m_filterTarget <= int(t.additionalTargets.size())) {
        const auto &target = t.additionalTargets[size_t(m_filterTarget - 1)];
        filterPath = t.targetFilterPath(target.layer, target.param);
    }
    filterPath = t.filterStatePath(filterPath, size_t(m_i));
    std::vector<double> stages;
    if (m_filterEditor) {
        double filteredInput = 0;
        // A timeline uses its own id. Layer animations use id 0.
        if (m_host->animationFilterSignal(t.layer, m_ed->m_edit.id, filterPath, &filteredInput, &stages) ||
            (m_filterTarget < 0 && m_host->animationFilterSignal(t.layer, 0, filterPath, &filteredInput, &stages)))
            input = filteredInput;
    }
    auto span = m_lane->signalSpan(range());
    if (m_filterTarget >= 0)
        for (const auto &value : t.dataFilters)
            span = InteractionStage::fromJson(value.toObject()).outputSpan(span);
    m_rawMeter->showValue(input, span);
    if (m_filterEditor) m_filterEditor->setTrace(true, input, stages);
}

void TrackRow::fill()
{
    m_filling = true;
    m_on->setChecked(track().enabled);
    m_trackName->setText(track().name);
    const AnimTrack &t = editedTrack();
    m_axis->setVisible(track().isPoint());
    m_axisOn->setVisible(track().isPoint());
    m_axis->setCurrentIndex(m_axisIndex);
    m_axisOn->setChecked(t.enabled);
    m_showPath->setVisible(track().isPoint());
    m_showPath->setChecked(m_ed->laneView(m_i).xyPreview);
    m_pointPreview->setVisible(track().isPoint() && m_showPath->isChecked());
    const bool number = !t.color && !t.event;
    m_kind->setVisible(!t.color);
    m_lane->setVisible(number);
    m_rawMeter->setVisible(number);
    m_colorLane->setVisible(t.color && !t.event);
    m_eventLane->setVisible(t.event);
    m_kind->setCurrentIndex(t.event ? 2 : t.oscillator ? 1 : 0);
    m_wave->setCurrentIndex(int(t.wave));
    m_wave->setVisible(number && t.oscillator);
    m_reseed->setVisible(number && t.oscillator && (t.wave == AnimWave::Random || t.wave == AnimWave::SmoothRandom));
    m_osc->setVisible(number && t.oscillator);
    m_period->setValue(t.period);
    m_phase->setValue(t.phase);
    m_center->setValue(t.center);
    m_amp->setValue(t.amplitude);
    const int driverAxis = track().isPoint() ? m_axisIndex : -1;
    m_ed->bindDriverWidget(m_period, driverAxis, "wave/period");
    m_ed->bindDriverWidget(m_center, driverAxis, "wave/center");
    m_ed->bindDriverWidget(m_amp, driverAxis, "wave/amplitude");
    m_ed->bindDriverWidget(m_phase, driverAxis, "wave/phase");
    rebuildFilters();
    m_filling = false;
    updateStartMode();
    updateLane();
}

void TrackRow::updateStartMode()
{
    const bool current = startsFromCurrent(editedTrack());
    m_startCurrent->setVisible(!editedTrack().oscillator && !editedTrack().event && !editedTrack().keys.empty());
    m_startCurrent->setChecked(current);
    m_startCurrent->setText(current ? QStringLiteral("↗ CURRENT VALUE") : QStringLiteral("Start: first key"));
    m_startCurrent->setAccessibleName(current ? QStringLiteral("Start from current value enabled") : QStringLiteral("Start from current value disabled"));
    m_startCurrent->setStyleSheet(current ? QStringLiteral("QPushButton { background:#f6c453; color:#19191d; border:2px solid #ffe4a1; border-radius:4px; font-weight:bold; padding:4px 6px; }") : QString());
}

void TrackRow::setPlayhead(double pos, double played, bool backwards, bool shown)
{
    m_lane->setPlayhead(pos, shown, played, backwards);
    m_colorLane->setPlayhead(pos, shown);
    m_eventLane->setPlayhead(pos, shown);
    m_pointPreview->setPlayhead(pos, played, backwards, shown);
}

void TrackRow::setLive(double captured, const std::array<double, 3> &capturedRgb, const std::array<double, 2> &capturedXy, bool running)
{
    if (track().isPoint() && m_pointPreview->isVisible()) {
        std::array<double, 2> live{};
        for (size_t c = 0; c < 2; ++c) m_host->animParamValue(track().layer, track().axes[c].param, &live[c]);
        m_pointPreview->setLive(capturedXy, live);
    }
    if (track().isPoint()) captured = capturedXy[size_t(m_axisIndex)];
    if (editedTrack().color) {
        auto rgb = capturedRgb;
        if (!running) m_host->animColorValue(editedTrack().layer, editedTrack().param, &rgb);
        else if (!std::all_of(rgb.begin(), rgb.end(), [](double v) { return std::isfinite(v); }) && !editedTrack().keys.empty())
            rgb = editedTrack().keys.front().rgb; // enabled mid-play: the engine uses this placeholder until the next start
        m_colorLane->setLive(rgb);
    } else if (!m_lane->track().keys.empty() && m_lane->track().keys.front().isCurrentValue)
        m_lane->setLive(running ? (std::isfinite(captured) ? captured : editedTrack().keys.front().v) : currentValue());
    showSignals();
}

std::pair<double, double> TrackRow::fullRange() const
{
    if (editedTrack().unitCurve && !editedTrack().oscillator) return {0.0, 1.0};
    return {m_lane->fullLo(), m_lane->fullHi()};
}

std::pair<double, double> TrackRow::range() const { return m_ed->rangeOf(editedTrack()); }

double TrackRow::currentValue() const
{
    const AnimTrack &t = editedTrack();
    double v = 0;
    if (!m_host->animParamValue(t.layer, t.param, &v)) return range().first;
    return v;
}

void TrackRow::updateLane()
{
    const auto [lo, hi] = range();
    m_lane->setTrack(editedTrack(), m_ed->m_edit.duration, lo, hi);
    m_colorLane->setTrack(editedTrack(), m_ed->m_edit.duration);
    ParamInfo target{{}, {}, ParamInfo::Type::Trigger};
    if (track().event) m_host->parameterInfo(track().layer, track().param, &target);
    m_eventLane->setTrack(track(), m_ed->m_edit.duration, target);
    if (track().isPoint())
        m_pointPreview->setTrack(track(), m_ed->m_edit.duration, {m_ed->rangeOf(track().axes[0]), m_ed->rangeOf(track().axes[1])});
    applyView();
}

void TrackRow::applyView()
{
    double vlo = 0, vhi = 1;
    const auto [lo, hi] = m_ed->m_overlayIndex == m_i && m_ed->m_overlayRange
        ? *m_ed->m_overlayRange : fullRange();
    m_ed->viewOfLane(m_i, lo, hi, &vlo, &vhi);
    m_lane->setView(m_ed->m_t0, m_ed->m_t1, vlo, vhi);
    m_colorLane->setView(m_ed->m_t0, m_ed->m_t1);
    m_eventLane->setView(m_ed->m_t0, m_ed->m_t1);
}

void TrackRow::changed(bool lane, const QString &mergeKey)
{
    if (lane) updateLane();
    else if (track().isPoint())
        m_pointPreview->setTrack(track(), m_ed->m_edit.duration, {m_ed->rangeOf(track().axes[0]), m_ed->rangeOf(track().axes[1])});
    m_ed->commit(QStringLiteral("Edit Animation"), mergeKey);
}

// ---------------------------------------------------------------------------
// AnimEditor

AnimEditor::AnimEditor(TimelineHost *host, QUndoStack *undo, Layout layout, bool scrollTracks, QWidget *parent)
    : QWidget(parent), m_host(host), m_undo(undo), m_layout(layout), m_scrollTracks(scrollTracks)
{
    const bool side = layout == Layout::Side;
    // The inspector's panel: a track picker, then the selected track's filters (its editor is put here by its row)
    m_filterPanel = new QWidget(this);
    m_filterPanel->hide();
    auto *panel = new QVBoxLayout(m_filterPanel);
    panel->setContentsMargins(4, 4, 4, 4);
    m_trackPick = new QComboBox;
    m_trackPick->setObjectName(QStringLiteral("inspectorTrack"));
    m_trackPick->setAccessibleName(QStringLiteral("Track"));
    m_trackPick->setToolTip(QStringLiteral("The track whose filters are shown"));
    connect(m_trackPick, qOverload<int>(&QComboBox::activated), this, [this](int at) { selectTrack(m_trackPick->itemData(at).toInt()); });
    panel->addWidget(m_trackPick);
    m_filterHost = new QVBoxLayout;
    panel->addLayout(m_filterHost);
    panel->addStretch(1);
    qApp->installEventFilter(this);
    m_main = new QVBoxLayout(this);
    m_main->setContentsMargins(0, 0, 0, 0);
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(side ? 6 : 4);
    m_main->addWidget(m_body, 1);

    auto *controls = new QWidget(m_body);
    auto *controlsLayout = new QVBoxLayout(controls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->setSpacing(v->spacing());
    m_controls = controlsLayout;
    v->addWidget(controls);

    // Transport, duration, speed, loop
    m_play = new QPushButton(QStringLiteral("▶ PLAY"));
    m_pause = new QPushButton(side ? QStringLiteral("❚❚ Pause") : QStringLiteral("❚❚"));
    m_stop = new QPushButton(side ? QStringLiteral("■ Stop") : QStringLiteral("■"));
    m_rewind = new QPushButton(QStringLiteral("⏮"));
    m_play->setToolTip(QStringLiteral("Play (from where it is; from the start once stopped)"));
    m_pause->setToolTip(QStringLiteral("Pause"));
    m_rewind->setToolTip(QStringLiteral("Rewind: back to the start (its values at once)"));
    m_stop->setToolTip(QStringLiteral("Stop: back to the start, the values stay where they are"));
    m_play->setStyleSheet("QPushButton:enabled { background:#2f6b3a; color:white; }");
    if (!side)
        for (QPushButton *b : {m_pause, m_stop, m_rewind}) b->setFixedWidth(34);
    m_duration = numberBox(0.05, 36000, 2, 0.1, QStringLiteral(" s"));
    m_duration->setKeyboardTracking(false); // typing 12 over 4 does not first squash the keys into 1 s
    m_duration->setToolTip(QStringLiteral("Duration of one pass (the time of the keys; a wave has its own period)"));
    m_loop = new QComboBox;
    m_loop->addItem(QStringLiteral("Once"));
    m_loop->addItem(QStringLiteral("Loop"));
    m_loop->addItem(QStringLiteral("Ping-pong"));
    m_loop->setToolTip(QStringLiteral("Once: one pass, then it stops · Loop: again from the start · Ping-pong: back and forth"));
    m_repeat = new IntBox;
    m_repeat->setRange(0, 100000);
    m_repeat->setSpecialValueText(QStringLiteral("∞"));
    m_repeat->setPrefix(QStringLiteral("× "));
    m_repeat->setToolTip(QStringLiteral("Passes (∞: until it is stopped)"));
    m_speed = numberBox(0, 10, 2, 0.1);
    m_speed->setToolTip(QStringLiteral("Playback speed (1 = normal, 0 = frozen where it is)"));
    m_fit = new QPushButton(QStringLiteral("Fit"));
    m_fit->setToolTip(QStringLiteral("Zoom on the keys: time from the first to the last, each lane from its lowest value to its highest"));
    m_all = new QPushButton(QStringLiteral("All"));
    m_all->setToolTip(QStringLiteral("The whole duration, the whole range of each number"));
    auto gray = [](const QString &t) {
        auto *l = new QLabel(t);
        l->setStyleSheet("color:#9a9aa0;");
        return l;
    };
    // The names of the duration and the speed: a click puts them back (4 s, 1×)
    auto durationLabel = [this](bool dim) {
        auto *l = new ResetLabel(QStringLiteral("Duration"), [this] { m_duration->setValue(Animation().duration); });
        if (dim) l->setStyleSheet("color:#9a9aa0;");
        return l;
    };
    auto speedLabel = [this](bool dim) {
        auto *l = new ResetLabel(QStringLiteral("Speed"), [this] { m_speed->setValue(Animation().speed); });
        if (dim) l->setStyleSheet("color:#9a9aa0;");
        return l;
    };
    m_transport = new pxs::FlowLayout(nullptr, 6); // wraps in a narrow pane: its width is the widest item, not the sum
    for (QWidget *w : std::initializer_list<QWidget *>{m_play, m_pause, m_stop, m_rewind}) m_transport->addWidget(w);
    controlsLayout->addLayout(m_transport);
    if (side) {
        // The zoom: time (all the lanes) and values (each lane its own; the slider sets them all)
        m_zoomX = new QSlider(Qt::Horizontal);
        m_zoomY = new QSlider(Qt::Horizontal);
        for (QSlider *z : {m_zoomX, m_zoomY}) {
            z->setRange(0, 100);
            z->setMaximumWidth(110);
        }
        m_zoomX->setToolTip(QStringLiteral("Horizontal zoom: the time shown (⌘/Ctrl+wheel over a lane or the ruler)"));
        m_zoomY->setToolTip(QStringLiteral("Vertical zoom: the values shown in every lane (Alt+wheel over a lane: that lane only)"));
        // One line with the transport: the timing, the loop, the zoom (time, values), fit and all
        m_transport->addWidget(durationLabel(false));
        m_transport->addWidget(m_duration);
        m_transport->addWidget(speedLabel(false));
        m_transport->addWidget(m_speed);
        m_transport->addWidget(m_loop);
        m_transport->addWidget(m_repeat);
        m_transport->addWidget(gray(QStringLiteral("Time")));
        m_transport->addWidget(m_zoomX);
        m_transport->addWidget(gray(QStringLiteral("Values")));
        m_transport->addWidget(m_zoomY);
        m_transport->addWidget(m_fit);
        m_transport->addWidget(m_all);
    } else { // narrow: three short rows
        m_transport->setSpacing(3);
        auto *r2 = new QHBoxLayout;
        r2->addWidget(durationLabel(true));
        r2->addWidget(m_duration, 1);
        r2->addWidget(speedLabel(true));
        r2->addWidget(m_speed, 1);
        controlsLayout->addLayout(r2);
        auto *r3 = new QHBoxLayout;
        r3->addWidget(m_loop, 1);
        r3->addWidget(m_repeat);
        r3->addSpacing(6);
        for (QPushButton *b : {m_fit, m_all}) {
            b->setFixedWidth(40);
            r3->addWidget(b);
        }
        controlsLayout->addLayout(r3);
    }

    if (side) {
        m_overlay = new QCheckBox(QStringLiteral("Overlay tracks"));
        m_overlay->setObjectName(QStringLiteral("overlayTracks"));
        m_editTrack = new QComboBox;
        m_editTrack->setObjectName(QStringLiteral("overlayEditTrack"));
        m_editTrack->setAccessibleName(QStringLiteral("Track to edit"));
        m_pickCurve = new QCheckBox(QStringLiteral("Click curve to select"));
        m_pickCurve->setObjectName(QStringLiteral("overlayClickSelect"));
        m_pickCurve->setChecked(true);
        m_editTrack->hide();
        m_pickCurve->hide();
        auto *pick = new QHBoxLayout;
        pick->addWidget(m_pickCurve);
        pick->addStretch(1);
        controlsLayout->addLayout(pick);
        connect(m_overlay, &QCheckBox::toggled, this, &AnimEditor::updateOverlay);
        connect(m_pickCurve, &QCheckBox::toggled, this, &AnimEditor::updateOverlay);
        connect(m_editTrack, &QComboBox::currentIndexChanged, this, &AnimEditor::updateOverlay);
    }

    // Playback is separate from view scrolling. Text never contributes a changing
    // width to the layout, even when minutes or loop counts gain more digits.
    auto *playback = new QWidget;
    playback->setObjectName(QStringLiteral("animationPlayback"));
    auto *playbackLayout = new QVBoxLayout(playback);
    playbackLayout->setContentsMargins(6, 3, 6, 3);
    playbackLayout->setSpacing(1);
    m_position = new QSlider(Qt::Horizontal);
    m_position->setObjectName(QStringLiteral("animationPosition"));
    m_position->setAccessibleName(QStringLiteral("Playback position"));
    m_position->setToolTip(QStringLiteral("Playback position — drag to seek within the current pass"));
    m_position->setRange(0, kPlaybackSteps);
    m_position->setStyleSheet(QStringLiteral(
        "QSlider::groove:horizontal { height:6px; border:1px solid #6a6a77; border-radius:3px; background:#202027; }"
        "QSlider::sub-page:horizontal { background:#4cd964; border-radius:3px; }"
        "QSlider::handle:horizontal { width:12px; margin:-5px 0; background:#e6e6ed; border:1px solid #9a9aa7; border-radius:3px; }"));
    auto *scrub = new QHBoxLayout;
    scrub->setSpacing(4);
    auto *previousKey = new QPushButton(QStringLiteral("‹"));
    auto *nextKey = new QPushButton(QStringLiteral("›"));
    auto *goToTime = new QPushButton(QStringLiteral("Go to…"));
    previousKey->setAccessibleName(QStringLiteral("Previous keyframe"));
    nextKey->setAccessibleName(QStringLiteral("Next keyframe"));
    for (auto *button : {previousKey, nextKey}) {
        button->setToolTip(button->accessibleName());
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
    goToTime->setToolTip(QStringLiteral("Seek to a precise time within this pass"));
    scrub->addWidget(previousKey);
    scrub->addWidget(m_position, 1);
    scrub->addWidget(nextKey);
    scrub->addWidget(goToTime);
    playbackLayout->addLayout(scrub);
    auto *readouts = new QHBoxLayout;
    readouts->setSpacing(6);
    m_time = new QLabel(QStringLiteral("00:00.00"));
    m_totalTime = new QLabel(QStringLiteral("00:04.00"));
    m_playbackState = new QLabel(QStringLiteral("Stopped"));
    m_time->setObjectName(QStringLiteral("animationElapsed"));
    m_totalTime->setObjectName(QStringLiteral("animationDuration"));
    m_playbackState->setObjectName(QStringLiteral("animationPlaybackState"));
    m_time->setAccessibleName(QStringLiteral("Elapsed time"));
    m_totalTime->setAccessibleName(QStringLiteral("Total duration"));
    m_playbackState->setAccessibleName(QStringLiteral("Playback state and pass"));
    const QFont counterFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (auto *label : {m_time, m_playbackState, m_totalTime}) {
        label->setFont(counterFont);
        label->setTextFormat(Qt::PlainText);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        label->setFixedHeight(label->fontMetrics().height() + 4);
        readouts->addWidget(label, label == m_playbackState ? 4 : 3);
    }
    m_time->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_playbackState->setAlignment(Qt::AlignCenter);
    m_totalTime->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_totalTime->setStyleSheet(QStringLiteral("color:#b9b9c5;"));
    playbackLayout->addLayout(readouts);
    controlsLayout->addWidget(playback);

    const int bar = scrollTracks ? style()->pixelMetric(QStyle::PM_ScrollBarExtent) : 0; // the lanes' scroll bar
    auto *rulerRow = new QHBoxLayout;
    rulerRow->setSpacing(0);
    rulerRow->addSpacing(headerWidth());
    m_ruler = new TimeRuler;
    rulerRow->addWidget(m_ruler, 1);
    rulerRow->addSpacing(bar);
    v->addLayout(rulerRow);
    auto *scrollRow = new QHBoxLayout;
    scrollRow->setSpacing(0);
    scrollRow->addSpacing(headerWidth());
    m_scrollX = new QScrollBar(Qt::Horizontal);
    m_scrollX->setToolTip(QStringLiteral("The time shown (Shift+wheel over a lane, or a middle drag)"));
    scrollRow->addWidget(m_scrollX, 1);
    scrollRow->addSpacing(bar);
    v->addLayout(scrollRow);
    if (scrollTracks) {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *host = new QWidget;
        m_tracks = new QVBoxLayout(host);
        m_tracks->setContentsMargins(0, 0, 0, 0);
        m_tracks->setSpacing(1);
        m_tracks->addStretch();
        scroll->setWidget(host);
        v->addWidget(scroll, 1);
    } else {
        m_tracks = new QVBoxLayout;
        m_tracks->setContentsMargins(0, 0, 0, 0);
        m_tracks->setSpacing(1);
        m_tracks->addStretch(); // the spare height goes here, never to the rows
        v->addLayout(m_tracks, 1);
    }

    // Transport
    connect(m_play, &QPushButton::clicked, this, [this] { control(AnimAction::Play); });
    connect(m_pause, &QPushButton::clicked, this, [this] { control(AnimAction::Pause); });
    connect(m_stop, &QPushButton::clicked, this, [this] { control(AnimAction::Stop); });
    connect(m_rewind, &QPushButton::clicked, this, [this] { control(AnimAction::Rewind); });
    const auto seek = [this](const Animation &a, double position) {
        control(AnimAction::Seek, playbackClockAt(a, std::clamp(position, 0.0, a.duration)));
        poll();
    };
    connect(m_position, &QSlider::valueChanged, this, [this, seek](int value) {
        Animation a;
        if (fetch(&a)) seek(a, a.duration * value / kPlaybackSteps);
    });
    connect(m_ruler, &TimeRuler::seekRequested, this, [this, seek](double position) {
        Animation a;
        if (fetch(&a)) seek(a, position);
    });
    const auto adjacentKey = [this, seek](bool forward) {
        Animation a;
        if (!fetch(&a)) return;
        const double position = a.position();
        double best = std::numeric_limits<double>::infinity();
        double target = position;
        const auto consider = [&](const auto &keys) {
            for (const auto &key : keys) {
                const double distance = forward ? key.t - position : position - key.t;
                if (distance > 1e-6 && distance < best) {
                    best = distance;
                    target = key.t;
                }
            }
        };
        for (const auto &track : a.tracks) {
            if (!track.enabled || track.oscillator) continue;
            if (track.isPoint()) {
                for (const auto &axis : track.axes)
                    if (axis.enabled) consider(axis.keys);
            } else {
                consider(track.keys);
            }
        }
        if (std::isfinite(best)) seek(a, target);
    };
    connect(previousKey, &QPushButton::clicked, this, [adjacentKey] { adjacentKey(false); });
    connect(nextKey, &QPushButton::clicked, this, [adjacentKey] { adjacentKey(true); });
    connect(goToTime, &QPushButton::clicked, this, [this, seek] {
        Animation a;
        if (!fetch(&a)) return;
        bool accepted = false;
        const double position = QInputDialog::getDouble(this, QStringLiteral("Go to Time"), QStringLiteral("Time (s)"),
                                                         a.position(), 0, a.duration, 3, &accepted);
        const auto id = a.id;
        if (accepted && fetch(&a) && a.id == id) seek(a, position);
    });
    connect(m_duration, &QDoubleSpinBox::valueChanged, this, [this](double d) {
        if (m_filling) return;
        const bool whole = m_t0 <= 1e-9 && m_t1 >= m_edit.duration - 1e-9; // the whole stays shown
        m_edit.duration = d;
        for (AnimTrack &t : m_edit.tracks) {
            for (auto &axis : t.axes) for (auto &key : axis.keys) key.t = std::min(key.t, d);
            for (AnimKey &k : t.keys) k.t = std::min(k.t, d); // nothing beyond the end
        }
        if (whole) m_t0 = 0, m_t1 = d;
        commit(QStringLiteral("Animation Duration"), QStringLiteral("duration"));
        m_ruler->setDuration(d);
        rebuildRows();
        applyView();
    });
    connect(m_speed, &QDoubleSpinBox::valueChanged, this, [this](double s) {
        if (m_filling) return;
        m_edit.speed = s;
        commit(QStringLiteral("Animation Speed"), QStringLiteral("speed"));
    });
    connect(m_fit, &QPushButton::clicked, this, &AnimEditor::fitView);
    connect(m_all, &QPushButton::clicked, this, &AnimEditor::resetView);
    if (m_zoomX) {
        connect(m_zoomX, &QSlider::valueChanged, this, [this](int z) { setTimeZoom(std::pow(200.0, z / 100.0)); });
        connect(m_zoomY, &QSlider::valueChanged, this, [this](int z) {
            for (size_t k = 0; k < m_edit.tracks.size(); ++k) laneView(int(k)).zoom = std::pow(200.0, z / 100.0);
            applyView();
        });
    }
    connect(m_scrollX, &QScrollBar::valueChanged, this, [this](int x) {
        if (m_filling) return;
        const double span = m_t1 - m_t0;
        m_t0 = x / 1000.0;
        m_t1 = m_t0 + span;
        applyView();
    });
    connect(m_ruler, &TimeRuler::zoomTime, this, &AnimEditor::zoomTime);
    connect(m_ruler, &TimeRuler::panTime, this, &AnimEditor::panTime);
    connect(m_loop, qOverload<int>(&QComboBox::activated), this, [this](int k) {
        m_edit.loop = AnimLoop(k);
        m_repeat->setEnabled(k != 0);
        commit(QStringLiteral("Animation Loop"));
    });
    connect(m_repeat, &QSpinBox::valueChanged, this, [this](int n) {
        if (m_filling) return;
        m_edit.repeat = n;
        commit(QStringLiteral("Animation Repeat"), QStringLiteral("repeat"));
    });
    auto *timer = new QTimer(this);
    timer->setInterval(33);
    connect(timer, &QTimer::timeout, this, &AnimEditor::poll);
    timer->start();
}

const std::vector<ParamInfo> &AnimEditor::paramsOf(quint64 layer)
{
    auto it = m_params.find(layer);
    if (it == m_params.end()) it = m_params.emplace(layer, m_host->animatableParams(layer)).first;
    return it->second;
}

std::pair<double, double> AnimEditor::rangeOf(const AnimTrack &t)
{
    if (t.oscillator) {
        const auto amplitude = std::max(std::abs(t.amplitude), 1e-6);
        return {t.center - amplitude, t.center + amplitude};
    }
    if (t.unitCurve) return {0.0, 1.0};
    for (const ParamInfo &p : paramsOf(t.layer))
        if (p.path == t.param) return {p.min, p.max};
    if (const auto range = m_host->externalAnimationRange(t.layer, t.param)) return *range;
    return {0.0, 1.0};
}

void AnimEditor::setEditorEnabled(bool on) { m_body->setEnabled(on); }

void AnimEditor::forgetView() { m_freshView = true; }

void AnimEditor::deleteTrack(int index)
{
    if (index < 0 || index >= int(m_edit.tracks.size())) return;
    m_edit.tracks.erase(m_edit.tracks.begin() + index);
    if (index < int(m_laneViews.size())) m_laneViews.erase(m_laneViews.begin() + index);
    m_selectedTrack = std::clamp(m_selectedTrack, 0, std::max(0, int(m_edit.tracks.size()) - 1));
    commit(QStringLiteral("Delete Track"));
    rebuildRows();
    applyView();
}

void AnimEditor::reload()
{
    Animation a;
    const bool has = fetch(&a);
    m_params.clear();
    // The same as edited (an edit made here, come back, or another number of the same layer): nothing to rebuild
    if (has && m_has && !m_freshView && sameAnimation(a, m_edit) && m_rows.size() == a.tracks.size()) {
        m_edit = a;
        loaded();
        poll();
        return;
    }
    m_has = has;
    m_edit = has ? a : Animation();
    setEditorEnabled(has);
    m_filling = true;
    m_duration->setValue(m_edit.duration);
    m_speed->setValue(m_edit.speed);
    m_loop->setCurrentIndex(int(m_edit.loop));
    m_repeat->setValue(m_edit.repeat);
    m_repeat->setEnabled(m_edit.loop != AnimLoop::Once);
    m_filling = false;
    m_ruler->setDuration(m_edit.duration);
    if (m_freshView) { // another animation: seen whole
        m_freshView = false;
        m_t0 = 0;
        m_t1 = std::max(0.05, m_edit.duration);
        m_laneViews.clear();
        if (m_zoomX) {
            const QSignalBlocker bx(m_zoomX), by(m_zoomY);
            m_zoomX->setValue(0);
            m_zoomY->setValue(0);
        }
    }
    m_laneViews.resize(m_edit.tracks.size());
    rebuildRows();
    applyView();
    loaded();
    poll();
}

namespace {
bool canOverlay(const AnimTrack &track)
{
    return !track.color && !track.event && !track.isPoint();
}
}

AnimEditor::~AnimEditor()
{
    qApp->removeEventFilter(this);
}

// A track is chosen: its filters are shown in the panel, the others' are taken away
void AnimEditor::selectTrack(int index)
{
    if (index < 0 || index >= int(m_edit.tracks.size()) || index == m_selectedTrack) return;
    m_selectedTrack = index;
    const QSignalBlocker block(m_trackPick);
    const int at = m_trackPick->findData(index);
    if (at >= 0) m_trackPick->setCurrentIndex(at);
    for (TrackRow *r : m_rows) r->rebuildFilters();
}

// A press in a track's row selects that track (after the press is over: the editor of the row is put elsewhere)
bool AnimEditor::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonPress && watched->isWidgetType()) {
        for (QObject *p = watched; p; p = p->parent()) {
            if (TrackRow *row = dynamic_cast<TrackRow *>(p)) {
                if (row->m_ed == this && row->m_i != m_selectedTrack) {
                    const int index = row->m_i;
                    QTimer::singleShot(0, this, [this, index] { selectTrack(index); });
                }
                break;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void AnimEditor::rebuildRows()
{
    const int previous = m_editTrack && m_editTrack->currentIndex() >= 0 ? m_editTrack->currentData().toInt() : -1;
    for (TrackRow *r : m_rows) {
        r->hide();
        r->deleteLater();
    }
    m_rows.clear();
    while (QLayoutItem *item = m_filterHost->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    if (m_selectedTrack >= int(m_edit.tracks.size())) m_selectedTrack = 0;
    {
        const QSignalBlocker block(m_trackPick);
        m_trackPick->clear();
        for (int k = 0; k < int(m_edit.tracks.size()); ++k) m_trackPick->addItem(trackLabel(m_edit.tracks[k]), k);
        const int at = m_trackPick->findData(m_selectedTrack);
        if (at >= 0) m_trackPick->setCurrentIndex(at);
    }
    if (m_editTrack) {
        const QSignalBlocker block(m_editTrack);
        m_editTrack->clear();
        for (int k = 0; k < int(m_edit.tracks.size()); ++k)
            if (canOverlay(m_edit.tracks[k]))
                m_editTrack->addItem(trackLabel(m_edit.tracks[k]), k);
        const int selection = m_editTrack->findData(previous);
        if (selection >= 0) m_editTrack->setCurrentIndex(selection);
        m_overlay->setEnabled(m_editTrack->count() > 1); // there is a track to overlay: the box is shown either way
    }
    for (int k = 0; k < int(m_edit.tracks.size()); ++k) {
        TrackRow *r = makeRow(k);
        r->build();
        if (m_editTrack)
            connect(r->m_lane, &CurveLane::overlaySelected, this, [this](int index) {
                const int item = m_editTrack->findData(index);
                if (item >= 0) m_editTrack->setCurrentIndex(item);
            });
        // A row keeps the height its lanes give it: no stretch, so the number of tracks does not resize them
        m_tracks->insertWidget(m_tracks->count() - 1, r, 0); // before the stretch at the end
        m_rows.push_back(r);
    }
    updateOverlay();
}

void AnimEditor::addOverlayControls()
{
    if (!m_overlay || m_overlayAdded) return; // not built (narrow layout), or added already
    m_overlayAdded = true;
    m_transport->addWidget(m_overlay);
    m_transport->addWidget(m_editTrack);
}

void AnimEditor::updateOverlay()
{
    if (!m_editTrack) return;
    const bool active = m_overlay->isChecked() && m_editTrack->count() > 1 && m_editTrack->currentIndex() >= 0;
    m_editTrack->setVisible(active);
    m_pickCurve->setVisible(active);
    m_overlayIndex = active ? m_editTrack->currentData().toInt() : -1;
    m_overlayRange.reset();
    std::vector<CurveLane::Overlay> overlays;
    const auto color = [](int index) { return QColor::fromHsv((335 + index * 79) % 360, 150, 225, 200); };
    const QSignalBlocker block(m_editTrack);
    for (int i = 0; i < m_editTrack->count(); ++i) {
        const int index = m_editTrack->itemData(i).toInt();
        if (index >= int(m_rows.size()) || index >= int(m_edit.tracks.size())) continue;
        const auto &track = m_edit.tracks[index];
        m_editTrack->setItemText(i, trackLabel(track));
        m_editTrack->setItemData(i, index == m_overlayIndex ? QVariant{} : QVariant(color(index)), Qt::ForegroundRole);
        if (!active) continue;
        const auto [lo, hi] = m_rows[index]->fullRange();
        if (!m_overlayRange) m_overlayRange = std::pair{lo, hi};
        else {
            m_overlayRange->first = std::min(m_overlayRange->first, lo);
            m_overlayRange->second = std::max(m_overlayRange->second, hi);
        }
        if (index == m_overlayIndex) continue;
        auto shown = track;
        if (!shown.keys.empty() && shown.keys.front().isCurrentValue && !std::isfinite(shown.captured))
            shown.captured = m_rows[index]->currentValue();
        overlays.push_back({index, std::move(shown), color(index)});
    }
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (i >= int(m_edit.tracks.size())) break;
        auto *row = m_rows[i];
        row->setVisible(!active || i == m_overlayIndex || !canOverlay(m_edit.tracks[i]));
        if (i == m_overlayIndex) row->m_lane->setOverlays(std::move(overlays), m_pickCurve->isChecked());
        else row->m_lane->setOverlays({}, false);
        if (row->isVisibleTo(this)) row->applyView();
    }
}

void AnimEditor::commit(const QString &text, const QString &mergeKey)
{
    Animation before;
    if (!fetch(&before)) return;
    // Not reloaded from the engine meanwhile: the rows (and a key being dragged) stay
    m_committing = true;
    store(before, m_edit, text, mergeKey);
    m_committing = false;
    if (m_overlay && m_overlay->isChecked() && m_rows.size() == m_edit.tracks.size()) updateOverlay();
    emit edited();
}

void AnimEditor::poll()
{
    if (!isVisible()) return;
    syncDrivenValues();
    AnimationPlayback a;
    if (!fetchPlayback(&a)) return;
    const bool shown = a.state != AnimState::Stopped;
    const double pos = a.position;
    m_ruler->setPlayhead(pos, shown);
    for (size_t k = 0; k < m_rows.size(); ++k) {
        m_rows[k]->setPlayhead(pos, a.played, a.backwards, shown);
        m_rows[k]->setLive(k < a.captured.size() ? a.captured[k] : std::numeric_limits<double>::quiet_NaN(),
                          k < a.capturedRgb.size() ? a.capturedRgb[k] : AnimTrack().capturedRgb,
                          k < a.capturedXy.size() ? a.capturedXy[k] : std::array<double, 2>{NAN, NAN}, shown);
    }
    const double d = std::max(0.05, a.duration);
    if (!m_position->isSliderDown()) {
        const QSignalBlocker block(m_position);
        m_position->setValue(int(std::lround(std::clamp(pos / d, 0.0, 1.0) * kPlaybackSteps)));
    }
    m_position->setSingleStep(std::max(1, int(std::lround(kPlaybackSteps / (d * 60)))));
    m_position->setPageStep(std::max(m_position->singleStep(), kPlaybackSteps / 100));
    const QString state = a.state == AnimState::Playing ? QStringLiteral("Playing")
                        : a.state == AnimState::Paused ? QStringLiteral("Paused") : QStringLiteral("Stopped");
    const QString stateText = state + (shown && a.loop != AnimLoop::Once ? QStringLiteral(" · Pass %1").arg(a.pass) : QString());
    m_time->setText(playbackTime(pos));
    m_totalTime->setText(playbackTime(d));
    m_playbackState->setText(stateText);
    const QColor stateColor = a.state == AnimState::Playing ? kPlayhead
                            : a.state == AnimState::Paused ? QColor("#efc374") : QColor("#b9b9c5");
    const QString stateStyle = QStringLiteral("color:%1;").arg(stateColor.name());
    if (m_playbackState->styleSheet() != stateStyle) m_playbackState->setStyleSheet(stateStyle);
    const QString description = QStringLiteral("%1 / %2 · %3").arg(m_time->text(), m_totalTime->text(), stateText);
    m_position->setAccessibleDescription(description);
    for (auto *label : {m_time, m_totalTime, m_playbackState}) label->setToolTip(description);
    m_play->setEnabled(a.state != AnimState::Playing);
    m_pause->setEnabled(a.state == AnimState::Playing);
}

// ---------------------------------------------------------------------------
// Zoom

void AnimEditor::applyView()
{
    const double d = std::max(0.05, m_edit.duration);
    const double span = std::clamp(m_t1 - m_t0, std::min(0.02, d), d);
    m_t0 = std::clamp(m_t0, 0.0, d - span);
    m_t1 = m_t0 + span;
    m_ruler->setView(m_t0, m_t1);
    {
        m_filling = true;
        m_scrollX->setRange(0, int(std::lround((d - span) * 1000)));
        m_scrollX->setPageStep(std::max(1, int(std::lround(span * 1000))));
        m_scrollX->setSingleStep(std::max(1, int(std::lround(span * 100))));
        m_scrollX->setValue(int(std::lround(m_t0 * 1000)));
        m_scrollX->setEnabled(span < d - 1e-9);
        m_scrollX->setVisible(m_layout != Layout::Side && span < d - 1e-9); // the timeline pans with the ruler or lanes
        m_filling = false;
        if (m_zoomX) {
            const QSignalBlocker b(m_zoomX);
            m_zoomX->setValue(int(std::lround(std::log(d / span) / std::log(200.0) * 100)));
        }
    }
    for (TrackRow *r : m_rows) r->applyView();
}

void AnimEditor::zoomTime(double factor, double anchor)
{
    if (factor <= 0) return;
    const double span = (m_t1 - m_t0) / factor;
    m_t0 = anchor - (anchor - m_t0) / factor;
    m_t1 = m_t0 + span;
    applyView();
}

void AnimEditor::panTime(double seconds)
{
    m_t0 += seconds;
    m_t1 += seconds;
    applyView();
}

void AnimEditor::setTimeZoom(double factor)
{
    const double c = (m_t0 + m_t1) / 2, span = std::max(0.05, m_edit.duration) / std::max(1.0, factor);
    m_t0 = c - span / 2;
    m_t1 = c + span / 2;
    applyView();
}

AnimEditor::LaneView &AnimEditor::laneView(int track)
{
    if (track >= int(m_laneViews.size())) m_laneViews.resize(size_t(track) + 1);
    return m_laneViews[size_t(std::max(0, track))];
}

void AnimEditor::viewOfLane(int track, double lo, double hi, double *vlo, double *vhi)
{
    LaneView &lv = laneView(track);
    const double span = (hi - lo) / std::max(1.0, lv.zoom);
    double c = std::isnan(lv.center) ? (lo + hi) / 2 : lv.center;
    c = std::clamp(c, lo + span / 2, hi - span / 2);
    *vlo = c - span / 2;
    *vhi = c + span / 2;
}

void AnimEditor::fitView()
{
    // Time: from the first key to the last (waves: the whole)
    const double d = std::max(0.05, m_edit.duration);
    double a = d, b = 0;
    bool whole = false;
    for (const AnimTrack &t : m_edit.tracks) {
        for (const auto &axis : t.axes) {
            if (axis.oscillator) whole = true;
            else if (!axis.keys.empty()) a = std::min(a, axis.keys.front().t), b = std::max(b, axis.keys.back().t);
        }
        if (t.oscillator) whole = true;
        else if (!t.keys.empty()) a = std::min(a, t.keys.front().t), b = std::max(b, t.keys.back().t);
    }
    if (whole || b - a < 1e-6) a = 0, b = d;
    const double pad = std::max(0.02 * d, (b - a) * 0.05);
    m_t0 = a - pad;
    m_t1 = b + pad;
    // Values: each lane from its lowest key to its highest (a wave: its swing)
    for (size_t k = 0; k < m_edit.tracks.size() && k < m_rows.size(); ++k) {
        const AnimTrack &t = m_edit.tracks[k];
        double lo = std::numeric_limits<double>::infinity(), hi = -lo;
        if (t.oscillator) {
            lo = t.center - std::abs(t.amplitude);
            hi = t.center + std::abs(t.amplitude);
        } else {
            for (size_t i = 0; i < t.keys.size(); ++i) {
                if (i == 0 && t.keys[0].isCurrentValue) continue;
                lo = std::min(lo, t.keys[i].v);
                hi = std::max(hi, t.keys[i].v);
            }
        }
        LaneView &lv = laneView(int(k));
        const auto [flo, fhi] = m_rows[k]->fullRange();
        if (!std::isfinite(lo) || !std::isfinite(hi)) {
            lv = LaneView();
            continue;
        }
        double span = (hi - lo) * 1.15;
        if (span < (fhi - flo) * 1e-3) span = (fhi - flo) * 0.1; // one value: around it
        lv.zoom = std::clamp((fhi - flo) / span, 1.0, 1e6);
        lv.center = (lo + hi) / 2;
    }
    if (m_zoomY) {
        const QSignalBlocker b(m_zoomY);
        m_zoomY->setValue(0);
    }
    applyView();
}

void AnimEditor::resetView()
{
    m_t0 = 0;
    m_t1 = std::max(0.05, m_edit.duration);
    for (LaneView &lv : m_laneViews) lv = LaneView();
    if (m_zoomY) {
        const QSignalBlocker b(m_zoomY);
        m_zoomY->setValue(0);
    }
    applyView();
}

} // namespace pxs::timelineview
