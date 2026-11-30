#include "ColorPicker.h"
#include "Fields.h"
#include "pxs/FoldBox.h"

#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QSettings>
#include <QVBoxLayout>
#include <cstdio>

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
    // The number fields keep a value within their range and say how wide they want to be
    {
        NumberBox number;
        number.setRange(-1, 1);
        number.setDecimals(2);
        number.setValue(5);
        CHECK(qAbs(number.value() - 1) < 1e-9);
        CHECK(number.sizeHint().width() >= 36);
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
    ColorPicker picker(true);
    picker.setColor(QColor(10, 20, 30, 200));
    CHECK(picker.color() == QColor(10, 20, 30, 200)); // programmatic updates are exact and silent
    picker.show();
    app.processEvents();
    return failures ? 1 : 0;
}
