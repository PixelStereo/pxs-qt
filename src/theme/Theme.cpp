#include <pxs/Theme.h>

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <algorithm>

namespace pxs {

Palette graphite()
{
    Palette p;
    p.window = "#262628"; p.base = "#1e1e20"; p.alternate = "#323235"; p.button = "#313134";
    p.border = "#7b7b82"; p.light = "#4c4c52"; p.midlight = "#3b3b40"; p.dark = "#141416"; p.shadow = "#0c0c0d";
    p.fill = p.link = "#29c7e0";
    p.text = "#f2f2f3"; p.muted = "#bdbdc2"; p.placeholder = "#bdbdc2";
    p.in = p.link; p.out = p.link.darker(125); p.ok = "#68d391"; p.warn = "#f6c15b"; p.bad = "#fc8181";
    return p;
}

Palette nyxmap()
{
    Palette p;
    p.window = QColor(40, 40, 44); p.base = QColor(30, 30, 33); p.alternate = QColor(40, 40, 44); p.button = QColor(52, 52, 57);
    p.border = "#62626e"; p.light = "#4c4c59"; p.midlight = "#383841"; p.dark = "#25252b"; p.shadow = QColor(18, 18, 20);
    p.fill = "#4c4c59"; p.link = QColor(214, 214, 219);
    p.text = QColor(225, 225, 228); p.muted = QColor(150, 150, 158); p.placeholder = QColor(130, 130, 135);
    p.in = "#4fd1c5"; p.out = "#f6ad55"; p.ok = "#68d391"; p.warn = "#f6c15b"; p.bad = "#fc8181";
    return p;
}

QColor signalColor(const QColor &accent)
{
    const QColor hsv = accent.toHsv();
    return QColor::fromHsvF(hsv.hsvHueF(), hsv.hsvSaturationF() * 0.62, hsv.valueF() * 0.82, hsv.alphaF());
}

namespace {
QColor onFill(const Palette &p) { return qGray(p.fill.rgb()) >= 128 ? p.dark : p.text; }
}

QString resolve(QString s, const Palette &p)
{
    return s.replace("@midlight", p.midlight.name()).replace("@alternate", p.alternate.name())
        .replace("@shadow", p.shadow.name()).replace("@dark", p.dark.name())
        .replace("@window", p.window.name()).replace("@light", p.light.name())
        .replace("@text", p.text.name()).replace("@muted", p.muted.name()).replace("@fill", p.fill.name())
        .replace("@button", p.button.name()).replace("@base", p.base.name())
        .replace("@border", p.border.name()).replace("@focus", p.link.name())
        .replace("@onFill", onFill(p).name()).replace("@signal", signalColor(p.link).name())
        .replace("@in", p.in.name()).replace("@out", p.out.name()).replace("@ok", p.ok.name()).replace("@warn", p.warn.name())
        .replace("@bad", p.bad.name());
}

QString baseStyleSheet(const Palette &p)
{
    return resolve(QStringLiteral(R"(
QGroupBox#section { border:1px solid @border; border-radius:8px; margin-top:9px; }
QGroupBox#section::title { color:@text; subcontrol-origin:margin; left:11px; padding:0 5px; font-weight:600; }
QLabel#caption { color:@muted; }
QPushButton#toggle { background:@button; color:@text; border:1px solid @border; border-radius:6px; padding:5px 9px; }
QPushButton#toggle:hover, QPushButton#toggle:focus { border-color:@focus; }
QPushButton#toggle:checked { background:@fill; color:@onFill; border-color:@focus; font-weight:600; }
QPushButton#toggle:disabled { color:@muted; }
QProgressBar#signalValue::chunk { background:@signal; }
QTabWidget::pane { border:1px solid @border; }
QTabBar::tab { background:@base; color:@muted; padding:5px 9px; margin-right:3px; font-weight:600;
    border:1px solid @border; border-bottom:3px solid @midlight; border-top-left-radius:4px; border-top-right-radius:4px; }
QTabBar::tab:selected { background:@light; color:@text; border-bottom-color:@focus; }
QTabBar::tab:hover:!selected { background:@midlight; color:@text; }
QTabBar::tab:disabled { color:@border; border-color:@midlight; }

/* Roles: a widget takes a look by its role property, set in code (setProperty("role", ...)), so that no sheet carries a colour
   of its own. A pill or a chip shows a state through its state property. */
QFrame[role="card"] { background:@base; border:1px solid @border; border-radius:10px; }
QFrame[role="card"][state="warn"] { border-color:@warn; }
QFrame[role="card"][state="bad"] { border-color:@bad; }
QLabel[role="kicker"] { color:@muted; font-size:10px; font-weight:600; }
QLabel[role="title"] { color:@text; font-size:18px; font-weight:600; }
QLabel[role="chip"] { color:@muted; border:1px solid @border; border-radius:10px; padding:2px 8px; }
QLabel[role="chip"] b { color:@text; }
QLabel[role="pill"] { color:@muted; border:1px solid @border; border-radius:9px; padding:1px 8px; font-size:11px; font-weight:600; }
QLabel[role="pill"][state="in"] { color:@in; border-color:@in; }
QLabel[role="pill"][state="out"] { color:@out; border-color:@out; }
QLabel[role="pill"][state="ok"] { color:@ok; border-color:@ok; }
QLabel[role="pill"][state="warn"] { color:@warn; border-color:@warn; }
QLabel[role="pill"][state="bad"] { color:@bad; border-color:@bad; }
QLabel[role="notice"] { color:@text; border:1px solid @border; border-radius:8px; padding:8px 10px; background:@alternate; }
QLabel[role="notice"][state="warn"] { border-color:@warn; }
QLabel[role="notice"][state="bad"] { border-color:@bad; }
QPushButton[role="tab"] { background:transparent; color:@muted; border:1px solid @border; border-radius:6px; padding:3px 9px; font-weight:600; }
QPushButton[role="tab"]:checked { color:@text; border-color:@focus; background:@midlight; }
QPushButton[role="tab"]:hover:!checked { color:@text; }
QPushButton[role="chip"] { background:@button; color:@muted; border:1px solid transparent; border-radius:12px; padding:4px 12px; }
QPushButton[role="chip"]:hover { color:@text; border-color:@border; }
QPushButton[role="chip"]:checked { background:@focus; color:@base; font-weight:600; }
QFrame[role="drawer"] { background:@base; border:none; border-radius:10px; }
QScrollBar:vertical { background:transparent; width:10px; margin:0; }
QScrollBar:horizontal { background:transparent; height:10px; margin:0; }
QScrollBar::handle:vertical, QScrollBar::handle:horizontal { background:@light; border-radius:4px; min-height:24px; min-width:24px; margin:2px; }
QScrollBar::handle:hover { background:@border; }
QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }
QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }
QToolTip { background:@base; color:@text; border:1px solid @border; border-radius:4px; padding:4px 6px; }
QTableView[role="table"] { background:transparent; border:none; gridline-color:transparent; alternate-background-color:@alternate; selection-background-color:@midlight; }
QTableView[role="table"] QHeaderView::section { background:transparent; color:@muted; border:none; border-bottom:1px solid @border; padding:6px 8px; font-size:10px; font-weight:600; }
QTableView[role="table"] QTableCornerButton::section { background:transparent; border:none; }
)"), p);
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
    palette.setColor(QPalette::HighlightedText, onFill(p));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, p.muted);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, p.alternate);
    app.setPalette(palette);
    app.setStyleSheet(baseStyleSheet(p) + resolve(applicationStyleSheet, p));
}

} // namespace pxs
