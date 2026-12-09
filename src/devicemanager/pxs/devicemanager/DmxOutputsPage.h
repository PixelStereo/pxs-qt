// The DMX outputs an application keeps in its devices, edited in the manager's frame: the list in the column on the left, the settings of
// the selected one on the right. For an application that sends its own DMX (the page has no grid to send by hand, and no sender): the
// outputs are the devices', read again whoever changes them (a project loaded, an undo), and each edit of the user is a step of the history.
#pragma once
#include <pxs/devicemanager/Context.h>
#include <pxs/devicemanager/DmxOutputs.h>

#include <QWidget>

namespace pxs::devicemanager {

class DmxOutputsPage : public QWidget
{
    Q_OBJECT
public:
    explicit DmxOutputsPage(Context &context, QWidget *parent = nullptr);

    DmxOutputs &outputs() { return *m_panel; } // the list and the form, for a host or a test
    void select(quint64 output);               // by its id; none when there is no such output

private:
    void load(); // the list from the devices

    Context &m_context;
    DmxOutputs *m_panel;
};

} // namespace pxs::devicemanager
