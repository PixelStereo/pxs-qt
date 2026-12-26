#include <pxs/Theme.h>
#include <pxs/devicemanager/Fixtures.h>

#include <pxs/devicemanager/Absent.h>
#include <pxs/devicemanager/Addresses.h>
#include <pxs/devicemanager/Ports.h>

#include <pxs/Status.h>

#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <utility>

namespace pxs::devicemanager {

namespace {

constexpr int kDirection = 0, kOutput = 1, kUniverse = 2, kStart = 3, kState = 4;

std::vector<const Endpoint *> dmxOutputs(const dev::Devices &devices)
{
    std::vector<const Endpoint *> out;
    for (const Endpoint *e : devices.endpoints())
        if (e->kind == Kind::Dmx) out.push_back(e);
    return out;
}

// The patches of a fixture, as a table: edited, then applied with the circuits
class Patches : public QWidget
{
public:
    Patches(Context &context, quint64 device, QWidget *parent = nullptr) : QWidget(parent), m_context(context), m_device(device)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        m_table = new QTableWidget(0, 5);
        m_table->setObjectName(QStringLiteral("patches"));
        m_table->setHorizontalHeaderLabels({tr("Direction"), tr("DMX output"), tr("Universe"), tr("Start"), tr("State")});
        m_table->verticalHeader()->hide();
        m_table->horizontalHeader()->setStretchLastSection(true);
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setMinimumHeight(110);
        v->addWidget(m_table);
        m_problem = new QLabel;
        m_problem->setObjectName(QStringLiteral("patchProblem"));
        m_problem->setWordWrap(true);
        m_problem->setProperty("role", QStringLiteral("bad"));
        m_problem->hide();
        v->addWidget(m_problem);
        auto *row = new QHBoxLayout;
        auto *add = new QPushButton(tr("Add patch"));
        add->setObjectName(QStringLiteral("addPatch"));
        auto *remove = new QPushButton(tr("Remove patch"));
        remove->setObjectName(QStringLiteral("removePatch"));
        auto *apply = new QPushButton(tr("Apply"));
        apply->setObjectName(QStringLiteral("applyPatches"));
        row->addWidget(add);
        row->addWidget(remove);
        row->addStretch(1);
        row->addWidget(apply);
        v->addLayout(row);
        connect(add, &QPushButton::clicked, this, [this] { addRow(Patch{}); });
        connect(remove, &QPushButton::clicked, this, [this] {
            if (m_table->currentRow() >= 0) m_table->removeRow(m_table->currentRow());
        });
        connect(apply, &QPushButton::clicked, this, [this] { this->apply(); });
        if (const Device *d = m_context.devices.find(device))
            for (const Patch &p : d->patches) addRow(p);
    }

    bool apply()
    {
        const Device *held = m_context.devices.find(m_device);
        if (!held || !held->manual) return false;
        Device d = *held;
        write(d);
        if (m_also) m_also(d);
        const std::string invalid = d.validate();
        const QString refused = m_context.devices.patchProblem(d);
        if (!invalid.empty() || !refused.isEmpty()) {
            m_problem->setText(refused.isEmpty() ? qs(invalid) : refused);
            m_problem->show();
            return false;
        }
        m_problem->hide();
        bool done = false;
        m_context.history.edit(tr("Edit Device"), [&] { done = m_context.devices.set(d); });
        return done;
    }

    void write(Device &d) const // the patches as the table says them
    {
        d.patches.clear();
        for (int r = 0; r < m_table->rowCount(); ++r) {
            auto *direction = qobject_cast<QComboBox *>(m_table->cellWidget(r, kDirection));
            auto *output = qobject_cast<QComboBox *>(m_table->cellWidget(r, kOutput));
            auto *universe = qobject_cast<QSpinBox *>(m_table->cellWidget(r, kUniverse));
            auto *start = qobject_cast<QSpinBox *>(m_table->cellWidget(r, kStart));
            if (!direction || !output || !universe || !start || output->currentData().isNull()) continue;
            Patch p;
            p.endpoint = output->currentData().toULongLong();
            p.direction = direction->currentData().toInt() ? Direction::Out : Direction::In;
            p.universe = universe->value();
            p.start = start->value();
            d.patches.push_back(p);
        }
    }
    void applyWith(std::function<void(Device &)> also) { m_also = std::move(also); } // as Addresses

