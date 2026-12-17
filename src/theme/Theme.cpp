#include <pxs/Theme.h>
#include <pxs/ThemeColors.h>

#include <QAbstractButton>
#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <algorithm>

namespace pxs {

namespace {
// The protocols, picked in OKLCH at about the same lightness and chroma (0.68 to 0.80, 0.11 to 0.12) and spaced in hue: blue 262, violet 295,
// magenta 335, green 165, lime 122, terracotta 42. The accent (212), the copper of the outputs (55), the warning (82) and the failure (21) keep
// their own: the orange is redder and darker than the amber, so that it is not taken for a warning
void protocols(Palette &p)
{
    p.osc = "#7ba4f0"; p.oscQuery = "#b09de9"; p.midi = "#d98dc9"; p.dmx = "#5bc99e"; p.timecode = "#b1ca70"; p.audio = "#d47f5e";
}
} // namespace

Palette graphite()
{
    Palette p;
    p.window = "#191919"; p.base = "#242424"; p.alternate = "#202020"; p.button = "#303030";
    p.border = "#747474"; p.light = "#474747"; p.midlight = "#393939"; p.dark = "#131313"; p.shadow = "#0d0d0d";
    p.fill = p.link = defaultAccentHex;
    p.secondaryAccent = defaultSecondaryAccentHex;
    p.text = "#f2f2f2"; p.muted = "#bbbbbb"; p.placeholder = "#999999";
    p.in = p.link; p.out = p.secondaryAccent; p.ok = signalColor(p.link); p.warn = defaultWarnHex; p.bad = defaultBadHex;
    protocols(p);
    p.live = "#4cd964"; p.canvas = "#1b1b1b"; p.gridMinor = "#2e2e2e"; p.gridMajor = "#474747";
    return p;
}

QColor signalColor(const QColor &accent)
{
    const QColor hsv = accent.toHsv();
    return QColor::fromHsvF(hsv.hsvHueF(), float(hsv.hsvSaturationF() * 0.62), float(hsv.valueF() * 0.82), hsv.alphaF());
}

QColor textOnFill(const Palette &p) { return qGray(p.fill.rgb()) >= 128 ? p.dark : p.text; }

QString resolve(QString s, const Palette &p)
{
    using namespace tokens;
    const auto px = [](int value) { return QString::number(value) + QStringLiteral("px"); };
    s.replace("@target", px(kTarget)).replace("@radius-s", px(kRadiusS)).replace("@radius-m", px(kRadiusM)).replace("@radius-l", px(kRadiusL))
        .replace("@caption", px(kCaption)).replace("@body", px(kBody)).replace("@title", px(kTitle))
        .replace("@heading", px(kHeading)).replace("@display", px(kDisplay)).replace("@live", p.live.name());
    const QColor selection =
        QColor::fromRgbF(float(p.base.redF() * 0.7 + p.link.redF() * 0.3), float(p.base.greenF() * 0.7 + p.link.greenF() * 0.3),
                         float(p.base.blueF() * 0.7 + p.link.blueF() * 0.3));
    return s.replace("@midlight", p.midlight.name()).replace("@alternate", p.alternate.name())
        .replace("@link", p.link.name()).replace("@placeholder", p.placeholder.name())
        .replace("@shadow", p.shadow.name()).replace("@dark", p.dark.name())
        .replace("@canvas", p.canvas.name()).replace("@window", p.window.name()).replace("@light", p.light.name())
        .replace("@text", p.text.name()).replace("@muted", p.muted.name()).replace("@fill", p.fill.name())
        .replace("@button", p.button.name()).replace("@base", p.base.name())
        .replace("@border", p.border.name()).replace("@focus", p.link.name())
        .replace("@secondaryAccent", p.secondaryAccent.name())
        .replace("@onFill", textOnFill(p).name())
        .replace("@meterFill", signalColor(p.link).darker(140).name()).replace("@signal", signalColor(p.link).name())
        .replace("@selection", selection.name())
        .replace("@in", p.in.name()).replace("@out", p.out.name()).replace("@ok", p.ok.name()).replace("@warn", p.warn.name())
        .replace("@bad", p.bad.name()).replace("@oscQuery", p.oscQuery.name()).replace("@osc", p.osc.name())
        .replace("@midi", p.midi.name()).replace("@dmx", p.dmx.name()).replace("@timecode", p.timecode.name())
        .replace("@audio", p.audio.name());
}

namespace {
QColor mix(const QColor &from, const QColor &to, qreal amount)
{
    return QColor::fromRgbF(float(from.redF() + (to.redF() - from.redF()) * amount),
                            float(from.greenF() + (to.greenF() - from.greenF()) * amount),
                            float(from.blueF() + (to.blueF() - from.blueF()) * amount));
}

// The contour of a button that is on in a colour other than the accent: in full, and dimmed once disabled
QString onContour(const Palette &p, const QString &selector, const QColor &colour)
{
    return QStringLiteral("%1:checked, %1:checked:hover { border-color:%2; }\n%1:checked:disabled { border-color:%3; }\n")
        .arg(selector, colour.name(), mix(p.button, colour, 0.40).name());
}

// One look for every button. The surface is never coloured: it is the grey of the background, tone on tone, a step lighter under the
// pointer or when the button is on, a step darker while pressed. Colour is the contour's alone: a button that is on has it in full, the
// one action a view is for (and a button with a tone) has it at half strength. Nothing else changes, so a button never changes size.
QString buttons(const Palette &p)
{
    const auto tone = [&p](qreal amount) { return mix(p.button, p.text, amount).name(); };
    const auto contour = [&p](const QColor &colour, qreal strength) { return mix(p.button, colour, strength).name(); };
    QString sheet = QStringLiteral(
        "QPushButton, QToolButton { background:%1; color:@text; border:1px solid %2; border-radius:@radius-m; }\n"
        "QPushButton:hover, QToolButton:hover { background:%3; border-color:%4; }\n"
        "QPushButton:focus, QToolButton:focus { border-color:@text; }\n"
        "QPushButton:checked, QToolButton:checked { background:%5; border-color:@focus; }\n"
        "QPushButton:checked:hover, QToolButton:checked:hover { background:%6; border-color:@focus; }\n"
        "QPushButton:pressed, QToolButton:pressed, QPushButton:checked:pressed, QToolButton:checked:pressed { background:@window; }\n"
        "QPushButton:disabled, QToolButton:disabled { background:@window; color:@placeholder; border-color:@midlight; }\n"
        "QPushButton:checked:disabled, QToolButton:checked:disabled { background:%1; border-color:%7; }\n")
        .arg(p.button.name(), tone(0.10), tone(0.08), tone(0.22), tone(0.11), tone(0.16), contour(p.link, 0.40));
    // The colour a contour takes: [selector, colour, at rest (an action) or only when on (a state)]
    const auto coloured = [&](const QString &selector, const QColor &colour, bool action) {
        if (action)
            sheet += QStringLiteral("%1 { border-color:%2; }\n%1:hover, %1:pressed { border-color:%3; }\n%1:disabled { border-color:%4; }\n")
                         .arg(selector, contour(colour, 0.55), colour.name(), contour(colour, 0.25));
        else
            sheet += onContour(p, selector, colour);
    };
    coloured(QStringLiteral("QPushButton#accent"), p.link, true);
    coloured(QStringLiteral("QPushButton#trigger"), p.link, true);
    coloured(QStringLiteral("QPushButton[tone=\"ok\"]"), p.ok, true);
    coloured(QStringLiteral("QPushButton[tone=\"bad\"]"), p.bad, true);
    coloured(QStringLiteral("QPushButton#learn"), p.bad, false);
    coloured(QStringLiteral("QPushButton[tone=\"warn\"]"), p.warn, false);
    // A control in two parts (the Log's filters: the protocol, then its settings), outlined in the protocol's colour while it is shown
    sheet += QStringLiteral("QPushButton[segment] { background:@button; color:@muted; border:1px solid @border; border-radius:0; }\n"
                            "QPushButton[segment]:checked { color:@text; }\n"
                            "QPushButton[segment]:hover { background:@alternate; }\nQPushButton[segment]:pressed { background:@window; }\n"
                            "QPushButton[segment=\"first\"] { text-align:left; border-right:none; border-top-left-radius:@radius-m; border-bottom-left-radius:@radius-m; }\n"
                            "QPushButton[segment=\"last\"] { border-top-right-radius:@radius-m; border-bottom-right-radius:@radius-m; }\n");
    const std::pair<const char *, QColor> protocols[] = {{"osc", p.osc}, {"midi", p.midi}, {"dmx", p.dmx}, {"timecode", p.timecode}, {"keyboard", p.secondaryAccent}};
    for (const auto &[name, colour] : protocols)
        sheet += QStringLiteral("QPushButton[protocol=\"%1\"][shown=\"true\"] { border-color:%2; }\n").arg(QLatin1String(name), colour.name());
    // A direction of it, in its middle: lit in the protocol's colour when it is shown, faded when it is not
    sheet += QStringLiteral("QPushButton[segment=\"middle\"] { color:@placeholder; border-left-color:@border; border-right:none; padding:0; "
                            "font-size:@caption; font-weight:600; }\n");
    for (const auto &[name, colour] : protocols)
        sheet += QStringLiteral("QPushButton[segment=\"middle\"][protocol=\"%1\"]:checked { color:%2; background:%3; }\n")
                     .arg(QLatin1String(name), colour.name(), mix(p.button, colour, 0.22).name());
    sheet += QStringLiteral("QPushButton[segment=\"last\"][shown] { border-left-color:@border; }\n");
    // The keyboard's place is always seen, on every button, whatever colour it has: a light ring, not the accent that says "on"
    sheet += QStringLiteral("QPushButton:focus, QToolButton:focus, QPushButton:checked:focus, QToolButton:checked:focus, QPushButton#accent:focus, "
                            "QPushButton#trigger:focus, QPushButton#learn:focus, QPushButton#learn:checked:focus, QPushButton[tone]:focus, "
                            "QPushButton[tone]:checked:focus { border:2px solid @text; }\n"
                            "QPushButton:focus { padding:3px 7px; }\nQToolButton:focus { padding:1px 7px; }\n"
                            "QPushButton#toggle:focus { padding:3px 7px; }\nQPushButton[role=\"tab\"]:focus { padding:1px 7px; }\n"
                            "QPushButton[role=\"chip\"]:focus { padding:3px 11px; }\n"
                            "QPushButton[segment]:focus { padding:3px 7px; }\n");
    return resolve(sheet, p);
}
} // namespace

QString baseStyleSheet(const Palette &p)
{
    return resolve(QStringLiteral(R"(
QMenuBar { background:@window; color:@muted; }
QMenuBar::item { padding:2px 8px; background:transparent; border-radius:@radius-s; }
QMenuBar::item:selected { background:@midlight; color:@text; }
QMenu { background:@base; color:@text; border:1px solid @light; padding:2px; }
QMenu::item { padding:4px 20px; border-radius:@radius-s; }
QMenu::item:selected { background:@midlight; }
QMenu::separator { height:1px; background:@light; margin:2px 4px; }
QStatusBar { background:@dark; color:@muted; border-top:1px solid @light; }
QStatusBar::item { border:none; }
QStatusBar QLabel { padding:1px 4px; }

QFrame#topbar { background:@base; border:1px solid @light; border-radius:@radius-l; }
QFrame#footer { background:@base; border:1px solid @light; border-radius:@radius-l; }
QFrame#sep { background:@light; max-width:1px; min-width:1px; }

QPushButton { padding:4px 8px; min-height:18px; }
QPushButton#go { font-weight:600; }
QPushButton#accent { font-weight:600; }
QPushButton#trigger { font-weight:600; letter-spacing:1px; }
QToolButton { padding:2px 8px; min-height:18px; }
QCheckBox, QRadioButton { min-height:@target; }

QComboBox { background:@button; color:@text; border:1px solid @light; border-radius:@radius-m; padding:4px 8px; min-height:18px; }
QComboBox:hover, QComboBox:focus { border-color:@focus; }
QComboBox:disabled { color:@placeholder; }
QComboBox[compact="true"] { background:transparent; border:1px solid transparent; padding:0 4px; min-height:22px; }
QComboBox[compact="true"]:hover, QComboBox[compact="true"]:focus { border-color:@focus; }
QComboBox QAbstractItemView { background:@base; color:@text; border:1px solid @light; selection-background-color:@midlight; outline:none; }


QLineEdit[role="field"] { min-height:26px; }
QLineEdit[role="field"], QAbstractSpinBox[role="field"] {
    color:@text; background:@button; border:1px solid @light; border-radius:@radius-m; padding:0 8px;
}
QLineEdit[role="field"]:hover, QAbstractSpinBox[role="field"]:hover { border-color:@border; }
QLineEdit[role="field"]:focus, QAbstractSpinBox[role="field"]:focus { border-color:@focus; }
QLineEdit[role="field"]:disabled, QAbstractSpinBox[role="field"]:disabled { color:@muted; background:@alternate; }
QPlainTextEdit#rowText { background:@dark; color:@text; border:1px solid @light; border-radius:@radius-m; }
QPlainTextEdit#rowText:focus { border-color:@focus; }

QListWidget { background:@dark; color:@text; border:1px solid @light; border-radius:@radius-m; outline:none; }
QListWidget::item { padding:2px 4px; }
QListWidget::item:selected { background:@midlight; color:@text; }
QListWidget[role="chainCards"]::item { padding:0; }
QWidget#drawer { background:@window; border:1px solid @light; }
QDoubleSpinBox#spreadValue { font-size:@caption; }
QDoubleSpinBox#spreadValue:enabled { color:@muted; }
QLineEdit#numedit { background:@dark; color:@text; border:none; border-radius:@radius-m; font-weight:600; }

QGroupBox { font-weight:600; border:1px solid @border; border-radius:@radius-s; margin-top:8px; padding-top:8px; }
QGroupBox::title { subcontrol-origin:margin; left:8px; padding:0 4px; color:@focus; }
QGroupBox[foldBox="true"]::title { left:22px; }
QGroupBox#section { border:1px solid @border; border-radius:@radius-l; margin-top:8px; }
QGroupBox#section::title { color:@text; subcontrol-origin:margin; left:11px; padding:0 4px; font-weight:600; }
QLabel#caption { color:@muted; font-size:@caption; }
QLabel#stat { color:@muted; font-size:@caption; letter-spacing:1px; }
QHeaderView::section { background:@midlight; color:@text; border:0; border-right:1px solid @light;
    border-bottom:1px solid @border; padding:4px 4px; }
QSplitter::handle:hover { background:@focus; }
QPushButton#toggle { padding:4px 8px; }
QProgressBar[role="signalMeter"] { background:@base; border:none; border-radius:@radius-s;
    color:@text; text-align:center; font-size:@body; font-weight:500; }
QProgressBar[role="signalMeter"]::chunk { background:@meterFill; border-radius:@radius-s; }
QAbstractItemView { selection-background-color:@selection; selection-color:@text; }
QTabWidget::pane { border:1px solid @border; }
QTabBar::tab { background:@base; color:@muted; padding:4px 8px; margin-right:2px; font-weight:600;
    border:1px solid @border; border-bottom:3px solid @midlight; border-top-left-radius:@radius-s; border-top-right-radius:@radius-s; }
QTabBar::tab:selected { background:@light; color:@text; border-bottom-color:@focus; }
QTabBar::tab:hover:!selected { background:@midlight; color:@text; }
QTabBar::tab:disabled { color:@border; border-color:@midlight; }

/* Roles: a widget takes a look by its role property, set in code (setProperty("role", ...)), so that no sheet carries a colour
   of its own. A pill or a chip shows a state through its state property. */
QFrame[role="card"] { background:@base; border:1px solid @border; border-radius:@radius-l; }
QFrame[role="card"][state="warn"] { border-color:@warn; }
QFrame[role="card"][state="bad"] { border-color:@bad; }
QLabel[role="kicker"] { color:@muted; font-size:@caption; font-weight:600; }
QLabel[role="title"] { color:@text; font-size:@heading; font-weight:600; }
QLabel[role="pageTitle"] { color:@text; font-size:@display; font-weight:600; }
QLabel[role="address"] { font-family:Menlo,Consolas,monospace; padding:8px 0; }
QLabel[role="secondary"] { color:@muted; }
QLabel[role="chip"] { color:@muted; border:1px solid @border; border-radius:@radius-l; padding:2px 8px; }
QLabel[role="chip"] b { color:@text; }
QLabel[role="pill"] { color:@muted; border:none; padding:2px 4px; font-size:@body; font-weight:500; }
QLabel[role="pill"][state="in"] { color:@in; border-color:@in; }
QLabel[role="pill"][state="out"] { color:@out; border-color:@out; }
QLabel[role="pill"][state="ok"] { color:@ok; border-color:@ok; }
QLabel[role="pill"][state="warn"] { color:@warn; border-color:@warn; }
QLabel[role="pill"][state="bad"] { color:@bad; border-color:@bad; }
QLabel[role="notice"] { color:@text; border:1px solid @border; border-radius:@radius-l; padding:8px 8px; background:@alternate; }
QLabel[role="notice"][state="warn"] { border-color:@warn; }
QLabel[role="notice"][state="bad"] { border-color:@bad; }
QPushButton[role="tab"] { padding:2px 8px; font-weight:600; }
QPushButton[role="chip"] { padding:4px 12px; }
QFrame[role="drawer"] { background:@base; border:none; border-radius:@radius-l; }
QScrollBar:vertical { background:transparent; width:10px; margin:0; }
QScrollBar:horizontal { background:transparent; height:10px; margin:0; }
QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:@light; border-radius:@radius-s; min-height:24px; min-width:24px; margin:2px; }
QScrollBar::handle:hover { background:@border; }
QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }
QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
QToolTip { background:@base; color:@text; border:1px solid @border; border-radius:@radius-s; padding:4px 4px; }
QTableView[role="table"] { background:transparent; border:none; gridline-color:transparent; alternate-background-color:@alternate; selection-background-color:@midlight; }
QTableView[role="table"] QHeaderView { background:@window; }
QTableView[role="table"] QHeaderView::section { background:@window; color:@muted; border:none; padding:8px 4px; font-size:@body; font-weight:500; }
QTableView[role="table"] QTableCornerButton::section { background:transparent; border:none; }
)"), p) + buttons(p);
}

