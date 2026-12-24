// A Qt application that every other one can see and drive over OSC and OSCQuery, and a short tour of what pxs gives it: the look,
// the fields, names that reset, presets with a fade, an oscillator. Every value has an address, so the screen, a message, a preset
// and an animation all move the same thing. The lamp is drawn on screen: no DMX is sent
#include <pxs/App.h>
#include <pxs/Bind.h>
#include <pxs/FoldBox.h>
#include <pxs/ResetLabel.h>
#include <pxs/SurfaceWidget.h>
#include <pxs/Theme.h>

#include <ColorPicker.h>
#include <SliderField.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

using pxs::core::Value;

constexpr const char *kWarm = "#ffc46b"; // theme: data (the lamp's own colour)

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    pxs::apply(qt, pxs::graphite()); // the look
    pxs::App app("Lights");
    auto &core = app.core();

    // As a message from outside would
    const auto set = [&app](const char *path, Value value) { app.tree().apply(path, {std::move(value)}); };

    QWidget window;
    window.setWindowTitle("Lights — pxs example");
    auto *column = new QVBoxLayout(&window);
    auto *lamp = new QLabel;
    lamp->setMinimumSize(320, 180);
    lamp->setAccessibleName("Lamp");
    column->addWidget(lamp, 1);
    auto *box = new pxs::FoldBox("Lamp"); // folds by its title, and remembers it
    auto *grid = new QGridLayout(box);
    column->addWidget(box);
    // A row: a name that brings its value back with a click, and the field
    int row = 0;
    const auto add = [&](const QString &name, QWidget *field, std::function<void()> reset) {
        grid->addWidget(new pxs::ResetLabel(name, std::move(reset)), row, 0);
        grid->addWidget(field, row++, 1);
        field->setAccessibleName(name);
    };

    // The widgets that exist already: one line each to give them an address
    auto *on = new QCheckBox;
    pxs::bindToggle(app.tree(), "/lamp/on", on);
    add("On", on, [&] { set("/lamp/on", Value(true)); });
    auto *level = new pxs::SliderField;
    level->setRange(0, 1);
    pxs::bindNumber(app.tree(), "/lamp/level", level);
    add("Level", level, [&] { set("/lamp/level", Value(0.8)); });
    auto *shape = new QComboBox;
    shape->addItems({"Round", "Square"});
    pxs::bindChoice(app.tree(), "/lamp/shape", shape);
    add("Shape", shape, [&] { set("/lamp/shape", Value(std::string("round"))); });
    auto *title = new QLineEdit;
    pxs::bindText(app.tree(), "/lamp/name", title);
    add("Name", title, [&] { set("/lamp/name", Value(std::string("Key light"))); });

    // Values of the application's own, shown by pxs fields: the value tells the field, the field tells the value
    auto &size = core.number("/lamp/size", 0.6, 0.2, 1);
    auto *dial = new pxs::coreui::KnobWidget;
    dial->control().value.setRange(0.2, 1);
    dial->control().value.defaultValue = 0.6;
    dial->setValue(size.value());
    size.onChange([dial](double v) { dial->setValue(v); });
    QObject::connect(dial, &pxs::coreui::KnobWidget::valueEdited, dial, [&](double v) { size = v; });
    add("Size", dial, [&] { set("/lamp/size", Value(0.6)); });
    auto &colour = core.text("/lamp/color", kWarm);
    auto *chip = new pxs::ColorChip(false);
    chip->setColor(QColor(kWarm));
    colour.onChange([chip](const std::string &v) { chip->setColor(pxs::ColorChip::parse(QString::fromStdString(v))); });
    QObject::connect(chip, &pxs::ColorChip::colorEdited, chip, [&](const QColor &c) { colour = c.name().toStdString(); });
    add("Colour", chip, [&] { set("/lamp/color", Value(std::string(kWarm))); });
    auto &x = core.number("/lamp/x", 0.5, 0, 1);
    auto &y = core.number("/lamp/y", 0.5, 0, 1);
    auto *pad = new pxs::coreui::ControlWidget<pxs::ui::XYPad>;
    pad->setSizeHint({160, 100});
    pxs::ui::XYPad &point = pad->control();
    const auto show = [&x, &y, &point, pad] {
        if (point.isEditing()) return;
        point.x.setValue(x.value());
        point.y.setValue(y.value());
        pad->update();
    };
    point.x.defaultValue = point.y.defaultValue = 0.5;
    show();
    x.onChange([show](double) { show(); });
    y.onChange([show](double) { show(); });
    point.onEdit = [&](pxs::ui::Edit) { x = point.x.value(); y = point.y.value(); };
    add("Position", pad, [&] { set("/lamp/x", Value(0.5)); set("/lamp/y", Value(0.5)); });

    // Presets (every value at once, faded back) and an oscillator: a line of pxs each
    auto *buttons = new QHBoxLayout;
    column->addLayout(buttons);
    auto *store = new QPushButton("Store");
    auto *recall = new QPushButton("Recall (2 s)");
    auto *breathe = new QPushButton("Breathe");
    breathe->setCheckable(true);
    for (QPushButton *button : {store, recall, breathe}) buttons->addWidget(button);
    QObject::connect(store, &QPushButton::clicked, store, [&] { core.store("look"); });
    QObject::connect(recall, &QPushButton::clicked, recall, [&] { core.recall("look", 2); });
    QObject::connect(breathe, &QPushButton::toggled, breathe, [&](bool run) {
        if (run) core.oscillate("/lamp/level", 4, 0.1, 1);
        else core.stopAnimation("/lamp/level");
    });
    pxs::bindAction(app.tree(), "/preset/store", store);
    pxs::bindAction(app.tree(), "/preset/recall", recall);

    set("/lamp/on", Value(true));
    set("/lamp/level", Value(0.8));
    set("/lamp/name", Value(std::string("Key light")));
    core.store("look");
    const bool serving = app.serve();
    auto *where = new QLabel(serving ? QStringLiteral("OSC UDP %1 · OSCQuery http://127.0.0.1:%2").arg(app.oscPort()).arg(app.httpPort())
                                     : QStringLiteral("Not on the network: the ports could not be opened."));
    where->setObjectName("caption");
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    column->addWidget(where);

    // The lamp, drawn from the values, at the pace of a screen
    QTimer frame;
    QObject::connect(&frame, &QTimer::timeout, lamp, [&] {
        QPixmap picture(lamp->size());
        picture.fill(pxs::current().canvas);
        QPainter p(&picture);
        p.setRenderHint(QPainter::Antialiasing);
        const double radius = lamp->height() * 0.3 * size.value();
        const QPointF at(radius + x.value() * (lamp->width() - 2 * radius), radius + (1 - y.value()) * (lamp->height() - 2 * radius));
        p.setPen(QPen(pxs::current().border, 1));
        p.setBrush(pxs::alpha(chip->color(), on->isChecked() ? qRound(255 * level->value()) : 0));
        const QRectF body(at - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius));
        if (shape->currentIndex() == 0) p.drawEllipse(body);
        else p.drawRect(body);
        p.setPen(pxs::current().muted);
        p.drawText(picture.rect().adjusted(8, 8, -8, -8), Qt::AlignLeft | Qt::AlignBottom, title->text());
        lamp->setPixmap(picture);
    });
    frame.start(33);
    window.resize(420, 720);
    window.show();
    on->setFocus();
    return qt.exec();
}