    void addRow(const Patch &patch)
    {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto *direction = new QComboBox;
        direction->addItem(tr("OUT"), 1);
        direction->addItem(tr("IN"), 0);
        direction->setCurrentIndex(patch.direction == Direction::Out ? 0 : 1);
        auto *output = new QComboBox;
        for (const Endpoint *e : dmxOutputs(m_context.devices)) output->addItem(qs(e->name), qulonglong(e->id));
        int at = output->findData(qulonglong(patch.endpoint));
        if (at < 0 && patch.endpoint) { // removed: said so, and kept until another one is chosen
            output->addItem(tr("Removed output"), qulonglong(patch.endpoint));
            absent::mark(output, at = output->count() - 1);
        }
        if (at >= 0) output->setCurrentIndex(at);
        absent::follow(output);
        auto *universe = new QSpinBox;
        const auto range = [this, output, universe] { // the protocol's own numbers: Art-Net from 0, sACN from 1
            const quint64 id = dev::Devices::outputOf(output->currentData().toULongLong());
            bool sacn = false;
            for (const auto &o : m_context.devices.dmxOutputs()) sacn = sacn || (o.id == id && o.sacn());
            universe->setRange(sacn ? 1 : 0, sacn ? 63999 : 32767);
        };
        range();
        universe->setValue(patch.universe);
        QObject::connect(output, &QComboBox::currentIndexChanged, universe, range);
        auto *start = new QSpinBox;
        start->setRange(1, pxs::core::device::kChannelCount);
        start->setValue(patch.start);
        m_table->setCellWidget(row, kDirection, direction);
        m_table->setCellWidget(row, kOutput, output);
        m_table->setCellWidget(row, kUniverse, universe);
        m_table->setCellWidget(row, kStart, start);
        const bool online = patch.endpoint && m_context.devices.patchOnline(patch);
        m_table->setItem(row, kState, new QTableWidgetItem(patch.endpoint ? (online ? tr("Online") : tr("Offline")) : tr("New")));
        m_table->item(row, kState)->setFlags(Qt::ItemIsEnabled);
    }

    QTableWidget *table() const { return m_table; }

private:
    Context &m_context;
    quint64 m_device;
    QTableWidget *m_table;
    QLabel *m_problem;
    std::function<void(Device &)> m_also;
};

// The universe the fixture sends in: one choice per (output, universe) it is patched on, and the channels as they are taken there
class UniverseView : public QWidget
{
public:
    UniverseView(Context &context, quint64 device, QWidget *parent = nullptr) : QWidget(parent), m_context(context), m_device(device)
    {
        auto *v = new QVBoxLayout(this);
        v->setContentsMargins(0, 0, 0, 0);
        m_choice = new QComboBox;
        m_choice->setObjectName(QStringLiteral("universeChoice"));
        m_map = new pxs::UniverseMap;
        m_count = new QLabel;
        m_count->setObjectName(QStringLiteral("universeCount"));
        v->addWidget(m_choice);
        v->addWidget(m_map);
        v->addWidget(m_count);
        if (const Device *d = m_context.devices.find(device))
            for (const Patch &p : d->patches) {
                const Endpoint *e = m_context.devices.endpoint(p.endpoint);
                if (!e || p.direction != Direction::Out) continue;
                const auto key = std::make_pair(p.endpoint, p.universe);
                if (m_choice->findData(qulonglong(key.first * 100000 + quint64(key.second))) >= 0) continue;
                m_choice->addItem(tr("U%1 · %2").arg(p.universe).arg(qs(e->name)), qulonglong(key.first * 100000 + quint64(key.second)));
            }
        connect(m_choice, &QComboBox::currentIndexChanged, this, [this] { showMap(); });
        showMap();
    }

private:
    void showMap()
    {
        if (m_choice->count() == 0) {
            m_count->setText(tr("Not patched on an output"));
            m_map->setChannels({}, {});
            m_choice->hide();
            return;
        }
        const quint64 code = m_choice->currentData().toULongLong();
        const quint64 output = code / 100000;
        const int universe = int(code % 100000);
        std::vector<int> owners(512, -1);
        std::vector<bool> clashes(512, false);
        int group = 0, own = -1;
        for (const Device *x : m_context.devices.all()) {
            if (x->kind != Kind::Dmx) continue;
            bool here = false;
            for (const Patch &p : x->patches) {
                if (p.endpoint != output || p.universe != universe || p.direction != Direction::Out) continue;
                here = true;
                for (const auto &a : x->addresses) {
                    const auto [first, width] = pxs::core::device::dmxChannels(*x, p, a);
                    for (int c = first; c && c < first + width && c <= 512; ++c) {
                        if (owners[std::size_t(c - 1)] >= 0) clashes[std::size_t(c - 1)] = true;
                        owners[std::size_t(c - 1)] = group;
                    }
                }
            }
            if (here) {
                if (x->id == m_device) own = group;
                ++group;
            }
        }
        m_map->setChannels(owners, clashes);
        m_map->setHighlight(own);
        int used = 0;
        for (const int o : owners) used += o >= 0 ? 1 : 0;
        m_count->setText(tr("%1 / 512 channels used · universe %2").arg(used).arg(universe));
    }

