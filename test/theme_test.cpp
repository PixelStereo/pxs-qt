#include <pxs/Theme.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QToolButton>
#include <QPushButton>
#include <QRadioButton>
#include <QImage>
#include <QPalette>
#include <QProxyStyle>
#include <QStyle>
#include <QStyleFactory>
#include <cstdio>
#include <iterator>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    const auto graphite = pxs::graphite();
    const auto signal = pxs::signalColor(graphite.link);
    CHECK(graphite.fill == QColor("#29c7e0") && graphite.link == graphite.fill);
    CHECK(signal.hue() == graphite.link.hue() && signal.saturation() < graphite.link.saturation());
    CHECK(pxs::resolve("@signal @onFill", graphite) == signal.name() + " " + graphite.dark.name());
    for (const auto &palette : {pxs::graphite()}) {
        // Both workspaces keep a neutral grey ramp, independent of the accent.
        for (const QColor &c : {palette.window, palette.base, palette.alternate, palette.button, palette.border, palette.light,
                               palette.midlight, palette.dark, palette.shadow, palette.text, palette.muted, palette.placeholder})
            CHECK(c.red() == c.green() && c.green() == c.blue());
        CHECK(palette.dark.lightness() < palette.window.lightness());
        CHECK(palette.window.lightness() < palette.base.lightness());
        CHECK(palette.base.lightness() < palette.button.lightness());
        // Always dark: the window is darker than the text, and every token is set
        CHECK(palette.window.lightness() < palette.text.lightness());
        CHECK(palette.base.isValid() && palette.fill.isValid() && palette.link.isValid() && palette.border.isValid());
        CHECK(palette.secondaryAccent == graphite.secondaryAccent && palette.secondaryAccent != palette.link);
        CHECK(palette.in == palette.link && palette.out == palette.secondaryAccent);
        CHECK(pxs::resolve("@secondaryAccent", palette) == palette.secondaryAccent.name());
        const QString sheet = pxs::resolve("QLabel { color:@text; background:@base; border:1px solid @border; } QLabel:focus { color:@focus; }", palette);
        CHECK(pxs::resolve("@link @placeholder", palette) == palette.link.name() + " " + palette.placeholder.name());
        CHECK(!pxs::baseStyleSheet(palette).contains('@'));
        CHECK(!sheet.contains('@'));
        CHECK(sheet.contains(palette.text.name()));
        pxs::apply(app, palette, "QLineEdit { background:@alternate; }");
        CHECK(app.palette().color(QPalette::Window) == palette.window);
        CHECK(app.styleSheet().contains(palette.alternate.name()));
        CHECK(app.styleSheet().contains("QTabBar::tab:selected")); // the tabs are part of the shared sheet
        CHECK(app.styleSheet().contains("QLabel[role=\"pill\"][state=\"ok\"]")); // the roles are part of it too
        // The protocols have a colour each, all different from each other and from the states
        {
            const QColor all[] = {palette.osc, palette.oscQuery, palette.midi, palette.dmx, palette.timecode, palette.audio, palette.link, palette.out, palette.warn, palette.bad};
            for (size_t i = 0; i < std::size(all); ++i) {
                CHECK(all[i].isValid());
                for (size_t j = i + 1; j < std::size(all); ++j) CHECK(all[i] != all[j]);
            }
            CHECK(pxs::resolve("@osc @oscQuery @midi @dmx @timecode @audio", palette)
                  == palette.osc.name() + " " + palette.oscQuery.name() + " " + palette.midi.name() + " " + palette.dmx.name() + " " + palette.timecode.name() + " " + palette.audio.name());
        }
        CHECK(pxs::resolve("@in @out @ok @warn @bad", palette) == palette.in.name() + " " + palette.out.name() + " " + palette.ok.name() + " " + palette.warn.name() + " " + palette.bad.name());
    }
    // A check box that is on shows the accent: a pixel of the accent colour is painted inside its indicator
    {
        pxs::apply(app, pxs::graphite());
        QCheckBox box("on");
        box.setChecked(true);
        box.resize(box.sizeHint());
        const QImage image = box.grab().toImage();
        bool accentSeen = false;
        for (int y = 0; y < image.height() && !accentSeen; ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) == pxs::graphite().link) { accentSeen = true; break; }
        CHECK(accentSeen);
    }
    // A selected radio button shows the accent too
    {
        pxs::apply(app, pxs::graphite());
        QRadioButton radio("on");
        radio.setChecked(true);
        radio.resize(radio.sizeHint());
        const QImage image = radio.grab().toImage();
        bool accentSeen = false;
        for (int y = 0; y < image.height() && !accentSeen; ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) == pxs::graphite().link) { accentSeen = true; break; }
        CHECK(accentSeen);
    }
    // A button that is on says it with its contour: the accent is on the edge, never on the surface
    {
        pxs::apply(app, pxs::graphite());
        for (const char *name : {"", "toggle", "accent"}) {
            QPushButton button;
            button.setObjectName(name);
            button.setCheckable(true);
            button.setChecked(true);
            button.resize(100, 30);
            const QImage image = button.grab().toImage();
            const QColor surface = image.pixelColor(image.width() / 2, image.height() / 2);
            const QColor edge = image.pixelColor(0, image.height() / 2);
            CHECK(surface.hsvSaturation() < 40);
            CHECK(edge.hsvSaturation() > 80);
        }
    }
    // A button with a colour of its own has it on its contour when on, whatever the application's sheet says; the others don't change
    {
        pxs::apply(app, pxs::graphite(), "QPushButton[kind=\"true\"]:checked { border-color:@border; border-bottom:2px solid @border; }");
        const QColor own("#84cfab");
        QPushButton button;
        button.setProperty("kind", true);
        button.setCheckable(true);
        button.resize(100, 30);
        const auto side = [&] { return button.grab().toImage().pixelColor(0, button.height() / 2); };
        const auto bottom = [&] { return button.grab().toImage().pixelColor(button.width() / 2, button.height() - 1); };
        const QColor off = side();
        pxs::setButtonColor(&button, own);
        CHECK(side() == off); // off: as before
        // Off with the focus: a dimmed shade of its colour, not the application's focus colour, and not the colour in full
        button.show();
        button.activateWindow();
        button.setFocus();
        QApplication::processEvents();
        CHECK(button.hasFocus());
        CHECK(side() != off && side() != own && side().hue() >= own.hue() - 40 && side().hue() <= own.hue() + 20);
        button.setChecked(true);
        CHECK(side() == own && bottom() == own); // on with the focus: in full
        button.setEnabled(false);
        CHECK(side() != own && side() != off);
        button.setEnabled(true);
        pxs::setButtonColor(&button, QColor());
        CHECK(side() == pxs::graphite().border && button.styleSheet().isEmpty());
    }
    // Everything to click is at least the target high, and the keyboard's ring moves nothing
    {
        pxs::apply(app, graphite);
        QPushButton push(QStringLiteral("GO"));
        QToolButton tool;
        tool.setText(QStringLiteral("+"));
        QCheckBox box(QStringLiteral("Loop"));
        QRadioButton radio(QStringLiteral("LTP"));
        QComboBox combo, compact;
        compact.setProperty("compact", true);
        QLineEdit field;
        field.setProperty("role", "field");
        for (QWidget *w : {static_cast<QWidget *>(&push), static_cast<QWidget *>(&tool), static_cast<QWidget *>(&box),
                           static_cast<QWidget *>(&radio), static_cast<QWidget *>(&combo), static_cast<QWidget *>(&compact),
                           static_cast<QWidget *>(&field)}) {
            w->ensurePolished();
            if (w->sizeHint().height() < pxs::tokens::kTarget)
                std::fprintf(stderr, "%s: %d px\n", w->metaObject()->className(), w->sizeHint().height());
            CHECK(w->sizeHint().height() >= pxs::tokens::kTarget);
        }
        QPushButton tab(QStringLiteral("Tab")), chip(QStringLiteral("Chip")), toggle(QStringLiteral("Toggle")), accent(QStringLiteral("GO"));
        tab.setProperty("role", "tab");
        chip.setProperty("role", "chip");
        toggle.setObjectName(QStringLiteral("toggle"));
        accent.setObjectName(QStringLiteral("accent"));
        for (QAbstractButton *button : {static_cast<QAbstractButton *>(&push), static_cast<QAbstractButton *>(&tool),
                                        static_cast<QAbstractButton *>(&tab), static_cast<QAbstractButton *>(&chip),
                                        static_cast<QAbstractButton *>(&toggle), static_cast<QAbstractButton *>(&accent)}) {
            button->ensurePolished();
            const QSize at = button->sizeHint();
            button->show();
            button->activateWindow();
            button->setFocus();
            QApplication::processEvents();
            CHECK(button->hasFocus() && button->sizeHint() == at);
            CHECK(button->grab().toImage().pixelColor(button->width() / 2, 1) == graphite.text);
            button->hide();
        }
    }
    // An application's own proxy style survives, even when the colours are applied again
    app.setProperty("pxs_styled", false);
    auto *own = new QProxyStyle(QStyleFactory::create("Fusion"));
    app.setStyle(own);
    pxs::apply(app, pxs::graphite());
    pxs::Palette lighter = pxs::graphite();
    lighter.window = QColor("#1d1d1d");
    pxs::apply(app, lighter);
    CHECK(qobject_cast<QProxyStyle *>(QApplication::style()) == nullptr || QApplication::style() == own);
    return failures ? 1 : 0;
}
