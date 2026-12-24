#pragma once

#include <QString>
#include <QWidget>

namespace pxs { class SliderField; }
class QLabel;

namespace pxs {

// A dial for one number and, when the parameter has one, the spread around it (a "deviation": the amount a value may
// wander from its centre). The dial shows the value as an arc from its origin and the spread as a lighter band on a
// ring around it, so that "Position 0.34 ± 12 %" reads at a glance. Below it the value is typed or dragged sideways
// (a SliderField without its bar), and the spread as "± n %".
//
//   drag up / down      the value;  Shift for fine steps
//   Alt + drag          the spread
//   double-click        back to the default value (with Alt, the spread back to 0)
//   arrow keys          step the value;  Alt + arrows, the spread
//
// The spread is a fraction of the range, 0 to 1. Colours come from the palette (the accent is its Link colour).
class RangeKnob : public QWidget
{
    Q_OBJECT
public:
    explicit RangeKnob(const QString &label = {}, QWidget *parent = nullptr);

    void setLabel(const QString &label);
    void setRange(double min, double max);
    void setDefault(double v);          // what a double-click goes back to
    void setSkew(double skew);          // > 1: the lower values get more of the dial
    void setDecimals(int d);
    void setSuffix(const QString &s);   // " Hz", " dB"
    void setDialSize(int px);           // the dial's side, 56 by default
    void setWholeNumbers(bool on);      // steps of 1 and no decimals
    void setSpreadEnabled(bool on);     // shows the spread ring and its number (off by default)

    void setValue(double v);            // no signal
    void setSpread(double fraction);    // no signal, 0 to 1
    double value() const { return m_value; }
    double spread() const { return m_spread; }
    double minimum() const { return m_min; }
    double maximum() const { return m_max; }
    bool hasSpread() const { return m_hasSpread; }
    // Being dragged or typed: a live value must not overwrite it meanwhile
    bool isEditing() const;

    QSize sizeHint() const override;

signals:
    void valueEdited(double v);
    void spreadEdited(double fraction);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void changeEvent(QEvent *e) override;

private:
    QRectF dialRect() const;
    double norm(double v) const;
    double fromNorm(double n) const;
    void editValue(double v);
    void editSpread(double f);

    QLabel *m_caption;
    SliderField *m_field;
    SliderField *m_spreadField;
    double m_min = 0, m_max = 1, m_def = 0, m_skew = 1, m_value = 0, m_spread = 0;
    int m_dial = 56;
    bool m_hasSpread = false, m_whole = false, m_drag = false, m_dragSpread = false;
    double m_lastY = 0, m_dragged = 0; // of the drag: the cursor, and where the value or the spread stands on the dial before it is rounded
};

} // namespace pxs
