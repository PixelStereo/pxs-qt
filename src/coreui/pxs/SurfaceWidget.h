#pragma once
// The Qt host of pxs-core::ui: a widget that owns controls and their ui::Surface, gives them Qt's mouse, touch, wheel and keyboard
// events, paints what they describe and shows what only a host can (text entry, menus, the color picker).
//
// The application's model owns the values. After writing one from outside (setValue), call update().
#include <pxs/ui/choices.h>
#include <pxs/ui/color.h>
#include <pxs/ui/surface.h>
#include <pxs/ui/values.h>

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QLineEdit;
class QTouchEvent;

namespace pxs::coreui {

class SurfaceWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SurfaceWidget(QWidget *parent = nullptr);
    ~SurfaceWidget() override;

    // A control of the widget, the last one above the others. Its bounds are the caller's (see onLayout), in widget coordinates.
    // onEdit and onHaptic stay the caller's; onRequest is the widget's.
    template <typename T> T &add()
    {
        auto owned = std::make_unique<T>();
        T &control = *owned;
        add(std::unique_ptr<ui::Control>(std::move(owned)));
        return control;
    }
    void add(std::unique_ptr<ui::Control> control);
    // Places the controls: called on each resize, and at once when set
    void setLayoutFunction(std::function<void(QSizeF)> layout);

    ui::Surface &surface() { return m_surface; }
    // The control at a point of the widget (MIDI learn, a context menu), or null
    ui::Control *controlAt(QPointF p) const;
    // Instead of the application's palette
    void setTheme(const std::optional<ui::Theme> &theme);
    // Off: the wheel scrolls what holds the widget, it changes no value (see ignoreWheelOnFields)
    void setWheelEnabled(bool on) { m_wheel = on; }
    // The text entry over a control's textRect(), as a tap on its value opens it
    void type(ui::Control &control);

protected:
    bool event(QEvent *e) override;
    bool eventFilter(QObject *watched, QEvent *e) override;
    bool focusNextPrevChild(bool next) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void leaveEvent(QEvent *) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;

private:
    void answer(ui::Control &control, ui::Request request);
    template <typename T> void sheet(T &control, ui::Rgb now, const std::string &title);
    void touch(QTouchEvent *e);
    void showCursor(QPointF p);
    void changed(); // repaint, and run the clock while something moves
    void finishTyping(bool commit);
    double now() const { return static_cast<double>(m_clock.nsecsElapsed()) / 1e9; }

    std::vector<std::unique_ptr<ui::Control>> m_controls; // before the surface: it outlives it
    ui::Surface m_surface;
    std::function<void(QSizeF)> m_layout;
    std::optional<ui::Theme> m_theme;
    QElapsedTimer m_clock;
    QTimer m_timer;
    bool m_wheel = true;
    double m_ticked = 0;
    QPointer<QLineEdit> m_edit;
    ui::Control *m_typed = nullptr;
};

// One control filling the widget: what a Qt layout takes in place of a Qt control
template <typename T> class ControlWidget : public SurfaceWidget
{
public:
    explicit ControlWidget(QWidget *parent = nullptr) : SurfaceWidget(parent), m_control(add<T>())
    {
        setLayoutFunction([this](QSizeF s) { m_control.setBounds({0, 0, s.width(), s.height()}); });
    }
    T &control() { return m_control; }
    const T &control() const { return m_control; }
    void setSizeHint(QSize size)
    {
        m_hint = size;
        updateGeometry();
    }
    QSize sizeHint() const override { return m_hint; }
    QSize minimumSizeHint() const override { return m_hint; }

private:
    T &m_control;
    QSize m_hint{120, 48};
};

// The knob with its two numbers told apart, the value and the spread
class KnobWidget : public ControlWidget<ui::RangeKnob>
{
    Q_OBJECT
public:
    explicit KnobWidget(const QString &label = {}, QWidget *parent = nullptr);

    void setValue(double v);         // no signal
    void setSpread(double fraction); // no signal, 0 to 1

signals:
    void valueEdited(double v);
    void spreadEdited(double fraction);
    void editingFinished(); // the end of a gesture: an undo step

private:
    double m_value = 0, m_spread = 0;
};

} // namespace pxs::coreui
