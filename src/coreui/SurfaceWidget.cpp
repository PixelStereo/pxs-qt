#include <pxs/SurfaceWidget.h>

#include <pxs/Theme.h>
#include <pxs/UiPainter.h>

#include "ColorPicker.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>

namespace pxs::coreui {
namespace {

ui::Point at(QPointF p) { return {p.x(), p.y()}; }

ui::Modifiers modifiers(Qt::KeyboardModifiers m, int pointer = 0)
{
    return {m.testFlag(Qt::ShiftModifier), m.testFlag(Qt::AltModifier), pointer};
}

Qt::CursorShape shape(ui::Cursor c)
{
    switch (c) {
    case ui::Cursor::Vertical: return Qt::SizeVerCursor;
    case ui::Cursor::Horizontal: return Qt::SizeHorCursor;
    case ui::Cursor::Cross: return Qt::CrossCursor;
    case ui::Cursor::Text: return Qt::IBeamCursor;
    case ui::Cursor::Hand: return Qt::PointingHandCursor;
    case ui::Cursor::Default: break;
    }
    return Qt::ArrowCursor;
}

// What the text entry starts from
QString textOf(const ui::Control &c)
{
    if (const auto *t = dynamic_cast<const ui::TextBox *>(&c)) return QString::fromStdString(t->text);
    if (const auto *k = dynamic_cast<const ui::RangeKnob *>(&c)) return QString::fromStdString(k->value.text());
    if (const auto *s = dynamic_cast<const ui::Slider *>(&c)) return QString::fromStdString(s->value.text());
    if (const auto *s = dynamic_cast<const ui::Stepper *>(&c)) return QString::fromStdString(s->value.text());
    return {};
}

} // namespace

SurfaceWidget::SurfaceWidget(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_AcceptTouchEvents);
    m_clock.start();
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, [this] {
        const double t = now();
        if (m_surface.tick(t - m_ticked)) update();
        m_ticked = t;
        if (!m_surface.animating()) m_timer.stop();
    });
    m_surface.onType = [this](ui::Control &c) { type(c); };
    // once: an application may then choose its own with ui::setDecimalSeparator
    static const bool localised = (ui::setDecimalSeparator(QLocale().decimalPoint() == QStringLiteral(",") ? ',' : '.'), true);
    Q_UNUSED(localised)
}

SurfaceWidget::~SurfaceWidget() = default;

void SurfaceWidget::adopt(std::unique_ptr<ui::Control> control)
{
    ui::Control *c = control.get();
    // after the event that asked: a menu or a dialog runs its own loop
    c->onRequest = [this, c](ui::Request r) { QTimer::singleShot(0, this, [this, c, r] { answer(*c, r); }); };
    m_controls.push_back(std::move(control));
    m_surface.add(*c);
    if (m_layout) m_layout(size());
    changed();
}

void SurfaceWidget::setLayoutFunction(std::function<void(QSizeF)> layout)
{
    m_layout = std::move(layout);
    if (m_layout) m_layout(size());
    update();
}

ui::Control *SurfaceWidget::controlAt(QPointF p) const { return m_surface.at(at(p)); }

void SurfaceWidget::setTheme(const std::optional<ui::Theme> &theme)
{
    m_theme = theme;
    update();
}

void SurfaceWidget::answer(ui::Control &control, ui::Request request)
{
    if (request == ui::Request::Text) {
        type(control);
    } else if (auto *menu = dynamic_cast<ui::ChoiceMenu *>(&control); menu && request == ui::Request::Menu) {
        auto *popup = new QMenu(this);
        popup->setAttribute(Qt::WA_DeleteOnClose);
        for (std::size_t i = 0; i < menu->choices.size(); ++i) {
            QAction *a = popup->addAction(QString::fromStdString(menu->choices[i]).replace(u'&', QStringLiteral("&&")));
            a->setCheckable(true);
            a->setChecked(static_cast<int>(i) == menu->selected());
            connect(a, &QAction::triggered, this, [this, menu, i] {
                menu->choose(static_cast<int>(i));
                changed();
            });
        }
        popup->popup(mapToGlobal(QPointF(menu->bounds().x, menu->bounds().bottom()).toPoint()));
    } else if (auto *swatch = dynamic_cast<ui::ColorSwatch *>(&control); swatch && request == ui::Request::ColorSheet) {
        const ui::Rgb v = swatch->value;
        const QPointer<SurfaceWidget> alive(this);
        const QColor picked = ColorPicker::getColor(QColor::fromRgbF(static_cast<float>(v.r), static_cast<float>(v.g), static_cast<float>(v.b)), this, QString::fromStdString(swatch->label), {}, false);
        if (!alive || !picked.isValid()) return;
        swatch->choose({static_cast<double>(picked.redF()), static_cast<double>(picked.greenF()), static_cast<double>(picked.blueF())});
        changed();
    }
}

