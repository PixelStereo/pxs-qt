#include "Fields.h"
#include <pxs/Speed.h>
#include <pxs/Theme.h>
#include <pxs/UiPainter.h>

#include <QAbstractSlider>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QScrollBar>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>

namespace pxs {

namespace {
QColor accentColor() { return QApplication::palette().color(QPalette::Link); }
bool g_snapping = true;
ui::Modifiers modifiersOf(const QMouseEvent *e)
{
    return {e->modifiers().testFlag(Qt::ShiftModifier), e->modifiers().testFlag(Qt::AltModifier)};
}
} // namespace

namespace {
// Slides the value of a number field, on its text field
class NumberDrag : public QObject
{
public:
    NumberDrag(QAbstractSpinBox *spin, QLineEdit *edit) : QObject(spin), m_spin(spin), m_edit(edit)
    {
        edit->installEventFilter(this);
        spin->installEventFilter(this); // its focus (the text field's is given by it, past the filters)
        edit->setCursor(Qt::SizeHorCursor); // an I-beam only once editing
        // A press must not give the focus by itself (Qt does it before any filter sees the press): the release
        // decides, a click edits the text, a drag does not. Tab still reaches the field.
        spin->setFocusPolicy(Qt::TabFocus);
        edit->setFocusPolicy(Qt::TabFocus);
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (o == m_spin) {
            if (e->type() == QEvent::FocusIn) m_edit->setCursor(Qt::IBeamCursor);
            else if (e->type() == QEvent::FocusOut) m_edit->setCursor(Qt::SizeHorCursor);
            return false;
        }
        switch (e->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::MouseButtonRelease: break;
        default: return false;
        }
        auto *me = static_cast<QMouseEvent *>(e);
        // Editing the text: the mouse places the cursor and selects, as usual
        if (!m_pressed && (m_spin->hasFocus() || !m_spin->isEnabled() || m_spin->isReadOnly())) return false;
        const QPointF pos = me->globalPosition();
        if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) {
            if (me->button() != Qt::LeftButton) return false;
            m_pressed = true;
            m_dragging = false;
            m_start = pos;
            m_last = pos.x();
            m_carry = 0;
            return true; // neither focus nor text cursor yet
        }
        if (!m_pressed) return false;
        if (e->type() == QEvent::MouseMove) {
            if (!m_dragging) {
                if (std::abs(pos.x() - m_start.x()) < 3) return true;
                m_dragging = true;
                m_last = pos.x();
            }
            slide(pos.x() - m_last, me->modifiers());
            m_last = pos.x();
            return true;
        }
        // Release: a click without moving edits the text, all of it selected; a drag leaves the field as it was
        m_pressed = false;
        if (!m_dragging) {
            m_spin->setFocus(Qt::MouseFocusReason);
            m_spin->selectAll();
        }
        m_dragging = false;
        return true;
    }

private:
    void slide(double dx, Qt::KeyboardModifiers mods)
    {
        const double factor = speed(mods);
        if (auto *d = qobject_cast<QDoubleSpinBox *>(m_spin)) {
            m_carry += dx * d->singleStep() * factor;
            const double unit = std::pow(10.0, -d->decimals());
            const double move = std::trunc(m_carry / unit) * unit; // whole units of what is shown
            if (move != 0) {
                m_carry -= move;
                d->setValue(d->value() + move);
            }
        } else if (auto *i = qobject_cast<QSpinBox *>(m_spin)) {
            m_carry += dx * i->singleStep() * factor;
            const int move = int(std::trunc(m_carry));
            if (move != 0) {
                m_carry -= move;
                i->setValue(i->value() + move);
            }
        }
    }

    QAbstractSpinBox *m_spin;
    QLineEdit *m_edit;
    QPointF m_start;
    double m_last = 0, m_carry = 0;
    bool m_pressed = false, m_dragging = false;
};
} // namespace

