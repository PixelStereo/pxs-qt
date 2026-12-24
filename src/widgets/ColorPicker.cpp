#include <pxs/Theme.h>
#include <pxs/Popup.h>
#include "ColorPicker.h"
#include "Fields.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QConicalGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStackedLayout>
#include <QToolTip>
#include <QVBoxLayout>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFrame>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QRegularExpression>
#include <QScreen>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace pxs {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr auto kDefaultViewKey = "ui/colorPickerDefaultView";
constexpr int kHeaderHeight = 24;
constexpr int kWheelSize = 84;
constexpr int kLabelWidth = 14;

ColorPickerPreferences &preferences()
{
    static ColorPickerPreferences value;
    return value;
}

bool validView(int value) { return value >= ColorPicker::RGB && value <= ColorPicker::HSL; }

QGradientStops channelGradient(const QColor &a, const QColor &b)
{
    return {{0.0, a}, {1.0, b}};
}

QGradientStops hueGradient()
{
    QGradientStops stops;
    for (int i = 0; i <= 6; ++i)
        stops.append({i / 6.0, QColor::fromHsv(i == 6 ? 0 : i * 60, 255, 255)});
    return stops;
}

QColor withAlpha(QColor c, double alpha)
{
    c.setAlphaF(float(std::clamp(alpha, 0.0, 1.0)));
    return c;
}

// The grey squares that show through a translucent color.
void paintChecker(QPainter &p, const QRectF &rect)
{
    p.save();
    p.setClipRect(rect);
    p.fillRect(rect, QColor(255, 255, 255));
    const double cell = 5;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(200, 200, 200));
    for (double y = rect.top(); y < rect.bottom(); y += cell)
        for (double x = rect.left(); x < rect.right(); x += cell)
            if ((int(std::floor((x - rect.left()) / cell)) + int(std::floor((y - rect.top()) / cell))) % 2)
                p.drawRect(QRectF(x, y, cell, cell));
    p.restore();
}
} // namespace

