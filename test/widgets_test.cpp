#include <pxs/Speed.h>
#include <cmath>
#include <QKeyEvent>
#include <pxs/FoldBox.h>
#include <pxs/ValueFields.h>
#include "ColorPicker.h"
#include "Fields.h"
#include "pxs/FoldBox.h"
#include "pxs/RangeKnob.h"
#include "pxs/ResetLabel.h"
#include "pxs/RowWidgets.h"

#include <QApplication>
#include <QClipboard>
#include <QEnterEvent>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QVBoxLayout>
#include <cstdio>

using namespace pxs;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    // The settings of the test are its own (the fold state is kept in them): on every platform they are written and read back
    QCoreApplication::setOrganizationName(QStringLiteral("pxs-qt-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("widgets-test"));
    SliderField slider;
    slider.setRange(0, 1);
    slider.setDecimals(2);
    slider.setValue(.25);
    CHECK(qAbs(slider.value() - .25) < 1e-9);
    // A press on the bar jumps to that value and reports it; the field is being edited until the release
    {
        SliderField bar;
        bar.setRange(0, 100);
        bar.setDecimals(0);
        bar.resize(220, 20);
        bar.show();
        double reported = -1;
        QObject::connect(&bar, &SliderField::valueEdited, [&](double v) { reported = v; });
        const QPointF middle(30, 10); // inside the bar whatever width the number field takes (the font decides it)
        QMouseEvent press(QEvent::MouseButtonPress, middle, bar.mapToGlobal(middle), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&bar, &press);
        CHECK(bar.isEditing());
        CHECK(reported > 0 && reported < 100); // not an end: the press landed on the bar, and the value follows it
        QMouseEvent release(QEvent::MouseButtonRelease, middle, bar.mapToGlobal(middle), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&bar, &release);
        CHECK(!bar.isEditing());
    }
    {
        SliderField cutoff;
        cutoff.setRange(20., 20000.);
        cutoff.setDisplayScale(pxs::core::tree::DisplayScale::Logarithmic);
        cutoff.setSuffix(QStringLiteral(" Hz"));
        cutoff.setDecimals(0);
        cutoff.resize(320, 20);
        cutoff.show();
        auto *number = cutoff.findChild<QDoubleSpinBox *>();
        CHECK(number);
        const double trackWidth = cutoff.width() - number->width() - 4.;
        const QPointF midpoint(trackWidth * 0.5, 10.);
        QMouseEvent press(QEvent::MouseButtonPress, midpoint, cutoff.mapToGlobal(midpoint),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&cutoff, &press);
        CHECK(cutoff.value() == 632.);
        number->setValue(1000.);
        CHECK(cutoff.value() == 1000.);
    }
    // The number fields keep a value within their range and say how wide they want to be
    {
        NumberBox number;
        number.setRange(-1, 1);
        number.setDecimals(2);
        number.setValue(5);
        CHECK(qAbs(number.value() - 1) < 1e-9);
        CHECK(number.sizeHint().width() >= 36);
        // It follows the value while the cursor is in it, but not over what is being typed; what was selected stays so
        int said = 0;
        QWidget host;
        auto *live = new NumberBox(&host);
        live->setRange(-1000, 1000);
        live->setDecimals(1);
        live->setKeyboardTracking(false);
        host.show();
        host.activateWindow();
        live->setFocus();
        app.processEvents();
        auto *text = live->findChild<QLineEdit *>();
        CHECK(live->hasFocus() && text);
        QObject::connect(live, &QDoubleSpinBox::valueChanged, [&said] { ++said; });
        live->selectAll();
        live->showValue(12.5);
        CHECK(live->value() == 12.5 && said == 0 && text->selectedText() == live->cleanText());
        text->setText(QStringLiteral("7")); // typed, not sent yet
        live->showValue(13);
        CHECK(text->text() == QStringLiteral("7") && live->value() == 12.5);
        IntBox whole;
        whole.setRange(0, 10);
        whole.setValue(-4);
        CHECK(whole.value() == 0);
        RangeField range;
        range.setRange(0, 10);
        range.setValues(2, 8);
        CHECK(range.low() == 2 && range.high() == 8);
    }
    // A FoldBox folds to its title row, a click on the title opens it again, and the state is kept under its title
    {
        QWidget host;
        auto *column = new QVBoxLayout(&host);
        const QString title = QStringLiteral("Fold test section");
        QSettings().remove(QStringLiteral("fold/") + title);
        auto *box = new pxs::FoldBox(title);
        column->addWidget(box);
        auto *inside = new QVBoxLayout(box);
        inside->addWidget(new QLabel(QStringLiteral("first row")));
        inside->addWidget(new QLabel(QStringLiteral("second row")));
        host.resize(300, 300);
        host.show();
        app.processEvents();
        const int open = box->height();
        CHECK(!box->folded() && open > 40);
        box->setFolded(true);
        app.processEvents();
        CHECK(box->folded() && box->height() < open && box->maximumHeight() == box->minimumHeight());
        const QPointF onTitle(10, 4);
        QMouseEvent press(QEvent::MouseButtonPress, onTitle, box->mapToGlobal(onTitle), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(box, &press);
        app.processEvents();
        CHECK(!box->folded() && box->height() == open);
        CHECK(!QSettings().value(QStringLiteral("fold/") + title, true).toBool());
        box->setFolded(true);
        QSettings().setValue(QStringLiteral("fold/") + title, true);
        pxs::FoldBox again(title, false);
        CHECK(again.folded());
        QSettings().remove(QStringLiteral("fold/") + title);
    }
    // A RangeKnob: a drag up raises the value, Alt + drag moves the spread, a double-click goes back to the default
    {
        pxs::RangeKnob knob(QStringLiteral("Position"));
        knob.setRange(0, 1);
        knob.setDefault(0.5);
        knob.setSpreadEnabled(true);
        knob.setValue(0.5);
        knob.resize(knob.sizeHint());
        knob.show();
        app.processEvents();
        double value = -1, spread = -1;
        QObject::connect(&knob, &pxs::RangeKnob::valueEdited, [&](double v) { value = v; });
        QObject::connect(&knob, &pxs::RangeKnob::spreadEdited, [&](double v) { spread = v; });
        const QPointF on(knob.width() / 2., knob.height() / 2. - 4);
        const auto send = [&](QEvent::Type type, QPointF at, Qt::KeyboardModifiers mods) {
            QMouseEvent ev(type, at, knob.mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
            QApplication::sendEvent(&knob, &ev);
        };
        send(QEvent::MouseButtonPress, on, Qt::NoModifier);
        send(QEvent::MouseMove, on - QPointF(0, 30), Qt::NoModifier);
        send(QEvent::MouseButtonRelease, on - QPointF(0, 30), Qt::NoModifier);
        CHECK(value > 0.6 && qAbs(knob.value() - value) < 1e-9);
        send(QEvent::MouseButtonPress, on, Qt::AltModifier);
        send(QEvent::MouseMove, on - QPointF(0, 15), Qt::AltModifier);
        send(QEvent::MouseButtonRelease, on - QPointF(0, 15), Qt::AltModifier);
        CHECK(spread > 0.05 && qAbs(knob.spread() - spread) < 1e-9);
        QMouseEvent dbl(QEvent::MouseButtonDblClick, on, knob.mapToGlobal(on), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&knob, &dbl);
        CHECK(qAbs(knob.value() - 0.5) < 1e-9);
        knob.setValue(7); // clamped, and silent
        CHECK(knob.value() == 1.);
    }
    ColorPicker picker(true);
    picker.setColor(QColor(10, 20, 30, 200));
    CHECK(picker.color() == QColor(10, 20, 30, 200)); // programmatic updates are exact and silent
    picker.show();
    app.processEvents();
    // A parameter's name: a click puts its default back; with no reset it is a plain label
    {
        int resets = 0;
        pxs::ResetLabel name(QStringLiteral("Gain"), [&] { ++resets; });
        const QPointF at(2, 2);
        QMouseEvent click(QEvent::MouseButtonPress, at, name.mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&name, &click);
        CHECK(resets == 1);
        QMouseEvent right(QEvent::MouseButtonPress, at, name.mapToGlobal(at), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QApplication::sendEvent(&name, &right);
        CHECK(resets == 1);
        pxs::ResetLabel plain(QStringLiteral("Gain"));
        QApplication::sendEvent(&plain, &click);
        CHECK(plain.toolTip().isEmpty());
    }
    // The widgets of a tree's rows: made for the rows on screen, once, and the wheel over one scrolls the tree
    {
        const auto settle = [] { for (int i = 0; i < 6; ++i) QApplication::processEvents(); };
        QTreeWidget tree;
        tree.setColumnCount(2);
        const auto fill = [&tree] {
            for (int i = 0; i < 300; ++i) new QTreeWidgetItem(&tree, {QString::number(i), QStringLiteral("text")});
        };
        fill();
        int asked = 0;
        pxs::RowWidgets rows(tree, 1, [&asked](QTreeWidgetItem *item) -> QWidget * {
            ++asked;
            if (item->text(0).toInt() % 50 == 7) return nullptr; // a row with none is not asked again
            return new QSpinBox;
        });
        tree.resize(300, 200);
        tree.show();
        settle();
        const int first = asked;
        CHECK(first > 0 && first < 60);
        CHECK(tree.itemWidget(tree.topLevelItem(0), 1) && tree.topLevelItem(0)->text(1).isEmpty());
        CHECK(!tree.itemWidget(tree.topLevelItem(250), 1));
        settle();
        CHECK(asked == first);
        QScrollBar *bar = tree.verticalScrollBar();
        // The rows are taller with their widgets: the end is reached by scrolling again, as a user does
        for (int i = 0; i < 6; ++i) {
            bar->setValue(bar->maximum());
            settle();
        }
        CHECK(asked > first && tree.itemWidget(tree.topLevelItem(299), 1));
        // The wheel scrolls; the spin box keeps its value
        bar->setValue(0);
        settle();
        auto *spin = qobject_cast<QSpinBox *>(tree.itemWidget(tree.topLevelItem(0), 1));
        CHECK(spin);
        if (spin) {
            const int value = spin->value();
            QWheelEvent wheel(QPointF(3, 3), spin->mapToGlobal(QPointF(3, 3)), QPoint(0, -40), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(spin, &wheel);
            CHECK(bar->value() > 0 && spin->value() == value);
        }
        // Rows hidden without a signal: asked when told
        bar->setValue(0);
        settle();
        for (int i = 0; i < 100; ++i) tree.topLevelItem(i)->setHidden(true);
        tree.doItemsLayout();
        bar->setValue(0);
        rows.schedule();
        settle();
        CHECK(tree.itemWidget(tree.topLevelItem(100), 1));
        // Emptied and filled again: the new rows are asked
        tree.clear();
        const int before = asked;
        fill();
        bar->setValue(0);
        settle();
        CHECK(asked > before && tree.itemWidget(tree.topLevelItem(0), 1));
    }
    // A ColorChip: its color is copied and pasted as #RRGGBB, #RRGGBBAA when it is not opaque; a paste is one edit
    {
        CHECK(ColorChip::parse(QStringLiteral("#FF000080")) == QColor(255, 0, 0, 128)); // the alpha last, as OSC writes it
        CHECK(ColorChip::parse(QStringLiteral("00ff00")) == QColor(0, 255, 0));
        CHECK(!ColorChip::parse(QStringLiteral("red")).isValid() && !ColorChip::parse(QStringLiteral("#12345")).isValid());
        QWidget window;
        ColorChip from(true, &window), to(true, &window), opaque(false, &window), locked(true, &window);
        window.resize(300, 100);
        window.show();
        window.activateWindow();
        from.setColor(QColor(10, 20, 30, 40));
        int edits = 0;
        QObject::connect(&to, &ColorChip::colorEdited, [&] { ++edits; });
        const auto keys = [&](QWidget *on, QKeySequence::StandardKey standard) {
            const QKeyCombination k = QKeySequence(standard)[0];
            QKeyEvent press(QEvent::KeyPress, k.key(), k.keyboardModifiers());
            QApplication::sendEvent(on, &press);
        };
        keys(&from, QKeySequence::Copy);
        CHECK(QGuiApplication::clipboard()->text() == QStringLiteral("#0A141E28"));
        keys(&to, QKeySequence::Paste);
        CHECK(to.color() == from.color() && edits == 1);
        keys(&to, QKeySequence::Paste);
        CHECK(edits == 1); // the same color again changes nothing
        CHECK(opaque.paste() && opaque.color() == QColor(10, 20, 30));
        QGuiApplication::clipboard()->setText(QStringLiteral("#336699"));
        locked.setReadOnly(true);
        CHECK(!locked.paste() && locked.color() == QColor(Qt::white));
        // The pointer over it is enough, the focus staying where it is
        QWidget other(&window);
        other.setFocusPolicy(Qt::StrongFocus);
        other.show();
        other.setFocus();
        QEnterEvent enter(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
        QApplication::sendEvent(&to, &enter);
        keys(&other, QKeySequence::Paste);
        CHECK(to.color() == QColor(0x33, 0x66, 0x99) && edits == 2);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&to, &leave);
        QGuiApplication::clipboard()->setText(QStringLiteral("#000000"));
        keys(&other, QKeySequence::Paste);
        CHECK(edits == 2);
    }
    // Without a mouse: Tab reaches them, the keyboard works them
    {
        pxs::widgets::XYPad pad;
        CHECK(pad.focusPolicy() & Qt::TabFocus);
        pad.setPosition(0.5, 0.5);
        QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier), up(QEvent::KeyPress, Qt::Key_Up, Qt::ShiftModifier);
        QApplication::sendEvent(&pad, &right);
        QApplication::sendEvent(&pad, &up);
        CHECK(std::abs(pad.x() - 0.51) < 1e-9 && std::abs(pad.y() - 0.6) < 1e-9);
        pxs::FoldBox fold(QStringLiteral("Keys"));
        CHECK(fold.focusPolicy() & Qt::TabFocus);
        fold.show();
        fold.activateWindow();
        fold.setFocus();
        QApplication::processEvents();
        const bool was = fold.folded();
        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(&fold, &space);
        CHECK(fold.folded() != was);
        QApplication::sendEvent(&fold, &space); // as it was: the fold is kept between runs
        CHECK(fold.folded() == was);
    }
    // Told another range or fewer decimals, a field shows its value within them and says nothing: nobody edited it
    {
        SliderField bar;
        bar.setRange(0, 100);
        bar.setDecimals(1);
        bar.setValue(80.5);
        RangeField span;
        span.setRange(0, 100);
        span.setValues(20, 80);
        RangeKnob knob(QStringLiteral("Knob"));
        knob.setRange(0, 100);
        knob.setValue(80);
        int edits = 0;
        QObject::connect(&bar, &SliderField::valueEdited, [&] { ++edits; });
        QObject::connect(&bar, &SliderField::editingFinished, [&] { ++edits; });
        QObject::connect(&span, &RangeField::edited, [&] { ++edits; });
        QObject::connect(&span, &RangeField::editingFinished, [&] { ++edits; });
        QObject::connect(&knob, &RangeKnob::valueEdited, [&] { ++edits; });
        bar.setDecimals(0);
        bar.setRange(0, 50);
        span.setRange(30, 50);
        knob.setRange(0, 50);
        CHECK(edits == 0);
        CHECK(bar.value() == 50 && span.low() == 30 && span.high() == 50 && knob.value() == 50);
        // A low end typed past the high one stops there, and the field shows it
        span.setRange(0, 100);
        span.setValues(20, 60);
        auto *low = span.findChildren<QDoubleSpinBox *>().front();
        low->setValue(90);
        CHECK(span.low() == 60 && low->value() == 60);
    }
    const auto mouse = [](QWidget &w, QEvent::Type type, QPointF at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        const auto held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent e(type, at, w.mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, keys);
        QApplication::sendEvent(&w, &e);
    };
    // Alt+Shift: ten times finer than the cursor, however many moves the drag is made of. Without it again, the value is under the cursor.
    // Shift alone: ten times faster, as pxs-core's own controls
    const Qt::KeyboardModifiers slow = Qt::ShiftModifier | Qt::AltModifier;
    CHECK(pxs::speed(Qt::NoModifier) == 1 && pxs::speed(Qt::AltModifier) == 1 && pxs::speed(Qt::ShiftModifier) == 10 && pxs::speed(slow) == .1);
    {
        SliderField bar;
        bar.setRange(0, 100);
        bar.setDecimals(2);
        bar.resize(420, 20);
        bar.show();
        const double width = bar.width() - bar.findChild<QDoubleSpinBox *>()->width() - 4., at = std::round(width * .3);
        mouse(bar, QEvent::MouseButtonPress, {at, 10});
        const double from = bar.value();
        for (int dx = 1; dx <= 100; ++dx) mouse(bar, QEvent::MouseMove, {at + dx, 10}, slow);
        const double moved = (bar.value() - from) / 100 * width; // in pixels of the bar
        CHECK(moved > 9 && moved < 11);
        mouse(bar, QEvent::MouseMove, {at + 100, 10});
        CHECK(qAbs((bar.value() - from) / 100 * width - 100) < 1);
        mouse(bar, QEvent::MouseButtonRelease, {at + 100, 10});
        // The number alone, and a knob: pressing Shift on the way does not take the value back
        bar.setNumberOnly(true);
        bar.setValue(20);
        mouse(bar, QEvent::MouseButtonPress, {50, 10});
        mouse(bar, QEvent::MouseMove, {130, 10}); // half of the range
        CHECK(qAbs(bar.value() - 70) < .1);
        mouse(bar, QEvent::MouseMove, {131, 10}, slow);
        CHECK(bar.value() > 70 && bar.value() < 70.5);
        const double before = bar.value();
        mouse(bar, QEvent::MouseMove, {129, 10}, Qt::ShiftModifier); // 20 px back
        CHECK(qAbs(before - bar.value() - 12.5) < .1);
        mouse(bar, QEvent::MouseButtonRelease, {131, 10});
        RangeKnob knob(QStringLiteral("Fine"));
        knob.resize(knob.sizeHint());
        knob.show();
        knob.setValue(.2);
        const QPointF dial = knob.rect().center();
        mouse(knob, QEvent::MouseButtonPress, dial);
        mouse(knob, QEvent::MouseMove, dial - QPointF(0, 75));
        CHECK(qAbs(knob.value() - .7) < .01);
        mouse(knob, QEvent::MouseMove, dial - QPointF(0, 76), slow);
        CHECK(knob.value() > .7 && knob.value() < .71);
        mouse(knob, QEvent::MouseMove, dial - QPointF(0, 70), Qt::ShiftModifier);
        CHECK(qAbs(knob.value() - .3) < .02);
        mouse(knob, QEvent::MouseButtonRelease, dial - QPointF(0, 76));
    }
    // A range closed on itself opens again by either side
    {
        RangeField span;
        span.setRange(0, 100);
        span.resize(420, 20);
        span.show();
        const auto fields = span.findChildren<QDoubleSpinBox *>();
        const double left = fields.front()->width() + 4., right = span.width() - fields.back()->width() - 4.;
        span.setValues(0, 0);
        mouse(span, QEvent::MouseButtonPress, {left + 2, 10});
        mouse(span, QEvent::MouseMove, {(left + right) / 2, 10});
        mouse(span, QEvent::MouseButtonRelease, {(left + right) / 2, 10});
        CHECK(span.low() == 0 && qAbs(span.high() - 50) < 1);
        span.setValues(100, 100);
        mouse(span, QEvent::MouseButtonPress, {right - 2, 10});
        mouse(span, QEvent::MouseMove, {(left + right) / 2, 10});
        mouse(span, QEvent::MouseButtonRelease, {(left + right) / 2, 10});
        CHECK(span.high() == 100 && qAbs(span.low() - 50) < 1);
    }
    // The wheel taken down to black and up again: the color that was chosen comes back
    {
        ColorPicker wheel(false);
        wheel.setView(ColorPicker::Wheel);
        wheel.setColor(QColor::fromHsv(200, 255, 255));
        wheel.resize(260, 200);
        wheel.show();
        QWidget *ring = nullptr;
        for (QWidget *w : wheel.findChildren<QWidget *>())
            if (w->width() == w->height() && w->width() > 60 && w->isVisible()) ring = w;
        CHECK(ring);
        if (ring) {
            const double c = ring->width() / 2.;
            mouse(*ring, QEvent::MouseButtonPress, {c, c});
            mouse(*ring, QEvent::MouseMove, {c + 15, ring->height() - 1.}); // below the square: black
            mouse(*ring, QEvent::MouseButtonRelease, {c + 15, ring->height() - 1.});
            CHECK(wheel.color() == QColor(Qt::black));
            wheel.setView(ColorPicker::HSV);
            const auto fields = wheel.findChildren<SliderField *>();
            CHECK(fields.size() >= 3 && fields[1]->value() > 60 && fields[0]->value() == 200);
        }
    }
    return failures ? 1 : 0;
}