namespace {
constexpr int kBoxHeight = 20;

void compactBox(QAbstractSpinBox *s)
{
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    s->setFixedHeight(kBoxHeight);
    s->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    // Keep the native edit-field geometry. Styling the spinbox box model can
    // collapse its NoButtons editor to one pixel on supported Qt versions.
    QPalette palette = s->palette();
    palette.setColor(QPalette::Base, pxs::current().button);
    s->setPalette(palette);
}

QSize boxHint(const QAbstractSpinBox *s, const QString &longest)
{
    return QSize(std::max(36, s->fontMetrics().horizontalAdvance(longest) + 14), kBoxHeight);
}
} // namespace

NumberBox::NumberBox(QWidget *parent) : QDoubleSpinBox(parent)
{
    new NumberDrag(this, lineEdit());
    compactBox(this);
}

void NumberBox::showValue(double v)
{
    if (hasFocus() && text() != prefix() + textFromValue(value()) + suffix()) return; // typed, not sent yet
    const bool selected = hasFocus() && lineEdit()->hasSelectedText();
    const QSignalBlocker block(this);
    setValue(v);
    if (selected) selectAll();
}

QSize NumberBox::sizeHint() const
{
    const double big = std::max(std::abs(minimum()), std::abs(maximum()));
    return boxHint(this, prefix() + (minimum() < 0 ? QStringLiteral("-") : QString()) + QString::number(big, 'f', decimals())
                             + suffix());
}

IntBox::IntBox(QWidget *parent) : QSpinBox(parent)
{
    new NumberDrag(this, lineEdit());
    compactBox(this);
}

QSize IntBox::sizeHint() const
{
    const long long big = std::max(std::llabs(minimum()), std::llabs(maximum()));
    return boxHint(this, prefix() + (minimum() < 0 ? QStringLiteral("-") : QString()) + QString::number(big) + suffix());
}

namespace {
constexpr int kFieldHeight = 20;
const QColor kBorder(0, 0, 0, 90);

// Flat field at the end of a bar: the value, typed, with its unit and no spin buttons.
QDoubleSpinBox *valueField(QWidget *parent, Qt::Alignment align = Qt::AlignRight)
{
    auto *s = new NumberBox(parent);
    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
    s->setAlignment(align | Qt::AlignVCenter);
    s->setKeyboardTracking(false);
    s->setFrame(false);
    s->setFixedHeight(kFieldHeight - 2);
    return s;
}

int fieldWidth(const QDoubleSpinBox *s)
{
    const QString longest = QStringLiteral("-%1%2").arg(std::max(std::abs(s->minimum()), std::abs(s->maximum())),
                                                        0, 'f', s->decimals())
                            + s->suffix();
    return s->fontMetrics().horizontalAdvance(longest) + 16;
}
} // namespace

SliderField::SliderField(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(kFieldHeight);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::SizeHorCursor);
    m_bar.style = ui::Slider::Style::Bar;
    m_bar.value.setRange(0, 1);
    m_bar.onEdit = [this](ui::Edit e) {
        if (e == ui::Edit::Update || e == ui::Edit::Cancel) edited();
        if (e == ui::Edit::End || e == ui::Edit::Cancel) emit editingFinished(value());
    };
    m_spin = valueField(this);
    m_spin->setRange(0, 1);
    connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (std::abs(v - value()) < 1e-12) return;
        m_bar.value.setValue(v);
        update();
        emit valueEdited(v);
        emit editingFinished(v);
    });
}

namespace {
// Tells a spin box something of its set-up. It may then hold another value (clamped, rounded): nobody edited it, it says nothing
template <class F> double quietly(QDoubleSpinBox *spin, F &&setUp)
{
    const QSignalBlocker block(spin);
    setUp();
    return spin->value();
}
} // namespace

