#include "pxs/RangeKnob.h"

#include "Fields.h"
#include <pxs/Speed.h>
#include <pxs/Theme.h>

#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace pxs {
namespace {
// Alt alone: the spread. With Shift, it is the slow hand on the value
bool spreads(Qt::KeyboardModifiers keys) { return keys.testFlag(Qt::AltModifier) && !keys.testFlag(Qt::ShiftModifier); }

constexpr double pixelsForRange = 150.; // a drag of this many pixels crosses the whole dial
// The dial runs from 225 degrees (lower left) clockwise 270 degrees to 315 (lower right); Qt counts in 1/16 degree, anticlockwise
constexpr int startAngle = 225 * 16;
constexpr double sweep = 270.;
}

RangeKnob::RangeKnob(const QString &label, QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::SizeVerCursor);
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(pxs::tokens::kSpaceXs, 0, pxs::tokens::kSpaceXs, 0);
    l->setSpacing(1);
    m_caption = new QLabel(label);
    m_caption->setAlignment(Qt::AlignCenter);
    m_caption->setObjectName("caption");
    l->addWidget(m_caption);
    l->addSpacing(m_dial + 4); // the dial is painted here
    m_field = new SliderField;
    m_field->setNumberOnly(true);
    m_field->setRange(m_min, m_max);
    m_field->setDecimals(2);
    m_field->setFixedWidth(76);
    connect(m_field, &SliderField::valueEdited, this, [this](double v) {
        m_value = v;
        update();
        emit valueEdited(v);
    });
    l->addWidget(m_field, 0, Qt::AlignHCenter);
    m_spreadField = new SliderField;
    m_spreadField->setNumberOnly(true);
    m_spreadField->setRange(0, 100);
    m_spreadField->setDecimals(0);
    m_spreadField->setSuffix(QStringLiteral(" %"));
    m_spreadField->setFixedWidth(76);
    m_spreadField->setVisible(false);
    m_spreadField->setToolTip(tr("Spread around the value (Alt + drag the dial)"));
    connect(m_spreadField, &SliderField::valueEdited, this, [this](double v) {
        m_spread = v / 100.;
        update();
        emit spreadEdited(m_spread);
    });
    l->addWidget(m_spreadField, 0, Qt::AlignHCenter);
}

void RangeKnob::setLabel(const QString &label) { m_caption->setText(label); }

void RangeKnob::setRange(double min, double max)
{
    if (max <= min)
        max = min + 1.;
    m_min = min;
    m_max = max;
    m_field->setRange(min, max);
    m_value = std::clamp(m_value, min, max);
    m_def = std::clamp(m_def, min, max);
    m_field->setValue(m_value);
    update();
}

void RangeKnob::setDefault(double v) { m_def = std::clamp(v, m_min, m_max); }
void RangeKnob::setSkew(double skew) { m_skew = skew > 0 ? skew : 1.; update(); }

void RangeKnob::setDecimals(int d)
{
    m_field->setDecimals(d);
    m_field->setSingleStep(d == 0 ? 1. : std::pow(10., -d));
}

void RangeKnob::setSuffix(const QString &s)
{
    m_field->setSuffix(s);
    m_field->setFixedWidth(s.isEmpty() ? 76 : 90);
}

void RangeKnob::setDialSize(int px)
{
    m_dial = std::max(32, px);
    if (auto *l = qobject_cast<QVBoxLayout *>(layout()))
        if (auto *item = l->itemAt(1))
            item->spacerItem()->changeSize(0, m_dial + 4, QSizePolicy::Minimum, QSizePolicy::Fixed);
    layout()->invalidate();
    updateGeometry();
    update();
}

void RangeKnob::setWholeNumbers(bool on)
{
    m_whole = on;
    if (on)
        setDecimals(0);
}

void RangeKnob::setSpreadEnabled(bool on)
{
    m_hasSpread = on;
    m_spreadField->setVisible(on);
    updateGeometry();
    update();
}

void RangeKnob::setValue(double v)
{
    m_value = std::clamp(v, m_min, m_max);
    if (!m_field->isEditing())
        m_field->setValue(m_value);
    update();
}

void RangeKnob::setSpread(double fraction)
{
    m_spread = std::clamp(fraction, 0., 1.);
    if (!m_spreadField->isEditing())
        m_spreadField->setValue(m_spread * 100.);
    update();
}

bool RangeKnob::isEditing() const
{
    return m_drag || m_field->isEditing() || m_spreadField->isEditing();
}

QSize RangeKnob::sizeHint() const
{
    const int rows = m_hasSpread ? 2 : 1;
    return {std::max(m_dial + 24, 90), m_caption->sizeHint().height() + m_dial + 4 + rows * (m_field->sizeHint().height() + 1) + 2};
}

