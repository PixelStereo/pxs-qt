#include <pxs/UiPainter.h>

#include <pxs/Theme.h>

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QStringList>

#include <algorithm>
#include <numbers>

namespace pxs::coreui {
namespace {

QRectF toRect(const ui::Rect &r) { return {r.x, r.y, r.w, r.h}; }
QPointF toPoint(const ui::Point &p) { return {p.x, p.y}; }
double degrees(double radians) { return radians * 180. / std::numbers::pi; }

QBrush brushOf(const ui::Paint &paint)
{
    if (paint.kind == ui::Paint::Kind::Solid) return toQColor(paint.from);
    const auto stops = [&paint](QGradient &g) {
        g.setColorAt(0, toQColor(paint.from));
        for (const auto &[at, colour] : paint.stops) g.setColorAt(std::clamp(at, 0., 1.), toQColor(colour));
        g.setColorAt(1, toQColor(paint.to));
        return QBrush(g);
    };
    if (paint.kind == ui::Paint::Kind::Linear) {
        QLinearGradient g(toPoint(paint.a), toPoint(paint.b));
        return stops(g);
    }
    QRadialGradient g(toPoint(paint.a), paint.radius);
    return stops(g);
}

QPainterPath rounded(const ui::Rect &r, double radius)
{
    QPainterPath path;
    const double k = std::max(0., std::min({radius, r.w / 2, r.h / 2}));
    path.addRoundedRect(toRect(r), k, k);
    return path;
}

// The text's own lines, then wrapped at spaces while there is room for more
void drawText(QPainter &painter, const ui::Command &c)
{
    if (c.rect.w <= 0) return;
    QFont font = painter.font();
    font.setPixelSize(std::max(1, qRound(c.size)));
    font.setWeight(c.weight == ui::Weight::Bold ? QFont::Bold : QFont::Normal);
    QFontMetricsF metrics(font);

    QString rest = QString::fromStdString(c.text);
    QStringList lines;
    while (lines.size() < c.lines) {
        QString line = rest.section(u'\n', 0, 0);
        const bool last = lines.size() + 1 == c.lines;
        while (!last && metrics.horizontalAdvance(line) > c.rect.w && line.contains(u' ')) line.truncate(line.lastIndexOf(u' '));
        lines << line;
        rest.remove(0, std::min<qsizetype>(rest.size(), line.size() + 1));
        if (rest.isEmpty()) break;
    }
    const bool more = !rest.isEmpty() && c.lines > 1;
    if (c.whole) { // a value is never cut: drawn smaller
        while (font.pixelSize() > 1 && metrics.horizontalAdvance(lines.constFirst()) > c.rect.w) {
            font.setPixelSize(font.pixelSize() - 1);
            metrics = QFontMetricsF(font);
        }
    } else {
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const bool cut = more && i + 1 == lines.size();
            lines[i] = metrics.elidedText(cut ? lines[i] + u'\u2026' : lines[i], Qt::ElideRight, c.rect.w);
        }
    }

    painter.setFont(font);
    painter.setPen(QPen(brushOf(c.paint), 0));
    double y = c.rect.y + (c.rect.h - metrics.height() * static_cast<double>(lines.size())) / 2 + metrics.ascent();
    for (const QString &line : std::as_const(lines)) {
        double x = c.rect.x;
        const double wide = metrics.horizontalAdvance(line);
        if (c.align == ui::Align::Center) x += (c.rect.w - wide) / 2;
        if (c.align == ui::Align::Right) x += c.rect.w - wide;
        painter.drawText(QPointF(x, y), line);
        y += metrics.height();
    }
}

} // namespace

QColor toQColor(ui::Color c) { return QColor(c.r, c.g, c.b, c.a); }

ui::Theme themeFrom(const Palette &p)
{
    const auto from = [](const QColor &c) {
        return ui::Color{static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()),
                         static_cast<std::uint8_t>(c.alpha())};
    };
    ui::Theme t = ui::graphite();
    t.window = from(p.window);
    t.base = from(p.base);
    t.button = from(p.button);
    t.light = from(p.light);
    t.midlight = from(p.midlight);
    t.dark = from(p.dark);
    t.shadow = from(p.shadow);
    t.accent = from(p.link);
    t.secondaryAccent = from(p.secondaryAccent);
    t.text = from(p.text);
    t.muted = from(p.muted);
    return t;
}

void paint(QPainter &painter, const ui::DrawList &list)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    int clips = 0;
    for (const ui::Command &c : list.commands()) {
        using Kind = ui::Command::Kind;
        if (c.kind == Kind::ClipPush) {
            painter.save();
            painter.setClipPath(rounded(c.rect, c.radius), Qt::IntersectClip);
            ++clips;
            continue;
        }
        if (c.kind == Kind::ClipPop) {
            if (clips > 0) {
                painter.restore();
                --clips;
            }
            continue;
        }
        if (c.kind == Kind::Text) {
            const QFont font = painter.font();
            drawText(painter, c);
            painter.setFont(font);
            continue;
        }
        const QBrush brush = brushOf(c.paint);
        const QPen pen(brush, c.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        const bool filled = c.kind == Kind::FillRect || c.kind == Kind::FillCircle || (c.kind == Kind::Path && c.width <= 0);
        painter.setPen(filled ? QPen(Qt::NoPen) : pen);
        painter.setBrush(filled ? brush : QBrush(Qt::NoBrush));
        switch (c.kind) {
        case Kind::FillRect:
        case Kind::StrokeRect: painter.drawPath(rounded(c.rect, c.radius)); break;
        case Kind::FillCircle: painter.drawEllipse(toPoint(c.center), c.radius, c.radius); break;
        case Kind::Arc: {
            // ui counts clockwise in radians, Qt counter-clockwise in degrees
            const QRectF box(c.center.x - c.radius, c.center.y - c.radius, 2 * c.radius, 2 * c.radius);
            QPainterPath path;
            path.arcMoveTo(box, -degrees(c.start));
            path.arcTo(box, -degrees(c.start), -degrees(c.sweep));
            painter.drawPath(path);
            break;
        }
        case Kind::Line: painter.drawLine(toPoint(c.from), toPoint(c.to)); break;
        case Kind::Path: {
            if (c.points.empty()) break;
            QPainterPath path(toPoint(c.points.front()));
            for (const ui::Point &p : c.points) path.lineTo(toPoint(p));
            path.setFillRule(Qt::WindingFill); // as cairo fills it
            painter.drawPath(path);
            break;
        }
        default: break;
        }
    }
    while (clips-- > 0) painter.restore();
    painter.restore();
}

} // namespace pxs::coreui
