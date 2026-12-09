// The page of the DMX fixtures: a list of them, and for the selected one its circuits (Addresses), where it is patched (a DMX output, a universe
// and a start address, IN or OUT) and the universe it sends in, on the 512 channels, with its own circuits outlined.
#pragma once
#include "ListPage.h"

#include <vector>

namespace pxs::devicemanager {

class FixturePage : public ListPage
{
    Q_OBJECT
public:
    explicit FixturePage(Context &context);

protected:
    std::vector<Row> list() const override;
    quint64 create() override;
    void destroy(quint64 id) override;
    QWidget *inspect(quint64 id) override;
    QString signature(quint64 id) const override;
};

} // namespace pxs::devicemanager
