// The Qt host of pxs-core::ui: what it paints, and what Qt's events do to the controls. With a directory as argument, it also
// writes what it painted there.
#include <pxs/SurfaceWidget.h>
#include <pxs/Theme.h>
#include <pxs/UiPainter.h>
#include <pxs/ui/multi.h>

#include <QWheelEvent>
#include <QApplication>
#include <QImage>
#include <QLineEdit>
#include <QLocale>
#include <QPointingDevice>
#include <QPainter>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <cstdio>
#include <numbers>

using namespace pxs;
using coreui::ControlWidget;
using coreui::KnobWidget;
using coreui::SurfaceWidget;

static int failures = 0;
#define CHECK(x)                                                        \
    do {                                                                \
        if (!(x)) {                                                     \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static QImage rendered(const ui::DrawList &list, QSize size)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    QPainter painter(&image);
    coreui::paint(painter, list);
    return image;
}

static void painting()
{
    const ui::Color red{255, 0, 0};
    ui::DrawList list;
    list.fillRect({0, 0, 10, 10}, 0, red);
    // a quarter from the x axis, clockwise with y downwards: the lower right
    list.arc({50, 50}, 30, 0, std::numbers::pi / 2, 6, red);
    list.pushClip({80, 0, 10, 10}, 0);
    list.fillRect({80, 0, 20, 20}, 0, red);
    list.popClip();
    list.polygon({{0, 80}, {20, 80}, {10, 100}}, red);
    list.fillRect({0, 40, 20, 10}, 0, ui::Paint::linear({0, 40}, {20, 40}, {0, 0, 0}, red));
    const QImage image = rendered(list, {100, 100});
    const QColor on(255, 0, 0), off(Qt::black);
    CHECK(image.pixelColor(5, 5) == on);
    CHECK(image.pixelColor(71, 71) == on);
    CHECK(image.pixelColor(71, 29) == off);
    CHECK(image.pixelColor(85, 5) == on);
    CHECK(image.pixelColor(95, 15) == off);
    CHECK(image.pixelColor(10, 85) == on);
    CHECK(image.pixelColor(2, 45).red() < image.pixelColor(17, 45).red());

    ui::DrawList words;
    words.text({0, 0, 60, 20}, "a long caption that does not fit", 13, red);
    words.value({0, 20, 30, 20}, "1234567.89", 13, red);
    const QImage text = rendered(words, {100, 40});
    for (int y = 0; y < 40; ++y)
        for (int x = 62; x < 100; ++x) CHECK(text.pixelColor(x, y) == off);
}

// A control made elsewhere, its colour chosen in the picker, and the point of a pad moved without a mouse
static void given()
{
    SurfaceWidget w;
    w.resize(200, 200);
    auto made = std::make_unique<ui::GradientEditor>();
    ui::GradientEditor *gradient = made.get();
    gradient->setBounds({0, 0, 200, 60});
    w.add(std::move(made));
    CHECK(w.controlAt({100, 10}) == gradient);
    w.show();
    bool asked = false;
    QTimer::singleShot(200, &w, [&asked] {
        QWidget *dialog = QApplication::activeModalWidget();
        asked = dialog != nullptr;
        if (dialog) dialog->close();
    });
    gradient->onRequest(ui::Request::ColorSheet);
    QTest::qWait(400);
    CHECK(asked && gradient->stops().size() == 2); // closed without choosing: as it was

    ControlWidget<ui::XYPad> pad;
    CHECK(pad.focusPolicy() & Qt::TabFocus);
    pad.resize(160, 160);
    pad.control().x.setValue(0.5);
    pad.control().y.setValue(0.5);
    pad.show();
    pad.surface().focusNext();
    QTest::keyClick(&pad, Qt::Key_Right);
    CHECK(pad.control().x.value() > 0.5 && pad.control().y.value() == 0.5);
    QTest::keyClick(&pad, Qt::Key_Up);
    CHECK(pad.control().y.value() > 0.5);
}

static void knob()
{
    KnobWidget w(QStringLiteral("Position"));
    w.control().hasSpread = true;
    w.resize(90, 130);
    w.show();
    QList<double> values, spreads;
    int ends = 0;
    QObject::connect(&w, &KnobWidget::valueEdited, [&](double v) { values << v; });
    QObject::connect(&w, &KnobWidget::spreadEdited, [&](double v) { spreads << v; });
    QObject::connect(&w, &KnobWidget::editingFinished, [&] { ++ends; });
    w.setValue(0.5);
    CHECK(values.isEmpty());
    const ui::Point c = w.control().dialRect().center();
    const QPoint dial(qRound(c.x), qRound(c.y));
    CHECK(w.controlAt(dial) == &w.control());

    QTest::mousePress(&w, Qt::LeftButton, {}, dial);
    QTest::mouseMove(&w, dial - QPoint(0, 30));
    QTest::mouseRelease(&w, Qt::LeftButton, {}, dial - QPoint(0, 30));
    CHECK(!values.isEmpty() && values.last() > 0.5);
    CHECK(spreads.isEmpty() && ends == 1);

    // Escape puts back what the gesture began with, and says so
    w.setValue(0.5);
    values.clear();
    QTest::mousePress(&w, Qt::LeftButton, {}, dial);
    QTest::mouseMove(&w, dial - QPoint(0, 30));
    QTest::keyClick(&w, Qt::Key_Escape);
    CHECK(!values.isEmpty() && values.last() == 0.5);
    QTest::mouseRelease(&w, Qt::LeftButton, {}, dial);

    values.clear();
    QTest::keyClick(&w, Qt::Key_Up);
    CHECK(values.size() == 1 && spreads.isEmpty());
    QTest::keyClick(&w, Qt::Key_Up, Qt::AltModifier);
    CHECK(values.size() == 1 && spreads.size() == 1);

    // a tap on the value types it
    w.setValue(0.5);
    const ui::Point r = w.control().textRect().center();
    QTest::mouseClick(&w, Qt::LeftButton, {}, QPoint(qRound(r.x), qRound(r.y)));
    auto *edit = w.findChild<QLineEdit *>();
    CHECK(edit != nullptr);
    if (edit) {
        CHECK(edit->text() == QStringLiteral("0,50"));
        edit->setText(QStringLiteral("0.25"));
        QTest::keyClick(edit, Qt::Key_Return);
        CHECK(w.control().value.value() == 0.25);
        CHECK(values.last() == 0.25);
    }
}

static void others()
{
    ControlWidget<ui::Toggle> toggle;
    toggle.resize(120, 48);
    toggle.show();
    QTest::mouseClick(&toggle, Qt::LeftButton, {}, {60, 24});
    CHECK(toggle.control().on());

    ControlWidget<ui::Slider> slider;
    slider.resize(300, 48);
    slider.show();
    const ui::Rect t = slider.control().trackRect();
    QTest::mouseClick(&slider, Qt::LeftButton, {}, QPointF(t.right() - 1, t.center().y).toPoint());
    CHECK(slider.control().value.value() > 0.95);
    // Qt's double click is a second press: it resets
    QTest::mouseDClick(&slider, Qt::LeftButton, {}, QPointF(t.right() - 1, t.center().y).toPoint());

    ControlWidget<ui::PointsPad> pad;
    pad.control().balls.resize(1);
    pad.resize(200, 200);
    pad.show();
    QTest::mousePress(&pad, Qt::LeftButton, {}, {100, 100});
    QTest::mouseMove(&pad, {150, 100});
    QTest::mouseRelease(&pad, Qt::LeftButton, {}, {150, 100});
    CHECK(pad.control().balls[0].x > 0.5);

    ControlWidget<ui::PushButton> button;
    button.control().tap = true;
    button.resize(120, 48);
    button.show();
    QTest::mouseClick(&button, Qt::LeftButton, {}, {60, 24});
    CHECK(QTest::qWaitFor([&] { return !button.control().down(); }, 1000)); // the clock runs
}

static void touching()
{
    ControlWidget<ui::Toggle> toggle;
    toggle.resize(120, 48);
    toggle.show();
    std::unique_ptr<QPointingDevice> screen(QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen));
    std::unique_ptr<QPointingDevice> pad(QTest::createTouchDevice(QInputDevice::DeviceType::TouchPad));
    QTest::touchEvent(&toggle, pad.get()).press(0, {60, 24});
    QTest::touchEvent(&toggle, pad.get()).release(0, {60, 24});
    CHECK(!toggle.control().on());
    QTest::touchEvent(&toggle, screen.get()).press(0, {60, 24});
    QTest::touchEvent(&toggle, screen.get()).release(0, {60, 24});
    CHECK(toggle.control().on());
}