// The color shown flat, over a checkerboard when it is translucent.
void paintSwatch(QPainter &p, const QRectF &area, const QColor &color, const QColor &edge)
{
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = area.adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath shape;
    shape.addRoundedRect(r, 4, 4);
    p.save();
    p.setClipPath(shape);
    if (color.alpha() < 255) paintChecker(p, r);
    p.fillRect(r, color);
    p.restore();
    p.setPen(QPen(edge, 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(shape);
}

class ColorSwatch final : public QWidget
{
public:
    explicit ColorSwatch(QWidget *parent = nullptr) : QWidget(parent) { setFixedSize(38, kHeaderHeight); }
    void setColor(const QColor &c) { m_color = c; update(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paintSwatch(p, QRectF(rect()), m_color, palette().color(QPalette::Mid));
    }

private:
    QColor m_color = Qt::white;
};

// The five views as one segmented control: same width segments, the chosen one filled.
class ViewBar final : public QWidget
{
public:
    struct Item { ColorPicker::View view; QString text, tip; };

    explicit ViewBar(const std::vector<Item> &items, QWidget *parent = nullptr) : QWidget(parent), m_items(items)
    {
        setFixedHeight(kHeaderHeight);
        setMouseTracking(true);
        setFocusPolicy(Qt::TabFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
    }

    std::function<void(ColorPicker::View)> onPicked;

    void setCurrent(ColorPicker::View view)
    {
        m_current = view;
        update();
    }

    QSize sizeHint() const override { return QSize(int(m_items.size()) * 34, kHeaderHeight); }
    QSize minimumSizeHint() const override { return QSize(int(m_items.size()) * 28, kHeaderHeight); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(palette().color(QPalette::Mid), 1));
        p.setBrush(palette().color(QPalette::Base));
        p.drawRoundedRect(frame, 5, 5);

        for (int i = 0; i < int(m_items.size()); ++i) {
            const QRectF cell = segment(i);
            const bool on = m_items[size_t(i)].view == m_current;
            const bool hover = i == m_hover;
            if (on || hover) {
                p.setPen(Qt::NoPen);
                p.setBrush(on ? palette().color(QPalette::Highlight) : palette().color(QPalette::AlternateBase));
                p.drawRoundedRect(cell, 4, 4);
            }
            const QColor ink = on ? palette().color(QPalette::Text)
                                  : withAlpha(palette().color(QPalette::Text), hover ? 0.95 : 0.62);
            paintItem(p, cell, m_items[size_t(i)], ink);
        }
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(palette().color(QPalette::Link), 1));
            p.drawRoundedRect(frame, 5, 5);
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override { setHover(indexAt(e->position())); }
    void leaveEvent(QEvent *) override { setHover(-1); }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        const int i = indexAt(e->position());
        if (i >= 0 && onPicked) onPicked(m_items[size_t(i)].view);
        e->accept();
    }

    void keyPressEvent(QKeyEvent *e) override
    {
        int step = e->key() == Qt::Key_Right ? 1 : e->key() == Qt::Key_Left ? -1 : 0;
        if (!step) return QWidget::keyPressEvent(e);
        int at = 0;
        for (int i = 0; i < int(m_items.size()); ++i)
            if (m_items[size_t(i)].view == m_current) at = i;
        at = std::clamp(at + step, 0, int(m_items.size()) - 1);
        if (onPicked) onPicked(m_items[size_t(at)].view);
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ToolTip) {
            const auto *help = static_cast<QHelpEvent *>(e);
            const int i = indexAt(help->pos());
            if (i >= 0) QToolTip::showText(help->globalPos(), m_items[size_t(i)].tip, this);
            else QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    QRectF segment(int i) const
    {
        const double w = (width() - 4.0) / double(m_items.size());
        return QRectF(2 + w * i, 2, w, height() - 4);
    }

    int indexAt(const QPointF &pos) const
    {
        for (int i = 0; i < int(m_items.size()); ++i)
            if (segment(i).contains(pos)) return i;
        return -1;
    }

    void setHover(int i)
    {
        if (i == m_hover) return;
        m_hover = i;
        update();
    }

    static void paintItem(QPainter &p, const QRectF &cell, const Item &item, const QColor &ink)
    {
        const QPointF c = cell.center();
        if (item.view == ColorPicker::Wheel) {
            QConicalGradient ring(c, 0);
            for (int i = 0; i <= 6; ++i) ring.setColorAt(i / 6.0, QColor::fromHsv((360 - 60 * i) % 360, 200, 255));
            QPainterPath path;
            path.addEllipse(c, 6.5, 6.5);
            path.addEllipse(c, 3.2, 3.2);
            p.setPen(Qt::NoPen);
            p.setBrush(ring);
            p.drawPath(path);
        } else if (item.view == ColorPicker::Palette) {
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            for (int row = 0; row < 2; ++row)
                for (int col = 0; col < 2; ++col)
                    p.drawRoundedRect(QRectF(c.x() - 5.5 + col * 6, c.y() - 5.5 + row * 6, 5, 5), 1.2, 1.2);
        } else {
            p.setPen(ink);
            p.drawText(cell, Qt::AlignCenter, item.text);
        }
    }

    std::vector<Item> m_items;
    ColorPicker::View m_current = ColorPicker::HSL;
    int m_hover = -1;
};

// Hue ring and saturation/value square, painted in Qt, without platform color dialogs or graphics backends.
class HueWheelWidget final : public QWidget
{
public:
    explicit HueWheelWidget(QWidget *parent = nullptr) : QWidget(parent)
    {
        setFixedSize(kWheelSize, kWheelSize);
        setCursor(Qt::CrossCursor);
    }

    std::function<void(const QColor &)> onEdited;
    int hue() const { return m_hue; }
    double saturation() const { return m_s; }

    // Saturation and value are given, not read back from a color: black and white have none of their own.
    void setHsv(int hue, double saturation, double value, int alpha)
    {
        m_hue = (hue % 360 + 360) % 360;
        m_s = std::clamp(saturation, 0.0, 1.0);
        m_v = std::clamp(value, 0.0, 1.0);
        m_alpha = alpha;
        update();
    }

    QColor color() const { return QColor::fromHsvF(float(m_hue / 360.0), float(m_s), float(m_v), float(m_alpha / 255.0)); }

    // Where a hue is drawn on the ring, for tests and hit-testing alike (clockwise from 3 o'clock).
    QPointF ringPoint(int hue) const
    {
        const double a = hue * kPi / 180.0;
        return center() + QPointF(std::cos(a), std::sin(a)) * ((inner() + outer()) / 2.0);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPointF origin = center();
        const double out = outer(), in = inner();

        // QConicalGradient runs counter-clockwise; the hue grows clockwise on screen.
        QConicalGradient ring(origin, 0);
        for (int i = 0; i <= 6; ++i) ring.setColorAt(i / 6.0, QColor::fromHsv((360 - 60 * i) % 360, 255, 255));
        QPainterPath band;
        band.setFillRule(Qt::OddEvenFill);
        band.addEllipse(origin, out, out);
        band.addEllipse(origin, in, in);
        p.setPen(Qt::NoPen);
        p.setBrush(ring);
        p.drawPath(band);

        const QRectF square = svRect();
        QPainterPath clip;
        clip.addRoundedRect(square, 3, 3);
        p.save();
        p.setClipPath(clip);
        QLinearGradient saturation(square.topLeft(), square.topRight());
        saturation.setColorAt(0, Qt::white);
        saturation.setColorAt(1, QColor::fromHsv(m_hue, 255, 255));
        p.fillRect(square, saturation);
        QLinearGradient brightness(square.topLeft(), square.bottomLeft());
        brightness.setColorAt(0, QColor(0, 0, 0, 0));
        brightness.setColorAt(1, Qt::black);
        p.fillRect(square, brightness);
        p.restore();
        p.setPen(QPen(withAlpha(Qt::black, 0.55), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(square.adjusted(-0.5, -0.5, 0.5, 0.5), 3, 3);

        handle(p, ringPoint(m_hue), QColor::fromHsv(m_hue, 255, 255), (out - in) / 2.0 - 0.5);
        handle(p, QPointF(square.left() + square.width() * m_s, square.top() + square.height() * (1.0 - m_v)),
               color().rgb(), 4.5);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        const QPointF d = event->position() - center();
        const double r = std::hypot(d.x(), d.y());
        m_drag = r >= inner() - 2 && r <= outer() + 3 ? 1 : svRect().adjusted(-2, -2, 2, 2).contains(event->position()) ? 2 : 0;
        if (!m_drag) return;
        updateFromPoint(event->position());
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_drag) {
            updateFromPoint(event->position());
            event->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) m_drag = 0;
    }

private:
    QPointF center() const { return QPointF(width() / 2.0, height() / 2.0); }
    double outer() const { return std::min(width(), height()) / 2.0 - 1.0; }
    double inner() const { return outer() - std::max(8.0, std::min(width(), height()) * 0.115); }
    QRectF svRect() const
    {
        const double side = inner() * std::sqrt(2.0) - 5.0; // inscribed in the ring, with a margin
        return QRectF(center().x() - side / 2.0, center().y() - side / 2.0, side, side);
    }

    static void handle(QPainter &p, const QPointF &at, const QColor &fill, double radius)
    {
        p.setBrush(fill);
        p.setPen(QPen(withAlpha(Qt::black, 0.7), 3.0));
        p.drawEllipse(at, radius, radius);
        p.setPen(QPen(Qt::white, 1.6));
        p.drawEllipse(at, radius, radius);
    }

    void updateFromPoint(QPointF pos)
    {
        if (m_drag == 1) {
            const QPointF d = pos - center();
            double angle = std::atan2(d.y(), d.x()); // y runs down: clockwise on screen, as painted
            if (angle < 0) angle += 2 * kPi;
            m_hue = int(std::lround(angle * 180.0 / kPi)) % 360;
        } else if (m_drag == 2) {
            const QRectF square = svRect();
            m_s = std::clamp((pos.x() - square.left()) / square.width(), 0.0, 1.0);
            m_v = 1.0 - std::clamp((pos.y() - square.top()) / square.height(), 0.0, 1.0);
        }
        update();
        if (onEdited) onEdited(color());
    }

    int m_hue = 0, m_drag = 0, m_alpha = 255;
    double m_s = 0, m_v = 1;
};

// Twenty swatches that fill the width, in rows: neutrals, then the colors.
class PaletteGrid final : public QWidget
{
public:
    static constexpr int kColumns = 5;

    explicit PaletteGrid(QWidget *parent = nullptr) : QWidget(parent)
    {
        const char *hex[] = {
            "#ffffff", "#c0c0c0", "#808080", "#404040", "#000000",
            "#ff0000", "#ff8000", "#ffff00", "#00ff00", "#00ffff",
            "#0000ff", "#8000ff", "#ff00ff", "#ff0080", "#00a080",
            "#4080ff", "#80ff80", "#ffc0cb", "#e0b080", "#804020"};
        for (const char *h : hex) m_colors.push_back(QColor(QString::fromLatin1(h)));
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
    }

    std::function<void(const QColor &)> onPicked;

    void setCurrent(const QColor &c)
    {
        const QColor rgb = QColor(c.red(), c.green(), c.blue());
        if (rgb == m_current) return;
        m_current = rgb;
        update();
    }

    QSize sizeHint() const override { return QSize(200, 96); }
    QSize minimumSizeHint() const override { return QSize(100, 64); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        for (int i = 0; i < int(m_colors.size()); ++i) {
            const QRectF cell = cellRect(i);
            p.setPen(QPen(withAlpha(Qt::black, 0.35), 1));
            p.setBrush(m_colors[size_t(i)]);
            p.drawRoundedRect(cell.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            const bool on = QColor(m_colors[size_t(i)].red(), m_colors[size_t(i)].green(), m_colors[size_t(i)].blue()) == m_current;
            if (on || i == m_hover) {
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(on ? palette().color(QPalette::Link) : withAlpha(Qt::white, 0.7), on ? 2 : 1));
                p.drawRoundedRect(cell.adjusted(1.5, 1.5, -1.5, -1.5), 2.5, 2.5);
            }
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override { setHover(indexAt(e->position())); }
    void leaveEvent(QEvent *) override { setHover(-1); }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        const int i = indexAt(e->position());
        if (i >= 0 && onPicked) onPicked(m_colors[size_t(i)]);
        e->accept();
    }

    bool event(QEvent *e) override
    {
        if (e->type() == QEvent::ToolTip) {
            const auto *help = static_cast<QHelpEvent *>(e);
            const int i = indexAt(help->pos());
            if (i >= 0) QToolTip::showText(help->globalPos(), m_colors[size_t(i)].name().toUpper(), this);
            else QToolTip::hideText();
            return true;
        }
        return QWidget::event(e);
    }

private:
    int rows() const { return (int(m_colors.size()) + kColumns - 1) / kColumns; }

    QRectF cellRect(int i) const
    {
        const double gap = 3;
        const double w = (width() - gap * (kColumns - 1)) / kColumns;
        const double h = (height() - gap * (rows() - 1)) / rows();
        return QRectF((i % kColumns) * (w + gap), (i / kColumns) * (h + gap), w, h);
    }

    int indexAt(const QPointF &pos) const
    {
        for (int i = 0; i < int(m_colors.size()); ++i)
            if (cellRect(i).adjusted(-1.5, -1.5, 1.5, 1.5).contains(pos)) return i;
        return -1;
    }

    void setHover(int i)
    {
        if (i == m_hover) return;
        m_hover = i;
        update();
    }

    std::vector<QColor> m_colors;
    QColor m_current;
    int m_hover = -1;
};

namespace {
SliderField *makeChannelField()
{
    auto *field = new SliderField;
    field->setCompact(true);
    field->setDecimals(0);
    field->setSingleStep(1);
    return field;
}

QLabel *makeChannelLabel()
{
    auto *label = new QLabel;
    label->setFixedWidth(kLabelWidth);
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}
} // namespace

ColorPicker::ColorPicker(bool withAlpha, QWidget *parent) : QWidget(parent), m_withAlpha(withAlpha)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(pxs::tokens::kSpaceS);

    auto *head = new QHBoxLayout;
    head->setSpacing(pxs::tokens::kSpaceS);
    m_swatch = new ColorSwatch;
    head->addWidget(m_swatch);
    m_bar = new ViewBar({
        {RGB, QStringLiteral("RGB"), QStringLiteral("Red, green and blue channels")},
        {HSL, QStringLiteral("HSL"), QStringLiteral("Hue, saturation and lightness")},
        {HSV, QStringLiteral("HSV"), QStringLiteral("Hue, saturation and value")},
        {Wheel, QString(), QStringLiteral("Hue wheel and saturation/value square")},
        {Palette, QString(), QStringLiteral("Color palette")}});
    m_bar->onPicked = [this](View view) { setView(view); };
    head->addWidget(m_bar, 1);
    layout->addLayout(head);

    // The pages share one stack, so the height does not change with the view.
    auto *stack = new QStackedLayout;
    layout->addLayout(stack);

    const int channelCount = m_withAlpha ? 4 : 3;
    m_channelPage = new QWidget;
    auto *channels = new QGridLayout(m_channelPage);
    channels->setContentsMargins(0, 0, 0, 0);
    channels->setHorizontalSpacing(pxs::tokens::kSpaceS);
    channels->setVerticalSpacing(pxs::tokens::kSpaceXs);
    for (int i = 0; i < channelCount; ++i) {
        m_labels[size_t(i)] = makeChannelLabel();
        m_fields[size_t(i)] = makeChannelField();
        channels->addWidget(m_labels[size_t(i)], i, 0, Qt::AlignVCenter);
        channels->addWidget(m_fields[size_t(i)], i, 1, Qt::AlignVCenter);
        channels->setRowStretch(i, 1);
        connect(m_fields[size_t(i)], &SliderField::valueEdited, this, [this, i](double v) {
            if (!m_syncing) editChannel(i, v);
        });
    }
    channels->setColumnStretch(1, 1);
    stack->addWidget(m_channelPage);

    m_wheelPage = new QWidget;
    auto *wheelLayout = new QVBoxLayout(m_wheelPage);
    wheelLayout->setContentsMargins(0, 0, 0, 0);
    wheelLayout->setSpacing(pxs::tokens::kSpaceS);
    m_wheel = new HueWheelWidget;
    m_wheel->onEdited = [this](const QColor &c) {
        m_hue = m_wheel->hue();
        m_hsvSaturation = m_wheel->saturation(); // black does not say it
        editColor(c);
    };
    wheelLayout->addWidget(m_wheel, 0, Qt::AlignHCenter);
    if (m_withAlpha) {
        auto *alphaRow = new QHBoxLayout;
        alphaRow->setSpacing(pxs::tokens::kSpaceS);
        auto *name = makeChannelLabel();
        name->setText(QStringLiteral("A"));
        m_wheelAlpha = makeChannelField();
        alphaRow->addWidget(name);
        alphaRow->addWidget(m_wheelAlpha, 1);
        wheelLayout->addLayout(alphaRow);
        connect(m_wheelAlpha, &SliderField::valueEdited, this,
                [this](double v) { if (!m_syncing) editChannel(3, v); });
    }
    wheelLayout->addStretch(1);
    stack->addWidget(m_wheelPage);

    m_palettePage = new PaletteGrid;
    m_palettePage->onPicked = [this](const QColor &color) {
        QColor c = color;
        c.setAlpha(m_color.alpha());
        editColor(c);
    };
    stack->addWidget(m_palettePage);
    m_stack = stack;

    updateControls();
    applyView(defaultView());
    connect(&preferences(), &ColorPickerPreferences::defaultViewChanged, this, [this] {
        if (!m_hasLocalView) applyView(defaultView());
    });
}

ColorPicker::View ColorPicker::defaultView()
{
    QSettings settings;
    bool ok = false;
    const int value = settings.value(kDefaultViewKey).toInt(&ok);
    if (ok && validView(value)) return View(value);
    return HSL;
}

void ColorPicker::setDefaultView(View view)
{
    if (!validView(int(view))) view = HSL;
    const View before = defaultView();
    QSettings().setValue(kDefaultViewKey, int(view));
    if (before != view) emit preferences().defaultViewChanged();
}

void ColorPicker::setSwatchVisible(bool on) { m_swatch->setVisible(on); }

void ColorPicker::setSettingsKey(const QString &key)
{
    // Its own view, once the user chose one there; else the default one (Settings › Interface)
    m_settingsKey = key.isEmpty() ? QString() : key + QStringLiteral("View"); // beside the key, not under it
    bool ok = false;
    const int value = m_settingsKey.isEmpty() ? -1 : QSettings().value(m_settingsKey).toInt(&ok);
    m_hasLocalView = !m_settingsKey.isEmpty() && ok && validView(value);
    applyView(m_hasLocalView ? View(value) : defaultView());
}

void ColorPicker::setView(View view)
{
    if (!validView(int(view))) return;
    m_hasLocalView = true;
    applyView(view);
    if (!m_settingsKey.isEmpty()) QSettings().setValue(m_settingsKey, int(view));
}

void ColorPicker::setCompact(bool compact)
{
    m_compact = compact;
    auto *channels = static_cast<QGridLayout *>(m_channelPage->layout());
    for (int i = 0; i < (m_withAlpha ? 4 : 3); ++i) channels->setRowStretch(i, compact ? 0 : 1);
    channels->setVerticalSpacing(compact ? 5 : 3); // not stretched, they need the air between them
    applyView(m_view);
}

void ColorPicker::applyView(View view)
{
    m_view = view;
    m_bar->setCurrent(view);
    QWidget *shown = view == Wheel ? m_wheelPage : view == Palette ? m_palettePage : m_channelPage;
    // A stack is as high as its tallest page: compact, the pages not shown have no say
    for (int i = 0; i < m_stack->count(); ++i) {
        QWidget *page = m_stack->widget(i);
        page->setSizePolicy(QSizePolicy::Preferred, m_compact && page != shown ? QSizePolicy::Ignored : QSizePolicy::Preferred);
    }
    m_stack->setCurrentWidget(shown);
    updateGeometry();
    updateControls();
}

QColor ColorPicker::getColor(const QColor &initial, QWidget *parent, const QString &title,
                            const QString &settingsKey, bool withAlpha)
{
    const Popup<QDialog> popup(parent);
    QDialog &dialog = *popup;
    dialog.setWindowTitle(title);
    auto *layout = new QVBoxLayout(&dialog);
    auto *picker = new ColorPicker(withAlpha);
    picker->setSettingsKey(settingsKey);
    picker->setColor(initial);
    layout->addWidget(picker);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(360, dialog.sizeHint().height());
    return dialog.exec() == QDialog::Accepted ? picker->color() : QColor();
}

void ColorPicker::setColor(const QColor &color)
{
    if (!color.isValid()) return;
    QColor c = color.toRgb();
    if (!m_withAlpha) c.setAlpha(255);
    if (c == m_color) return;
    m_color = c;
    m_hslSaturation = c.hslSaturationF();
    m_hsvSaturation = c.hsvSaturationF();
    if (c.hsvSaturation() > 0 && c.hsvHue() >= 0) m_hue = c.hsvHue();
    updateControls();
}

void ColorPicker::editColor(const QColor &color)
{
    if (!color.isValid()) return;
    QColor c = color.toRgb();
    if (!m_withAlpha) c.setAlpha(255);
    // Saturation is undefined in black (and in white for HSL), whatever view led there: keep the one that was chosen
    if (c.lightnessF() > 0 && c.lightnessF() < 1) m_hslSaturation = c.hslSaturationF();
    if (c.valueF() > 0) m_hsvSaturation = c.hsvSaturationF();
    if (m_color == c) { updateControls(); return; }
    m_color = c;
    if (c.hsvSaturation() > 0 && c.hsvHue() >= 0) m_hue = c.hsvHue();
    updateControls();
    emit colorEdited(m_color);
}

// Channel values as shown: RGB 0-255, hue in degrees, saturation, lightness, value and alpha in percent.
void ColorPicker::editChannel(int channel, double value)
{
    QColor c = m_color;
    if (channel == 3) {
        c.setAlphaF(float(std::clamp(value / 100.0, 0.0, 1.0)));
    } else if (m_view == HSL) {
        double saturation = m_hslSaturation, lightness = c.lightnessF();
        if (channel == 0) m_hue = std::clamp(int(std::lround(value)), 0, 359);
        if (channel == 1) m_hslSaturation = saturation = std::clamp(value / 100.0, 0.0, 1.0);
        if (channel == 2) lightness = std::clamp(value / 100.0, 0.0, 1.0);
        c.setHslF(float(m_hue / 360.0), float(saturation), float(lightness), c.alphaF());
    } else if (m_view == HSV) {
        double saturation = m_hsvSaturation, brightness = c.valueF();
        if (channel == 0) m_hue = std::clamp(int(std::lround(value)), 0, 359);
        if (channel == 1) m_hsvSaturation = saturation = std::clamp(value / 100.0, 0.0, 1.0);
        if (channel == 2) brightness = std::clamp(value / 100.0, 0.0, 1.0);
        c.setHsvF(float(m_hue / 360.0), float(saturation), float(brightness), c.alphaF());
    } else {
        int rgb[3] = {c.red(), c.green(), c.blue()};
        rgb[channel] = std::clamp(int(std::lround(value)), 0, 255);
        c.setRgb(rgb[0], rgb[1], rgb[2], c.alpha());
    }
    editColor(c);
}

void ColorPicker::updateControls()
{
    m_syncing = true;
    m_swatch->setColor(m_color);
    m_swatch->setToolTip(m_color.name(m_withAlpha ? QColor::HexArgb : QColor::HexRgb).toUpper());
    const bool hsv = m_view == HSV;
    const bool hsl = m_view == HSL;
    for (int i = 0; i < (m_withAlpha ? 4 : 3); ++i) {
        const bool percent = i == 3 || ((hsv || hsl) && i > 0);
        m_labels[size_t(i)]->setText(QString::fromLatin1(hsl ? "HSLA" : hsv ? "HSVA" : "RGBA").mid(i, 1));
        m_fields[size_t(i)]->setRange(0, i == 3 ? 100 : percent ? 100 : (hsv || hsl) ? 359 : 255);
        m_fields[size_t(i)]->setSuffix(i == 0 && (hsv || hsl) ? QStringLiteral("°") : percent ? QStringLiteral(" %") : QString());
        m_fields[size_t(i)]->setValue(i == 3 ? m_color.alphaF() * 100.0
                                      : hsl  ? (i == 0 ? m_hue : 100.0 * (i == 1 ? m_hslSaturation : m_color.lightnessF()))
                                      : hsv  ? (i == 0 ? m_hue : 100.0 * (i == 1 ? m_hsvSaturation : m_color.valueF()))
                                             : (i == 0   ? m_color.red()
                                                : i == 1 ? m_color.green()
                                                         : m_color.blue()));
    }
    m_wheel->setHsv(m_hue, m_hsvSaturation, m_color.valueF(), m_color.alpha());
    if (m_wheelAlpha) {
        m_wheelAlpha->setRange(0, 100);
        m_wheelAlpha->setSuffix(QStringLiteral(" %"));
        m_wheelAlpha->setValue(m_color.alphaF() * 100.0);
    }
    m_palettePage->setCurrent(m_color);
    updateGradients();
    m_syncing = false;
}

void ColorPicker::updateGradients()
{
    for (int i = 0; i < (m_withAlpha ? 4 : 3); ++i) {
        QGradientStops stops;
        if (i == 3) {
            QColor transparent = m_color, opaque = m_color;
            transparent.setAlpha(0);
            opaque.setAlpha(255);
            stops = channelGradient(transparent, opaque);
        } else if (m_view == HSL) {
            const float h = float(m_hue / 360.0), s = float(m_hslSaturation), l = m_color.lightnessF();
            if (i == 0) stops = hueGradient();
            else if (i == 1) stops = channelGradient(QColor::fromHslF(h, 0, l), QColor::fromHslF(h, 1, l));
            else stops = {{0, Qt::black}, {0.5, QColor::fromHslF(h, s, 0.5)}, {1, Qt::white}};
        } else if (m_view == HSV) {
            const float h = float(m_hue / 360.0), s = float(m_hsvSaturation), v = m_color.valueF();
            if (i == 0) stops = hueGradient();
            else if (i == 1) stops = channelGradient(QColor::fromHsvF(h, 0, v), QColor::fromHsvF(h, 1, v));
            else stops = channelGradient(Qt::black, QColor::fromHsvF(h, s, 1));
        } else {
            QColor lo = m_color, hi = m_color;
            int low[3] = {lo.red(), lo.green(), lo.blue()};
            int high[3] = {hi.red(), hi.green(), hi.blue()};
            low[i] = 0;
            high[i] = 255;
            lo.setRgb(low[0], low[1], low[2]);
            hi.setRgb(high[0], high[1], high[2]);
            stops = channelGradient(lo, hi);
        }
        m_fields[size_t(i)]->setGradient(stops);
    }
    if (m_wheelAlpha) {
        QColor lo = m_color, hi = m_color;
        lo.setAlpha(0);
        hi.setAlpha(255);
        m_wheelAlpha->setGradient(channelGradient(lo, hi));
    }
}

ColorChip::ColorChip(bool withAlpha, QWidget *parent) : QWidget(parent), m_withAlpha(withAlpha)
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedSize(sizeHint());
    setCursor(Qt::PointingHandCursor);
    setToolTip(text());
}

QSize ColorChip::sizeHint() const { return QSize(38, 18); }

void ColorChip::setColor(const QColor &color)
{
    if (!color.isValid()) return;
    QColor c = color.toRgb();
    if (!m_withAlpha) c.setAlpha(255);
    if (c == m_color) return;
    m_color = c;
    setToolTip(text());
    if (m_picker && QApplication::mouseButtons() == Qt::NoButton) m_picker->setColor(c); // not under what is being dragged
    update();
}

QString ColorChip::text() const
{
    QString out = m_color.name(QColor::HexRgb).toUpper();
    if (m_color.alpha() < 255) out += QStringLiteral("%1").arg(m_color.alpha(), 2, 16, QLatin1Char('0')).toUpper();
    return out;
}

QColor ColorChip::parse(const QString &text)
{
    QString hex = text.trimmed();
    if (hex.startsWith(QLatin1Char('#'))) hex.remove(0, 1);
    static const QRegularExpression digits(QStringLiteral("^(?:[0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})$"));
    if (!digits.match(hex).hasMatch()) return {};
    const auto byte = [&](int at) { return hex.mid(at, 2).toInt(nullptr, 16); };
    return QColor(byte(0), byte(2), byte(4), hex.size() == 8 ? byte(6) : 255);
}

void ColorChip::copy() const
{
    auto *mime = new QMimeData;
    mime->setText(text());
    mime->setColorData(m_color);
    QGuiApplication::clipboard()->setMimeData(mime);
}

bool ColorChip::paste()
{
    if (m_readOnly) return false;
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime) return false;
    QColor c = mime->hasColor() ? qvariant_cast<QColor>(mime->colorData()) : QColor();
    if (!c.isValid()) c = parse(mime->text());
    if (!c.isValid()) return false;
    edit(c);
    return true;
}

void ColorChip::edit(const QColor &color)
{
    const QColor before = m_color;
    setColor(color);
    if (m_color != before) emit colorEdited(m_color);
}

void ColorChip::open()
{
    if (m_readOnly) return;
    auto *popup = new QFrame(this, Qt::Popup);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    auto *layout = new QVBoxLayout(popup);
    auto *picker = new ColorPicker(m_withAlpha);
    picker->setColor(m_color);
    layout->addWidget(picker);
    connect(picker, &ColorPicker::colorEdited, this, [this](const QColor &c) {
        m_color = c;
        setToolTip(text());
        update();
        emit colorEdited(c);
    });
    m_picker = picker;
    popup->setFixedWidth(260);
    popup->adjustSize();
    QPoint at = mapToGlobal(QPoint(0, height() + 2));
    if (const QScreen *s = screen()) { // kept on the screen, above the chip when there is no room under it
        const QRect room = s->availableGeometry();
        if (at.y() + popup->height() > room.bottom()) at.setY(mapToGlobal(QPoint()).y() - popup->height() - 2);
        at.setX(std::clamp(at.x(), room.left(), std::max(room.left(), room.right() - popup->width())));
    }
    popup->move(at);
    popup->show();
}

bool ColorChip::key(QEvent *event)
{
    const auto *k = static_cast<QKeyEvent *>(event);
    const bool copying = k->matches(QKeySequence::Copy), pasting = k->matches(QKeySequence::Paste);
    if (!copying && !pasting) return false;
    // ShortcutOverride: the window's own copy and paste stand aside for the key that follows
    if (event->type() == QEvent::KeyPress) {
        if (copying) copy();
        else paste();
    }
    event->accept();
    return true;
}

bool ColorChip::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::ShortcutOverride:
        if (key(event)) return true;
        break;
    case QEvent::KeyPress: {
        if (key(event)) return true;
        const int pressed = static_cast<QKeyEvent *>(event)->key();
        if (pressed == Qt::Key_Space || pressed == Qt::Key_Return) {
            open();
            return true;
        }
        break;
    }
    // The pointer over it is enough: the keys go to whatever has the focus, so they are watched for while it is there
    case QEvent::Enter: qApp->installEventFilter(this); break;
    case QEvent::Leave:
    case QEvent::Hide: qApp->removeEventFilter(this); break;
    default: break;
    }
    return QWidget::event(event);
}

bool ColorChip::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != this && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        // Text being typed keeps its own copy and paste
        const QWidget *focus = QApplication::focusWidget();
        if (!(focus && focus->testAttribute(Qt::WA_InputMethodEnabled)) && key(event)) return true;
    }
    return QWidget::eventFilter(watched, event);
}

void ColorChip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    paintSwatch(p, QRectF(rect()), m_color, palette().color(hasFocus() ? QPalette::Highlight : QPalette::Mid));
}

void ColorChip::mousePressEvent(QMouseEvent *event) { event->accept(); }

void ColorChip::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint())) open();
}

void ColorChip::contextMenuEvent(QContextMenuEvent *event)
{
    setFocus(Qt::MouseFocusReason);
    const Popup<QMenu> popup(this);
    QMenu &menu = *popup;
    menu.addAction(tr("Copy color"), this, &ColorChip::copy);
    auto *pasting = menu.addAction(tr("Paste color"), this, [this] { paste(); });
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    pasting->setEnabled(!m_readOnly && mime && (mime->hasColor() || parse(mime->text()).isValid()));
    menu.exec(event->globalPos());
}

} // namespace pxs
