#include <pxs/Theme.h>
#include <pxs/devicemanager/PortsPage.h>

#include <pxs/Status.h>

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace pxs::devicemanager {

namespace {

QString kindName(Kind kind) { return QString::fromLatin1(pxs::core::device::name(kind)); }

struct Use {
    const Device *device;
    Patch patch;
};

std::vector<Use> usesOf(const dev::Devices &devices, quint64 port)
{
    std::vector<Use> out;
    for (const Device *d : devices.all())
        for (const Patch &p : d->patches)
            if (p.endpoint == port) out.push_back({d, p});
    return out;
}

} // namespace

PortsPage::PortsPage(Context &context)
    : ListPage(context, std::nullopt, tr("No port yet.\nA device makes its port when it is connected to an address, a MIDI port or an audio device."))
{
    setAddable(false);
}

std::vector<ListPage::Row> PortsPage::list() const
{
    std::vector<Row> out;
    for (const Endpoint *e : m_context.devices.endpoints()) {
        const bool absent = ports::missing(m_context.devices, *e);
        out.push_back({e->id, qs(e->name), kindName(e->kind) + QStringLiteral(" · ") + ports::describe(m_context.devices, *e),
                       m_context.devices.endpointOnline(e->id), absent});
    }
    return out;
}

bool PortsPage::removable(quint64 id) const
{
    const Endpoint *e = m_context.devices.endpoint(id);
    return e && e->manual && e->kind != Kind::Dmx; // the DMX outputs are the DMX page's
}

void PortsPage::destroy(quint64 id)
{
    m_context.history.edit(tr("Remove Port"), [&] { m_context.devices.removeEndpoint(id); });
}

QString PortsPage::signature(quint64 id) const
{
    QString text;
    for (const Use &u : usesOf(m_context.devices, id))
        text += QStringLiteral("%1/%2/%3/%4;").arg(u.device->id).arg(int(u.patch.direction)).arg(u.patch.channel).arg(qs(u.device->name));
    return text;
}

bool PortsPage::unpatch(quint64 port, quint64 device, const Patch &patch)
{
    bool done = false;
    m_context.history.edit(patch.direction == Direction::In ? tr("Unpatch Input") : tr("Unpatch Output"), [&] {
        if (patch.endpoint != port) return;
        done = ports::disconnect(m_context.devices, device, patch);
    });
    refresh();
    return done;
}

void PortsPage::moveAllTo(quint64 from, quint64 to)
{
    m_context.history.edit(tr("Move Devices"), [&] { ports::moveAll(m_context.devices, from, to); });
    refresh();
}

QWidget *PortsPage::inspect(quint64 id)
{
    const Endpoint *e = m_context.devices.endpoint(id);
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    v->setSpacing(pxs::tokens::kSpaceL);
    if (!e) return page;
    auto *chips = new QHBoxLayout;
    chips->addWidget(chip(tr("Kind"), kindName(e->kind)));
    chips->addWidget(chip(tr("Where"), ports::describe(m_context.devices, *e)));
    chips->addStretch(1);
    v->addLayout(chips);
    auto *state = new QLabel(m_context.devices.endpointStatus(id));
    state->setObjectName(QStringLiteral("state"));
    v->addWidget(state);
    if (e->kind == Kind::Dmx) {
        auto *note = new QLabel(tr("A DMX output is set up on the DMX page."));
        note->setWordWrap(true);
        v->addWidget(note);
    } else if (!e->manual) {
        auto *note = new QLabel(tr("Found on the network: it cannot be edited."));
        note->setWordWrap(true);
        v->addWidget(note);
    }

    auto *heading = new QLabel(tr("Patched devices"));
    heading->setProperty("role", QStringLiteral("heading"));
    v->addWidget(heading);
    const std::vector<Use> uses = usesOf(m_context.devices, id);
    auto *table = new QTableWidget(int(uses.size()), 3);
    table->setObjectName(QStringLiteral("patched"));
    table->setHorizontalHeaderLabels({tr("Device"), tr("Direction"), tr("State")});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int r = 0; r < int(uses.size()); ++r) {
        table->setItem(r, 0, new QTableWidgetItem(qs(uses[size_t(r)].device->name)));
        table->setItem(r, 1, new QTableWidgetItem(uses[size_t(r)].patch.direction == Direction::In ? tr("IN") : tr("OUT")));
        table->setItem(r, 2, new QTableWidgetItem(m_context.devices.patchOnline(uses[size_t(r)].patch) ? tr("Online") : tr("Offline")));
    }
    v->addWidget(table);

    auto *buttons = new QHBoxLayout;
    auto *unpatchButton = new QPushButton(tr("Unpatch"));
    unpatchButton->setObjectName(QStringLiteral("unpatch"));
    unpatchButton->setToolTip(tr("The selected device is no longer patched on this port, in that direction. A port nothing is patched on goes"));
    unpatchButton->setEnabled(e->manual);
    buttons->addWidget(unpatchButton);
    buttons->addStretch(1);
    v->addLayout(buttons);
    std::vector<std::pair<quint64, Patch>> patched; // by id: the devices may be read again while the page is shown
    for (const Use &u : uses) patched.emplace_back(u.device->id, u.patch);
    connect(unpatchButton, &QPushButton::clicked, this, [this, id, table, patched = std::move(patched)] {
        const int row = table->currentRow();
        if (row < 0 || row >= int(patched.size())) return;
        unpatch(id, patched[size_t(row)].first, patched[size_t(row)].second);
    });

    // Everything on this port goes to another of the same kind
    if (e->manual && e->kind != Kind::Dmx && !uses.empty()) {
        auto *move = new QHBoxLayout;
        auto *target = new QComboBox;
        target->setObjectName(QStringLiteral("moveTarget"));
        for (const Endpoint *other : m_context.devices.endpoints())
            if (other->id != id && other->kind == e->kind && other->manual) target->addItem(ports::describe(m_context.devices, *other), qulonglong(other->id));
        auto *go = new QPushButton(tr("Move all"));
        go->setObjectName(QStringLiteral("moveAll"));
        go->setEnabled(target->count() > 0);
        move->addWidget(new QLabel(tr("Take every device to")));
        move->addWidget(target, 1);
        move->addWidget(go);
        v->addLayout(move);
        connect(go, &QPushButton::clicked, this, [this, id, target] {
            if (target->currentData().isValid()) moveAllTo(id, target->currentData().toULongLong());
        });
    }
    v->addStretch(1);
    return page;
}

} // namespace pxs::devicemanager