    Context &m_context;
    quint64 m_device;
    QComboBox *m_choice;
    pxs::UniverseMap *m_map;
    QLabel *m_count;
};

QString where(const dev::Devices &devices, const Device &d, bool &absent)
{
    for (const Patch &p : d.patches) {
        if (p.direction != Direction::Out) continue;
        const Endpoint *e = devices.endpoint(p.endpoint);
        if (!e) continue;
        const int last = std::max(p.start, p.start + std::max(d.footprint(), 1) - 1);
        absent = false;
        return QObject::tr("%1 · universe %2 · channels %3–%4").arg(qs(e->name)).arg(p.universe).arg(p.start).arg(last);
    }
    return QObject::tr("Not patched on an output");
}

} // namespace

FixturePage::FixturePage(Context &context)
    : ListPage(context, Kind::Dmx, tr("No DMX fixture yet.\nPress + to make one: give it circuits, then patch it on a DMX output."))
{
}

std::vector<ListPage::Row> FixturePage::list() const
{
    return deviceRows(Kind::Dmx, [this](const Device &d, bool &absent) { return where(m_context.devices, d, absent); });
}

quint64 FixturePage::create()
{
    quint64 id = 0;
    m_context.history.edit(tr("New Device"), [&] {
        auto device = pxs::core::device::defaultDevice(Kind::Dmx);
        if (!device) return;
        const auto outputs = dmxOutputs(m_context.devices);
        if (!outputs.empty()) {
            Patch p;
            p.endpoint = outputs.front()->id;
            p.direction = Direction::Out;
            device->patches = {p};
        }
        id = m_context.devices.add(*device);
    });
    return id;
}

void FixturePage::destroy(quint64 id)
{
    m_context.history.edit(tr("Remove Device"), [&] { m_context.devices.remove(id); });
}

QString FixturePage::signature(quint64 id) const
{
    const Device *d = m_context.devices.find(id);
    return d ? qs(pxs::core::device::toJson(*d)) : QString();
}

QWidget *FixturePage::inspect(quint64 id)
{
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    v->setSpacing(pxs::tokens::kSpaceL);
    auto *form = new QFormLayout;
    nameField(form, [this, id] { return m_context.devices.nameOf(id); }, [this, id](const QString &name) { renameDevice(id, name); });
    stateRow(form, id);
    v->addLayout(form);
    auto *circuits = new QLabel(tr("Circuits"));
    circuits->setProperty("role", QStringLiteral("heading"));
    v->addWidget(circuits);
    auto *addresses = new Addresses(m_context, id);
    v->addWidget(addresses);
    auto *patched = new QLabel(tr("Patches"));
    patched->setProperty("role", QStringLiteral("heading"));
    v->addWidget(patched);
    auto *patches = new Patches(m_context, id);
    v->addWidget(patches);
    addresses->applyWith([patches](Device &d) { patches->write(d); });
    patches->applyWith([addresses](Device &d) { addresses->write(d); });
    auto *universe = new QLabel(tr("Universe"));
    universe->setProperty("role", QStringLiteral("heading"));
    v->addWidget(universe);
    v->addWidget(new UniverseView(m_context, id));
    v->addStretch(1);
    return page;
}

} // namespace pxs::devicemanager
