// The ports, as the transport has them: every endpoint of every kind, with the devices patched on it IN and OUT. Nobody makes a port here (a
// device is connected to an address, a port of the machine or an audio device, and the port is made for it); the page is where to see what is
// on a port, to unpatch one device, to take every device to another port of the same kind, or to remove a port made by hand.
#pragma once
#include "ListPage.h"

#include <vector>

namespace pxs::devicemanager {

class PortsPage : public ListPage
{
    Q_OBJECT
public:
    explicit PortsPage(Context &context);

    // What the buttons of the page do, for a host or a test. Each is one step to undo
    bool unpatch(quint64 port, quint64 device, const Patch &patch);
    void moveAllTo(quint64 from, quint64 to);

protected:
    std::vector<Row> list() const override;
    quint64 create() override { return 0; }
    void destroy(quint64 id) override;
    QWidget *inspect(quint64 id) override;
    QString signature(quint64 id) const override;
    bool removable(quint64 id) const override;
};

} // namespace pxs::devicemanager