void SliderField::setRange(double min, double max)
{
    const double v = quietly(m_spin, [&] { m_spin->setRange(min, max); });
    m_bar.value.setRange(min, std::max(max, min + 1e-9));
    m_bar.value.setValue(v);
    resizeEvent(nullptr);
}
void SliderField::setTypedRange(double min, double max)
{
    const double v = quietly(m_spin, [&] { m_spin->setRange(min, max); });
    m_bar.value.setLimits(min, max);
    m_bar.value.setValue(v);
    resizeEvent(nullptr);
}
void SliderField::setDecimals(int d)
{
    m_bar.value.setValue(quietly(m_spin, [&] { m_spin->setDecimals(d); }));
    m_bar.value.decimals = m_spin->decimals();
    resizeEvent(nullptr);
}
void SliderField::setSuffix(const QString &s) { m_spin->setSuffix(s); resizeEvent(nullptr); }
void SliderField::setSingleStep(double s) { m_spin->setSingleStep(s); }
void SliderField::setTicks(int n) { m_bar.ticks = n; update(); }
void SliderField::setSnaps(const std::vector<double> &v) { m_snaps = v; }
void SliderField::setGradient(const QGradientStops &stops)
{
    m_bar.gradient.clear();
    for (const auto &[at, c] : stops)
        m_bar.gradient.emplace_back(at, ui::Color{static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()),
                                                  static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())});
    update();
}
void SliderField::setMutedFill(bool on) { m_mutedFill = on; update(); }
void SliderField::setOrigin(double v) { m_bar.origin = v; update(); }

void SliderField::setValue(double v)
{
    v = std::clamp(v, m_spin->minimum(), m_spin->maximum());
    if (std::abs(v - value()) < 1e-12) return;
    m_bar.value.setValue(v);
    quietly(m_spin, [&] { m_spin->setValue(v); });
    update();
}

int SliderField::preferredReadoutWidth() const
{
    m_spin->ensurePolished();
    return fieldWidth(m_spin);
}

void SliderField::setReadoutWidth(int width)
{
    m_readoutWidth = std::max(0, width);
    resizeEvent(nullptr);
}

void SliderField::resizeEvent(QResizeEvent *)
{
    int w = m_readoutWidth > 0 ? m_readoutWidth : preferredReadoutWidth();
    if (m_numberOnly)
        w = width();
    m_spin->setFixedHeight(height() - 2);
    m_spin->setGeometry(width() - w, 1, w, height() - 2);
    m_bar.setBounds({0, 1, std::max(0., width() - w - 4.), height() - 2.});
    update();
}

void SliderField::setNumberOnly(bool on)
{
    m_numberOnly = on;
    m_spin->setAttribute(Qt::WA_TransparentForMouseEvents, on);
    if (on) { // the row's colour shows through the number
        QPalette pal = m_spin->palette();
        pal.setColor(QPalette::Base, Qt::transparent);
        pal.setColor(QPalette::Window, Qt::transparent);
        m_spin->setPalette(pal);
        m_spin->setAutoFillBackground(false);
        if (auto *le = m_spin->findChild<QLineEdit *>()) le->setAutoFillBackground(false);
    }
    if (on) connect(m_spin, &QAbstractSpinBox::editingFinished, this, [this] { m_spin->setAttribute(Qt::WA_TransparentForMouseEvents, true); });
    resizeEvent(nullptr);
}

void SliderField::mouseDoubleClickEvent(QMouseEvent *)
{
    if (!m_numberOnly || !isEnabled()) return;
    m_sliding = false;
    m_spin->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_spin->setFocus(Qt::MouseFocusReason);
    m_spin->selectAll();
}

int SliderField::decimals() const { return m_spin->decimals(); }

void SliderField::setCompact(bool on) { setFixedHeight(on ? kFieldHeight - 4 : kFieldHeight); }
double SliderField::positionOf(double v) const
{
    const auto &range = m_bar.value.range;
    return range.logarithmic() ? range.toFraction(v) : (v - range.min) / (range.max - range.min);
}
double SliderField::valueOf(double position) const
{
    const auto &range = m_bar.value.range;
    return range.logarithmic() ? range.fromFraction(position) : range.min + position * (range.max - range.min);
}

void SliderField::edited()
{
    quietly(m_spin, [this] { m_spin->setValue(value()); });
    update();
    emit valueEdited(value());
}

void SliderField::paintEvent(QPaintEvent *)
{
    if (m_numberOnly) return;
    const QColor accent = m_mutedFill ? pxs::signalColor(accentColor()) : accentColor();
    ui::Theme theme = coreui::themeFrom(pxs::current());
    theme.accent = {static_cast<std::uint8_t>(accent.red()), static_cast<std::uint8_t>(accent.green()), static_cast<std::uint8_t>(accent.blue()), 255};
    m_bar.enabled = isEnabled();
    m_bar.focused = hasFocus();
    ui::DrawList commands;
    m_bar.paint(theme, commands);
    QPainter painter(this);
    coreui::paint(painter, commands);
}