void SurfaceWidget::type(ui::Control &control)
{
    finishTyping(false);
    const ui::Rect r = control.textRect();
    if (!control.enabled || control.readOnly || r.w <= 0) return;
    m_typed = &control;
    m_edit = new QLineEdit(textOf(control), this);
    m_edit->setAlignment(Qt::AlignCenter);
    m_edit->setMaxLength(static_cast<int>(ui::TextBox::kMax));
    m_edit->setGeometry(QRectF(r.x, r.y, r.w, r.h).toAlignedRect().adjusted(0, -2, 0, 2));
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::editingFinished, this, [this] { finishTyping(true); });
    m_edit->show();
    m_edit->selectAll();
    m_edit->setFocus(Qt::OtherFocusReason);
}

void SurfaceWidget::finishTyping(bool commit)
{
    if (!m_edit) return;
    QLineEdit *edit = m_edit;
    ui::Control *control = m_typed;
    m_edit = nullptr;
    m_typed = nullptr;
    const QByteArray typed = edit->text().toUtf8();
    const bool back = edit->hasFocus();
    edit->hide();
    edit->deleteLater();
    if (back) setFocus(Qt::OtherFocusReason);
    if (commit && control) control->commitText({typed.constData(), static_cast<std::size_t>(typed.size())});
    changed();
}

bool SurfaceWidget::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_edit && (e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride)
        && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        if (e->type() == QEvent::KeyPress) finishTyping(false);
        e->accept();
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

void SurfaceWidget::changed()
{
    update();
    if (isVisible() && !m_timer.isActive() && m_surface.animating()) {
        m_ticked = now();
        m_timer.start();
    }
}

void SurfaceWidget::showCursor(QPointF p)
{
    const Qt::CursorShape wanted = shape(m_surface.cursor(at(p)));
    if (cursor().shape() != wanted) setCursor(wanted);
}

void SurfaceWidget::paintEvent(QPaintEvent *)
{
    const ui::Theme theme = m_theme ? *m_theme : themeFrom(pxs::current());
    ui::DrawList list;
    for (const auto &c : m_controls) {
        // a disabled widget shows its controls disabled, and leaves what the caller said of each
        const bool own = c->enabled;
        c->enabled = own && isEnabled();
        c->paint(theme, list);
        c->enabled = own;
    }
    QPainter painter(this);
    coreui::paint(painter, list);
}

void SurfaceWidget::resizeEvent(QResizeEvent *)
{
    if (m_layout) m_layout(size());
}

void SurfaceWidget::showEvent(QShowEvent *) { changed(); }

void SurfaceWidget::hideEvent(QHideEvent *)
{
    finishTyping(false);
    m_surface.cancelAll();
    m_surface.leave();
    m_timer.stop();
}

void SurfaceWidget::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::EnabledChange && !isEnabled()) {
        finishTyping(false);
        m_surface.cancelAll();
    }
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::EnabledChange) update();
    QWidget::changeEvent(e);
}

void SurfaceWidget::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::RightButton) {
        finishTyping(true);
        if (!m_surface.secondary(at(e->position()))) return e->ignore();
        changed();
        return;
    }
    if (e->button() != Qt::LeftButton) return e->ignore();
    finishTyping(true);
    if (!m_surface.down(at(e->position()), now(), ui::Surface::Device::Mouse, modifiers(e->modifiers()))) e->ignore();
    showCursor(e->position());
    changed();
}

// Qt's second press: the surface tells a double tap from the time itself
void SurfaceWidget::mouseDoubleClickEvent(QMouseEvent *e) { mousePressEvent(e); }

void SurfaceWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons().testFlag(Qt::LeftButton)) m_surface.move(at(e->position()), modifiers(e->modifiers()));
    m_surface.hover(at(e->position()));
    showCursor(e->position());
    changed();
}

void SurfaceWidget::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) return e->ignore();
    m_surface.up(at(e->position()), now(), modifiers(e->modifiers()));
    showCursor(e->position());
    changed();
}

void SurfaceWidget::touch(QTouchEvent *e)
{
    for (const QEventPoint &p : e->points()) {
        const ui::Modifiers m = modifiers(e->modifiers(), p.id() + 1); // 0 is the mouse
        switch (p.state()) {
        case QEventPoint::Pressed: m_surface.down(at(p.position()), now(), ui::Surface::Device::Touch, m); break;
        case QEventPoint::Updated: m_surface.move(at(p.position()), m); break;
        case QEventPoint::Released: m_surface.up(at(p.position()), now(), m); break;
        default: break;
        }
    }
    changed();
}