double RangeKnob::norm(double v) const
{
    return std::pow(std::clamp((v - m_min) / (m_max - m_min), 0., 1.), 1. / m_skew);
}

double RangeKnob::fromNorm(double n) const
{
    return m_min + (m_max - m_min) * std::pow(std::clamp(n, 0., 1.), m_skew);
}

QRectF RangeKnob::dialRect() const
{
    const double top = m_caption->geometry().bottom() + 3;
    return QRectF((width() - m_dial) / 2., top, m_dial, m_dial);
}

void RangeKnob::editValue(double v)
{
    v = std::clamp(v, m_min, m_max);
    if (m_whole)
        v = std::round(v);
    if (v == m_value)
        return;
    m_value = v;
    m_field->setValue(v);
    update();
    emit valueEdited(v);
}

void RangeKnob::editSpread(double f)
{
    f = std::clamp(f, 0., 1.);
    if (f == m_spread)
        return;
    m_spread = f;
    m_spreadField->setValue(f * 100.);
    update();
    emit spreadEdited(f);
}

void RangeKnob::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(isEnabled() ? 1. : 0.35);
    const auto pal = pxs::current();
    const QRectF d = dialRect();
    p.setPen(Qt::NoPen);
    p.setBrush(pal.dark);
    p.drawEllipse(d.adjusted(1, 1, -1, -1));

    const double ring = std::max(3., m_dial / 14.);
    const QRectF arc = d.adjusted(ring + 3, ring + 3, -ring - 3, -ring - 3);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(pal.light, ring, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arc, startAngle, int(-sweep * 16));

    const double n = norm(m_value);
    // The spread: a second accent on the outer ring, centred on the value
    if (m_hasSpread && m_spread > 0) {
        const double lo = std::max(0., n - m_spread), hi = std::min(1., n + m_spread);
        p.setPen(QPen(pal.secondaryAccent, ring * 0.8, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(d.adjusted(1.5, 1.5, -1.5, -1.5), int((225 - sweep * lo) * 16), int(-sweep * 16 * (hi - lo)));
    }
    // The value: from the middle of the dial for a range that goes below 0, from its start otherwise
    const double zero = m_min < 0 ? norm(0.) : 0.;
    p.setPen(QPen(pal.link, ring, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arc, int((225 - sweep * zero) * 16), int(-sweep * 16 * (n - zero)));
    // The pointer
    const double a = (225 - sweep * n) * M_PI / 180.;
    const QPointF c = arc.center();
    const double r = arc.width() / 2.;
    p.setPen(QPen(pal.text, 2, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + QPointF(std::cos(a), -std::sin(a)) * (r * 0.25), c + QPointF(std::cos(a), -std::sin(a)) * (r * 0.75));
    if (hasFocus()) {
        p.setPen(QPen(pal.link, 1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(d.adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

void RangeKnob::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !dialRect().contains(e->position()))
        return;
    setFocus();
    m_drag = true;
    m_dragSpread = m_hasSpread && spreads(e->modifiers());
    m_lastY = e->position().y();
    m_dragged = m_dragSpread ? m_spread : norm(m_value);
}

void RangeKnob::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_drag)
        return;
    // Each move counts for what it is: Shift, down or up on the way, does not take the value elsewhere
    m_dragged = std::clamp(m_dragged + (m_lastY - e->position().y()) / pixelsForRange * speed(e->modifiers()), 0., 1.);
    m_lastY = e->position().y();
    if (m_dragSpread) editSpread(m_dragged);
    else editValue(fromNorm(m_dragged));
}

void RangeKnob::mouseReleaseEvent(QMouseEvent *)
{
    if (m_drag) {
        m_drag = false;
        update();
    }
}

void RangeKnob::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (!dialRect().contains(e->position()))
        return;
    if (m_hasSpread && (e->modifiers() & Qt::AltModifier))
        editSpread(0.);
    else
        editValue(m_def);
}

void RangeKnob::keyPressEvent(QKeyEvent *e)
{
    const int dir = (e->key() == Qt::Key_Up || e->key() == Qt::Key_Right) ? 1
        : (e->key() == Qt::Key_Down || e->key() == Qt::Key_Left)           ? -1
                                                                          : 0;
    if (!dir) {
        QWidget::keyPressEvent(e);
        return;
    }
    const double by = speed(e->modifiers()), step = 0.02 * by;
    if (m_hasSpread && spreads(e->modifiers()))
        editSpread(m_spread + dir * step);
    else if (m_whole)
        editValue(m_value + dir * std::max(1., by));
    else
        editValue(fromNorm(norm(m_value) + dir * step));
}

void RangeKnob::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::EnabledChange)
        update();
    QWidget::changeEvent(e);
}

} // namespace pxs
