// The ports to switch on and off, in a popup under the button that sums them up (MIDI connections, timecode outputs).
#pragma once
#include <pxs/devicemanager/Absent.h>
#include <pxs/devicemanager/Ports.h>

#include <QCheckBox>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace pxs::devicemanager::portpopup {

// Shown with show() once filled; it deletes itself when it closes
inline QFrame *make(QPushButton *button, const char *name)
{
    auto *popup = new QFrame(button, Qt::Popup);
    popup->setObjectName(QLatin1String(name));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    new QVBoxLayout(popup);
    return popup;
}

inline QCheckBox *box(const dev::Devices &devices, const Endpoint &port, bool on, const char *name)
{
    const bool missing = ports::missing(devices, port);
    auto *box = new QCheckBox(ports::describe(devices, port));
    box->setObjectName(QLatin1String(name));
    box->setChecked(on);
    if (missing) absent::mark(box);
    return box;
}

inline void show(QFrame *popup, QPushButton *button)
{
    popup->adjustSize();
    popup->move(button->mapToGlobal(QPoint(0, button->height())));
    popup->show();
}

} // namespace pxs::devicemanager::portpopup