void paintCheck(QPainter &painter, const QRectF &box, bool on, bool partial, bool hover, bool enabled, const QPalette &palette)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QColor accent = palette.color(QPalette::Link);
    const QColor edge = hover ? palette.color(QPalette::Link).darker(135) : palette.color(QPalette::Mid);
    QColor line = on || partial ? accent : edge;
    if (!enabled) {
        accent.setAlphaF(0.45f);
        line.setAlphaF(0.45f);
    }
    painter.setPen(QPen(line, 1.2));
    painter.setBrush(palette.color(QPalette::Base).darker(115));
    painter.drawRoundedRect(box.adjusted(0.6, 0.6, -0.6, -0.6), 3, 3);
    if (on || partial) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        const QRectF inner = box.adjusted(3.2, 3.2, -3.2, -3.2);
        painter.drawRoundedRect(partial && !on ? QRectF(inner.left(), inner.center().y() - 1.5, inner.width(), 3) : inner, 1.5, 1.5);
    }
    painter.restore();
}

void paintRadio(QPainter &painter, const QRectF &box, bool on, bool hover, bool enabled, const QPalette &palette)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QColor accent = palette.color(QPalette::Link);
    QColor line = on ? accent : hover ? palette.color(QPalette::Link).darker(135) : palette.color(QPalette::Mid);
    if (!enabled) {
        accent.setAlphaF(0.45f);
        line.setAlphaF(0.45f);
    }
    painter.setPen(QPen(line, 1.2));
    painter.setBrush(palette.color(QPalette::Base).darker(115));
    painter.drawEllipse(box.adjusted(0.6, 0.6, -0.6, -0.6));
    if (on) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        painter.drawEllipse(box.adjusted(3.6, 3.6, -3.6, -3.6));
    }
    painter.restore();
}