static void disabled()
{
    ControlWidget<ui::Toggle> toggle;
    toggle.control().label = "Continuous";
    toggle.resize(120, 48);
    const QImage enabled = toggle.grab().toImage();
    toggle.setEnabled(false);
    CHECK(toggle.grab().toImage() != enabled);
    CHECK(toggle.control().enabled); // the caller's own word is left
    toggle.setEnabled(true);
    CHECK(toggle.grab().toImage() == enabled);
}

// The first widget takes the user's decimal mark
static void comma()
{
    QLocale::setDefault(QLocale(QLocale::French, QLocale::France));
    KnobWidget knob(QStringLiteral("Gain"));
    knob.setValue(0.5);
    CHECK(knob.control().value.text().find(',') != std::string::npos);
}

static void gallery(const QString &directory)
{
    SurfaceWidget page;
    page.resize(560, 420);
    auto &knob = page.add<ui::RangeKnob>();
    knob.label = "Position";
    knob.hasSpread = true;
    knob.value.setValue(0.6);
    knob.setSpread(0.2);
    knob.setBounds({10, 10, 90, 130});
    auto &slider = page.add<ui::Slider>();
    slider.label = "Density";
    slider.value.setValue(0.4);
    slider.setBounds({120, 10, 300, 48});
    auto &toggle = page.add<ui::Toggle>();
    toggle.label = "Freeze";
    toggle.value.setValue(1);
    toggle.setBounds({430, 10, 120, 60});
    auto &fader = page.add<ui::Fader>();
    fader.label = "Gain";
    fader.vertical = true;
    fader.showValue = true;
    fader.value.setValue(0.7);
    fader.setBounds({120, 70, 60, 160});
    auto &stepper = page.add<ui::Stepper>();
    stepper.label = "Voices";
    stepper.value.setValue(0.5);
    stepper.setBounds({190, 70, 140, 56});
    auto &choice = page.add<ui::ChoiceMenu>();
    choice.label = "Mode";
    choice.choices = {"Time", "Ratio"};
    choice.setBounds({340, 80, 120, 56});
    auto &pad = page.add<ui::XYPad>();
    pad.label = "Window";
    pad.setBounds({190, 140, 140, 120});
    auto &adsr = page.add<ui::AdsrEditor>();
    adsr.label = "Envelope";
    adsr.setBounds({10, 270, 260, 130});
    auto &curve = page.add<ui::CurveEditor>();
    curve.label = "Curve";
    curve.setBounds({290, 270, 260, 130});
    auto &color = page.add<ui::ColorPicker>();
    color.label = "Colour";
    color.setBounds({340, 140, 120, 120});
    auto &meter = page.add<ui::Meter>();
    meter.label = "In";
    meter.value.setValue(0.8);
    meter.setBounds({470, 80, 30, 180});
    CHECK(page.grab().save(directory + QStringLiteral("/gallery.png")));
}

// The wheel over a control turns it, unless the page asked for the wheel to scroll
static void wheeling()
{
    coreui::ControlWidget<ui::Slider> w;
    w.resize(300, 48);
    w.show();
    w.control().value.setValue(0.5);
    const auto turn = [&w] {
        QWheelEvent e({150, 24}, w.mapToGlobal(QPointF(150, 24)), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&w, &e);
        return e.isAccepted();
    };
    CHECK(turn() && w.control().value.value() > 0.5);
    w.control().value.setValue(0.5);
    w.setWheelEnabled(false);
    CHECK(!turn() && w.control().value.value() == 0.5);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    comma();
    pxs::apply(app, pxs::graphite());
    painting();
    knob();
    given();
    others();
    touching();
    disabled();
    wheeling();
    if (argc > 1) gallery(QString::fromLocal8Bit(argv[1]));
    return failures == 0 ? 0 : 1;
}
