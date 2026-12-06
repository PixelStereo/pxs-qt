#pragma once

#include <QString>

class QWidget;

namespace pxs {

// What a view that shows numbers asks of an application that wants more from them (an animation, a MIDI learn, a link to another value): each
// field is handed over with the address of the number it shows. A view calls it for the fields that have an address, when it makes them, and
// does nothing without one. The widgets may go (a view that is made again): the binder keeps what it needs to notice that.
class FieldBinder {
public:
    virtual ~FieldBinder() = default;
    // `label` and `field` show the number at `address` (the label may be null)
    virtual void attach(QWidget *label, QWidget *field, const QString &address) = 0;
};

}
