// A Qt application that every other one can see and drive over OSC and OSCQuery: two widgets, exposed by their address.
#include <pxs/App.h>
#include <pxs/Bind.h>

#include <SliderField.h>

#include <QApplication>
#include <QCheckBox>
#include <QVBoxLayout>
#include <QWidget>

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    pxs::App app("Lights");
    pxs::SliderField level;
    level.setRange(0, 1);
    QCheckBox on("On");
    pxs::bindNumber(app.tree(), "/mix/level", &level);
    pxs::bindToggle(app.tree(), "/mix/on", &on);
    app.serve();
    QWidget window;
    auto *column = new QVBoxLayout(&window);
    column->addWidget(&level);
    column->addWidget(&on);
    window.show();
    return qt.exec();
}