// The whole height of the widget is the bar's to the hand
ui::Point SliderField::at(const QMouseEvent *e) const { return {e->position().x(), m_bar.bounds().center().y}; }

void SliderField::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !isEnabled()) return;
    if (m_numberOnly) {
        m_sliding = true;
        m_lastX = e->position().x();
        m_position = positionOf(value());
        setFocus(Qt::MouseFocusReason);
        return;
    }
    if (!m_bar.bounds().contains(at(e))) return;
    setFocus(Qt::MouseFocusReason); // first: what was being typed is taken, then the hand's value replaces it
    m_bar.enabled = true;
    m_bar.snaps = g_snapping ? m_snaps : std::vector<double>{};
    m_bar.press(at(e), modifiersOf(e));
}
void SliderField::mouseMoveEvent(QMouseEvent *e)
{
    if (m_sliding) { // the whole range over 160 px
        m_position += (e->position().x() - m_lastX) * speed(e->modifiers()) / 160.0;
        m_lastX = e->position().x();
        if (m_bar.value.edit(valueOf(m_position))) edited();
        return;
    }
    m_bar.move(at(e), modifiersOf(e));
}
void SliderField::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return;
    if (m_sliding) {
        m_sliding = false;
        emit editingFinished(value());
    }
    m_bar.release();
}
namespace {
class WheelPassThrough : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::Wheel) return false;
        auto *w = qobject_cast<QWidget *>(o);
        if (!w || !(qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w) ||
                    (qobject_cast<QAbstractSlider *>(w) && !qobject_cast<QScrollBar *>(w))))
            return false;
        // To its parent instead (ignored there, it goes on up to the scroll area)
        if (QWidget *p = w->parentWidget()) QCoreApplication::sendEvent(p, e);
        return true;
    }
};
} // namespace

void ignoreWheelOnFields(QCoreApplication *app)
{
    app->installEventFilter(new WheelPassThrough(app));
}

// --- RangeField

RangeField::RangeField(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(kFieldHeight);
    setCursor(Qt::SizeHorCursor);
    m_loSpin = valueField(this, Qt::AlignLeft);
    m_hiSpin = valueField(this);
    connect(m_loSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (std::abs(v - m_lo) < 1e-12) return;
        m_lo = std::min(v, m_hi);
        quietly(m_loSpin, [this] { m_loSpin->setValue(m_lo); }); // one end does not pass the other: the field shows where it stopped
        update();
        emit edited(true, m_lo);
        emit editingFinished();
    });
    connect(m_hiSpin, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (std::abs(v - m_hi) < 1e-12) return;
        m_hi = std::max(v, m_lo);
        quietly(m_hiSpin, [this] { m_hiSpin->setValue(m_hi); });
        update();
        emit edited(false, m_hi);
        emit editingFinished();
    });
}

void RangeField::setRange(double min, double max)
{
    m_min = min;
    m_max = std::max(max, min + 1e-9);
    m_lo = quietly(m_loSpin, [&] { m_loSpin->setRange(m_min, m_max); });
    m_hi = quietly(m_hiSpin, [&] { m_hiSpin->setRange(m_min, m_max); });
    resizeEvent(nullptr);
    update();
}
void RangeField::setDecimals(int d)
{
    m_lo = quietly(m_loSpin, [&] { m_loSpin->setDecimals(d); });
    m_hi = quietly(m_hiSpin, [&] { m_hiSpin->setDecimals(d); });
    resizeEvent(nullptr);
}
void RangeField::setSuffix(const QString &s) { for (auto *b : {m_loSpin, m_hiSpin}) b->setSuffix(s); resizeEvent(nullptr); }

void RangeField::setValues(double lo, double hi)
{
    m_lo = std::clamp(lo, m_min, m_max);
    m_hi = std::clamp(std::max(hi, m_lo), m_min, m_max);
    QSignalBlocker a(m_loSpin), b(m_hiSpin);
    m_loSpin->setValue(m_lo);
    m_hiSpin->setValue(m_hi);
    update();
}

