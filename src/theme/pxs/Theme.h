#pragma once

#include <QColor>
#include <QString>

class QAbstractButton;
class QApplication;
class QPainter;
class QPalette;
class QRectF;

// The shared look of the Pixel Stereo applications.
namespace pxs {

struct Palette {
    QColor window, base, alternate, button;    // surfaces: the window, fields and lists, odd rows and hover, buttons
    QColor border, light, midlight, dark, shadow; // lines and bevels, from the brightest to the darkest
    QColor fill;                               // what shows an active control (a checked button, a meter)
    QColor link;                               // focus rings, links, the accent that must stand out
    QColor secondaryAccent;                    // a second accent for controls that show two values at once
    QColor text, muted, placeholder;           // text, secondary text and disabled controls, hints
    QColor in, out;                            // signal directions: what comes in, what goes out (IN, OUT badges)
    QColor ok, warn, bad;                      // states: working, attention needed, failing
    // One colour for each kind of connection, to tell them apart at a glance (a rail, a list, a log, a track). Same lightness and
    // chroma, hues kept away from the accent and from the states, so that a protocol is never taken for a state
    QColor osc, oscQuery, midi, dmx, timecode, audio;
    // What painted views (curves, lanes, grids) stand on: the canvas itself, its minor and major grid lines
    QColor canvas, gridMinor, gridMajor;
    // What runs: the playhead, the step that was played, the action under way
    QColor live;
};

// The measures every view is laid out with, in device-independent pixels: a 4 px grid. Controls are at least kTarget high and wide
// (WCAG 2.2, 2.5.8). Text is never smaller than kCaption. Motion is short, and only tells a change of state
namespace tokens {
inline constexpr int kSpaceXs = 4, kSpaceS = 8, kSpaceM = 12, kSpaceL = 16, kSpaceXl = 24;
inline constexpr int kRadiusS = 4, kRadiusM = 6, kRadiusL = 8;
inline constexpr int kTarget = 24, kControl = 28;
inline constexpr int kCaption = 11, kBody = 13, kTitle = 15, kHeading = 21, kDisplay = 26;
inline constexpr int kMotionMs = 120;
} // namespace tokens

// Neutral graphite surfaces. Colour is reserved for signals, focus and state. An application with another look makes its own
// Palette from this one.
Palette graphite();

// A softer version of the accent for filled sliders and signal meters.
// The same colour, seen through
inline QColor alpha(QColor colour, int opacity) { colour.setAlpha(opacity); return colour; }
QColor signalColor(const QColor &accent);
QColor textOnFill(const Palette &palette);

// Resolves palette tokens such as @fill, @onFill, @focus, @secondaryAccent and @signal in a style sheet.
QString resolve(QString styleSheet, const Palette &palette);

// The style sheet every application shares: group boxes named "section", checkable buttons named "toggle", labels named
// "caption", and the tabs (a recessed tab, the selected one raised with the accent underline).
QString baseStyleSheet(const Palette &palette);

// Gives one button a colour of its own, for buttons that stand for kinds told apart by colour: when it is on, its contour
// (all four sides, a thicker bottom mark of the application's sheet included) is that colour instead of the accent; when it
// is off and has the focus, the contour is a dimmed shade of that colour. It wins over the shared sheet and over the
// application's. It takes the button's own style sheet; an invalid colour gives the button the shared look again. The
// dimmed contours (off with the focus, disabled) come from the palette applied at the time of the call.
void setButtonColor(QAbstractButton *button, const QColor &color);

// A check box: a dark rounded square with a light edge, and the accent (the palette's Link colour) as a filled square
// inside when it is on, a bar when it is partly on. Every QCheckBox and every checkable list or tree row of the
// application is drawn this way (pxs::apply installs the style that calls it); custom widgets can call it directly.
void paintCheck(QPainter &painter, const QRectF &box, bool on, bool partial, bool hover, bool enabled, const QPalette &palette);

// A radio button: the same family as the check box, round: a dark disc with a light edge, and the accent as a dot inside
// when it is selected.
void paintRadio(QPainter &painter, const QRectF &box, bool on, bool hover, bool enabled, const QPalette &palette);

// The palette last given to apply(): what a painted widget (a status grid, a badge) takes its signal colours from
Palette current();

// Sets the Fusion style (unless the application installed a proxy style of its own), the palette and the style sheet
// (base, then the application's own, tokens resolved).
void apply(QApplication &app, const Palette &palette, const QString &applicationStyleSheet = {});

} // namespace pxs