bool SurfaceWidget::event(QEvent *e)
{
    switch (e->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
        // a trackpad's contacts are no positions in the widget: only a touch screen plays the controls
        // Accepted whatever the device, or Qt makes mouse events of it too.
        if (static_cast<QTouchEvent *>(e)->deviceType() == QInputDevice::DeviceType::TouchScreen) touch(static_cast<QTouchEvent *>(e));
        e->accept();
        return true;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove:
        // nor the mouse events Qt makes of those contacts (a trackpad's clicks are its own, not made by Qt)
        if (auto *mouse = static_cast<QMouseEvent *>(e); mouse->source() == Qt::MouseEventSynthesizedByQt
            && mouse->deviceType() == QInputDevice::DeviceType::TouchPad) {
            e->accept();
            return true;
        }
        break;
    case QEvent::TouchCancel:
    case QEvent::UngrabMouse:
        m_surface.cancelAll();
        changed();
        break;
    default: break;
    }
    return QWidget::event(e);
}

void SurfaceWidget::wheelEvent(QWheelEvent *e)
{
    const QPoint d = e->angleDelta(); // Shift turns it sideways on some systems
    const double steps = (d.y() != 0 ? d.y() : d.x()) / 120.;
    if (steps == 0 || !m_surface.wheel(at(e->position()), steps, modifiers(e->modifiers()))) return e->ignore();
    e->accept();
    changed();
}

void SurfaceWidget::keyPressEvent(QKeyEvent *e)
{
    std::optional<ui::Key> key;
    switch (e->key()) {
    case Qt::Key_Left: key = ui::Key::Left; break;
    case Qt::Key_Right: key = ui::Key::Right; break;
    case Qt::Key_Up: key = ui::Key::Up; break;
    case Qt::Key_Down: key = ui::Key::Down; break;
    case Qt::Key_Home: key = ui::Key::Reset; break;
    case Qt::Key_Escape: key = ui::Key::Escape; break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (!e->isAutoRepeat()) key = ui::Key::Activate;
        break;
    default: break;
    }
    if (!key || !m_surface.key(*key, modifiers(e->modifiers()))) return QWidget::keyPressEvent(e);
    changed();
}

void SurfaceWidget::leaveEvent(QEvent *)
{
    m_surface.leave();
    update();
}

bool SurfaceWidget::focusNextPrevChild(bool next)
{
    ui::Control *focused = m_surface.focus();
    if (hasFocus() && !m_controls.empty() && focused != (next ? m_controls.back() : m_controls.front()).get()) {
        m_surface.focusNext(!next);
        update();
        return true;
    }
    return QWidget::focusNextPrevChild(next);
}

void SurfaceWidget::focusInEvent(QFocusEvent *e)
{
    const bool back = e->reason() == Qt::BacktabFocusReason;
    if ((back || e->reason() == Qt::TabFocusReason) && !m_controls.empty()) {
        ui::Control *first = (back ? m_controls.back() : m_controls.front()).get();
        for (std::size_t i = 0; i <= m_controls.size() && m_surface.focus() != first; ++i) m_surface.focusNext(back);
        first->focused = true;
    }
    update();
}

void SurfaceWidget::focusOutEvent(QFocusEvent *)
{
    if (ui::Control *c = m_surface.focus()) c->focused = false;
    update();
}

KnobWidget::KnobWidget(const QString &label, QWidget *parent) : ControlWidget(parent)
{
    control().label = label.toStdString();
    setSizeHint({90, 110});
    setAccessibleName(label);
    control().onEdit = [this](ui::Edit edit) {
        const double v = control().value.value(), s = control().spread();
        if (edit == ui::Edit::Begin) {
            m_value = v;
            m_spread = s;
            return;
        }
        // a cancel says what it put back
        const bool value = v != m_value, spread = s != m_spread;
        m_value = v;
        m_spread = s;
        if (value) emit valueEdited(v);
        if (spread) emit spreadEdited(s);
        if (edit == ui::Edit::End) emit editingFinished();
    };
}

void KnobWidget::setValue(double v)
{
    control().value.setValue(v);
    m_value = control().value.value();
    update();
}

void KnobWidget::setSpread(double fraction)
{
    control().setSpread(fraction);
    m_spread = control().spread();
    update();
}

} // namespace pxs::coreui