void RangeField::resizeEvent(QResizeEvent *)
{
    const int wl = fieldWidth(m_loSpin), wh = fieldWidth(m_hiSpin);
    m_loSpin->setGeometry(0, 1, wl, kFieldHeight - 2);
    m_hiSpin->setGeometry(width() - wh, 1, wh, kFieldHeight - 2);
    update();
}

QRectF RangeField::bar() const
{
    return QRectF(QPointF(m_loSpin->width() + 4, 1), QPointF(width() - m_hiSpin->width() - 4, kFieldHeight - 1));
}
double RangeField::xOf(double v) const
{
    const QRectF r = bar();
    return r.left() + (v - m_min) / (m_max - m_min) * r.width();
}
double RangeField::valueAt(double x) const
{
    const QRectF r = bar();
    return m_min + std::clamp((x - r.left()) / std::max(1.0, r.width()), 0.0, 1.0) * (m_max - m_min);
}

void RangeField::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = bar();
    p.setPen(Qt::NoPen);
    p.setBrush(pxs::current().dark);
    p.drawRoundedRect(r, 3, 3);
    { QColor c = accentColor(); c.setAlpha(isEnabled() ? 110 : 45); p.setBrush(c); }
    p.drawRect(QRectF(QPointF(xOf(m_lo), r.top()), QPointF(xOf(m_hi), r.bottom())));
    p.setPen(QPen(kBorder, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    // Handles: a triangle pointing into the range
    p.setPen(Qt::NoPen);
    p.setBrush(isEnabled() ? accentColor().lighter(115) : pxs::current().muted);
    for (int k = 0; k < 2; ++k) {
        const double x = k ? xOf(m_hi) : xOf(m_lo);
        const double d = k ? -5 : 5;
        QPainterPath path;
        path.moveTo(x, r.top());
        path.lineTo(x + d, r.top());
        path.lineTo(x, r.top() + 6);
        path.closeSubpath();
        p.drawPath(path);
        QPainterPath low;
        low.moveTo(x, r.bottom());
        low.lineTo(x + d, r.bottom());
        low.lineTo(x, r.bottom() - 6);
        low.closeSubpath();
        p.drawPath(low);
        p.fillRect(QRectF(x - 0.5, r.top(), 1, r.height()), p.brush());
    }
}

void RangeField::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !isEnabled()) return;
    const double x = e->position().x();
    if (x < bar().left() || x > bar().right()) return;
    const double toLow = std::abs(x - xOf(m_lo)), toHigh = std::abs(x - xOf(m_hi));
    m_pressX = x;
    if (m_lo < m_hi) m_drag = toLow <= toHigh ? 1 : 2;
    else m_drag = toLow <= 6 ? 3 : x < xOf(m_lo) ? 1 : 2;
    mouseMoveEvent(e);
}
void RangeField::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_drag) return;
    if (m_drag == 3) {
        if (e->position().x() == m_pressX) return;
        m_drag = e->position().x() < m_pressX ? 1 : 2;
    }
    const double v = valueAt(e->position().x());
    if (m_drag == 1) {
        m_lo = std::min(v, m_hi);
        QSignalBlocker b(m_loSpin);
        m_loSpin->setValue(m_lo);
        emit edited(true, m_lo);
    } else {
        m_hi = std::max(v, m_lo);
        QSignalBlocker b(m_hiSpin);
        m_hiSpin->setValue(m_hi);
        emit edited(false, m_hi);
    }
    update();
}
void RangeField::mouseReleaseEvent(QMouseEvent *e)
{
    if (!m_drag || e->button() != Qt::LeftButton) return;
    m_drag = 0;
    emit editingFinished();
}

bool SliderField::isEditing() const
{
    return isDragging() || m_spin->hasFocus() || [this] {
        const auto *edit = m_spin->findChild<QLineEdit *>();
        return edit && edit->hasFocus();
    }();
}
void SliderField::setSpecialValueText(const QString &text) { m_spin->setSpecialValueText(text); resizeEvent(nullptr); }
void SliderField::setSnappingEnabled(bool on) { g_snapping = on; }
bool SliderField::snappingEnabled() { return g_snapping; }

} // namespace pxs
