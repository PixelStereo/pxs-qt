// The addresses of a device made by hand, in a table: an OSC device's paths (a path, a tag and a range), a MIDI device's messages (a channel, a
// kind and a number), a DMX fixture's circuits (a channel in the fixture, on 8 or 16 bits). Edited, then applied: the device is changed as a whole,
// in one step to undo, or refused with the reason said under the table.
#pragma once
#include "Context.h"

#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class QTableWidget;

namespace pxs::devicemanager {

class Addresses : public QWidget
{
    Q_OBJECT
public:
    Addresses(Context &context, quint64 device, QWidget *parent = nullptr);

    // What the buttons do, for a host or a test
    void addRow();
    void removeSelected();
    bool apply();                     // false: refused, and the reason is on the page
    QTableWidget *table() const { return m_table; }
    QString problem() const;          // what apply() last refused
    void write(Device &device) const; // the addresses as the table says them
    // Another part of the device edited on the same page: applied with the table, in the same step to undo. The page is made again
    // once the device has changed, and what was typed there would be lost
    void applyWith(std::function<void(Device &)> also) { m_also = std::move(also); }

private:
    void fill();

    Context &m_context;
    quint64 m_device;
    QTableWidget *m_table;
    QLabel *m_problem;
    QPushButton *m_add, *m_remove, *m_apply;
    std::function<void(Device &)> m_also;
};

} // namespace pxs::devicemanager