namespace {
// Fusion, with the check boxes (and the checkable rows of lists and trees) drawn by paintCheck and the radio buttons by paintRadio
class CheckStyle : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter, const QWidget *widget = nullptr) const override
    {
        if (element == PE_IndicatorCheckBox || element == PE_IndicatorItemViewItemCheck) {
            const QRectF r(option->rect);
            const double side = std::min(r.width(), r.height());
            const QRectF box(r.center().x() - side / 2, r.center().y() - side / 2, side, side);
            paintCheck(*painter, box, option->state & State_On, option->state & State_NoChange, option->state & State_MouseOver,
                       option->state & State_Enabled, option->palette);
            return;
        }
        if (element == PE_IndicatorRadioButton) {
            const QRectF r(option->rect);
            const double side = std::min(r.width(), r.height());
            const QRectF box(r.center().x() - side / 2, r.center().y() - side / 2, side, side);
            paintRadio(*painter, box, option->state & State_On, option->state & State_MouseOver, option->state & State_Enabled,
                       option->palette);
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};
} // namespace

namespace {
Palette &lastApplied() { static Palette p = graphite(); return p; }
} // namespace

Palette current() { return lastApplied(); }

void setButtonColor(QAbstractButton *button, const QColor &color)
{
    // The button's own sheet: it wins over the application's, whatever the selectors of that one
    // Off but focused (just clicked off): the colour at part strength, instead of the application's focus colour. The rules
    // for a button that is on come after, so they win over this one
    button->setStyleSheet(color.isValid() ? QStringLiteral("QAbstractButton:focus { border-color:%1; }\n").arg(mix(current().button, color, 0.55).name())
                                                + onContour(current(), QStringLiteral("QAbstractButton"), color)
                                          : QString());
}

