#pragma once
// Reusable Qt-only color control: RGB/HSL/HSV channels, wheel and swatch palette.
// Does not depend on Engine, layers, undo history or parameter metadata.

#include <QColor>
#include <QPointer>
#include <QString>
#include <QWidget>
#include <array>

class QLabel;
class QStackedLayout;

namespace pxs {

class SliderField;
class HueWheelWidget;
class ColorSwatch;
class ViewBar;
class PaletteGrid;

class ColorPickerPreferences : public QObject
{
    Q_OBJECT
signals:
    void defaultViewChanged();
};

class ColorPicker : public QWidget
{
    Q_OBJECT
public:
    enum View { RGB = 0, HSV = 1, Wheel = 2, Palette = 3, HSL = 4 };
    explicit ColorPicker(bool withAlpha = true, QWidget *parent = nullptr);

    bool hasAlpha() const { return m_withAlpha; }
    QColor color() const { return m_color; }
    View view() const { return m_view; }

    void setColor(const QColor &color); // programmatic updates never emit
    void setView(View view);
    // For a row of a list or a tree: as high as the view shown (the wheel taller than the sliders), the sliders close together.
    // A dialog or a panel keeps one height for every view, the default.
    void setCompact(bool compact);
    static View defaultView(); // application preference; HSL when unset
    static void setDefaultView(View view);
    // Only an explicit view choice is saved; opening a picker does not create an override.
    void setSettingsKey(const QString &key);
    // Its own swatch, hidden where the host already shows the color (ColorEditor: next to the hexadecimal field)
    void setSwatchVisible(bool on);
    static QColor getColor(const QColor &initial, QWidget *parent, const QString &title,
                           const QString &settingsKey, bool withAlpha = true);

signals:
    void colorEdited(const QColor &color);

private:
    void editColor(const QColor &color);
    void editChannel(int channel, double value);
    void applyView(View view);
    void updateControls();
    void updateGradients();

    bool m_withAlpha;
    bool m_syncing = false;
    int m_hue = 0; // preserved when saturation becomes zero
    double m_hslSaturation = 0; // HSL saturation is undefined in RGB black/white
    double m_hsvSaturation = 0; // HSV saturation is undefined in black
    QColor m_color = Qt::white;
    View m_view = HSL;
    bool m_hasLocalView = false;
    QString m_settingsKey;
    ColorSwatch *m_swatch = nullptr;
    ViewBar *m_bar = nullptr;
    QStackedLayout *m_stack = nullptr;
    bool m_compact = false;
    std::array<QLabel *, 4> m_labels{};
    std::array<SliderField *, 4> m_fields{};
    SliderField *m_wheelAlpha = nullptr;
    HueWheelWidget *m_wheel = nullptr;
    QWidget *m_channelPage = nullptr;
    QWidget *m_wheelPage = nullptr;
    PaletteGrid *m_palettePage = nullptr;
};

// A color as a square of it, for a row of a list: a click opens the ColorPicker under it, the right button copies and pastes it,
// and so does Cmd/Ctrl+C and V while the pointer is over it or it has the focus. As text: #RRGGBB, #RRGGBBAA when it is not opaque.
class ColorChip : public QWidget
{
    Q_OBJECT
public:
    explicit ColorChip(bool withAlpha = true, QWidget *parent = nullptr);

    QColor color() const { return m_color; }
    void setColor(const QColor &color); // programmatic updates never emit
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; } // shown and copied, not changed
    QString text() const;
    static QColor parse(const QString &text); // #RRGGBB or #RRGGBBAA, the # optional; else invalid
    void copy() const;
    bool paste(); // false: read-only, or no color on the clipboard
    QSize sizeHint() const override;

signals:
    void colorEdited(const QColor &color);

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void open();
    void edit(const QColor &color);
    bool key(QEvent *event); // a copy or a paste, taken or announced

    QColor m_color = Qt::white;
    QPointer<ColorPicker> m_picker; // the one open under the chip
    bool m_withAlpha;
    bool m_readOnly = false;
};

} // namespace pxs