void apply(QApplication &app, const Palette &p, const QString &applicationStyleSheet)
{
    lastApplied() = p;
    // Fusion draws the same on every platform and follows the palette; the check boxes are ours. Chosen once, the first time: an application that
    // installed a style of its own (a proxy around Fusion: its own check boxes…) keeps it, and a later call only changes
    // the colours.
    if (!app.property("pxs_styled").toBool()) {
        if (!qobject_cast<QProxyStyle *>(app.style()))
            app.setStyle(new CheckStyle(QStyleFactory::create(QStringLiteral("Fusion"))));
        app.setProperty("pxs_styled", true);
    }
    QPalette palette;
    palette.setColor(QPalette::Window, p.window);
    palette.setColor(QPalette::Base, p.base);
    palette.setColor(QPalette::AlternateBase, p.alternate);
    palette.setColor(QPalette::Button, p.button);
    palette.setColor(QPalette::Mid, p.border);
    palette.setColor(QPalette::Light, p.light);
    palette.setColor(QPalette::Midlight, p.midlight);
    palette.setColor(QPalette::Dark, p.dark);
    palette.setColor(QPalette::Shadow, p.shadow);
    palette.setColor(QPalette::Highlight, p.fill);
    palette.setColor(QPalette::Link, p.link);
    palette.setColor(QPalette::LinkVisited, p.muted);
    palette.setColor(QPalette::ToolTipBase, p.base);
    palette.setColor(QPalette::ToolTipText, p.text);
    palette.setColor(QPalette::PlaceholderText, p.placeholder);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(role, p.text);
        palette.setColor(QPalette::Disabled, role, p.muted);
    }
    palette.setColor(QPalette::HighlightedText, textOnFill(p));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, p.muted);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, p.alternate);
    app.setPalette(palette);
    app.setStyleSheet(baseStyleSheet(p) + resolve(applicationStyleSheet, p));
}

} // namespace pxs
