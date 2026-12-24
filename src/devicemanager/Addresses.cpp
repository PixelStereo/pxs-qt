#include <pxs/Convert.h>
#include <pxs/devicemanager/Addresses.h>

#include <QAbstractItemView>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

namespace pxs::devicemanager {

namespace {

namespace midi = pxs::core::midi;

QString messageName(const pxs::core::device::Address &a)
{
    if (a.fine) return QStringLiteral("CC 14-bit");
    switch (a.message) {
    case midi::Kind::ControlChange: return QStringLiteral("CC");
    case midi::Kind::Note: return QStringLiteral("Note");
    case midi::Kind::PitchBend: return QStringLiteral("Pitch bend");
    case midi::Kind::ProgramChange: return QStringLiteral("Program");
    }
    return QStringLiteral("CC");
}

midi::Kind messageFrom(const QString &name)
{
    if (name.compare(QLatin1String("Note"), Qt::CaseInsensitive) == 0) return midi::Kind::Note;
    if (name.compare(QLatin1String("Pitch bend"), Qt::CaseInsensitive) == 0) return midi::Kind::PitchBend;
    if (name.compare(QLatin1String("Program"), Qt::CaseInsensitive) == 0) return midi::Kind::ProgramChange;
    return midi::Kind::ControlChange;
}

QString rangeText(double v) { return QString::number(v, 'g', QLocale::FloatingPointShortest); }

// NaN when it is no number, which apply() refuses
double rangeValue(const QString &text)
{
    return convert::numberTyped(text).value_or(std::numeric_limits<double>::quiet_NaN());
}

QStringList columns(Kind kind)
{
    switch (kind) {
    case Kind::Osc: return {QObject::tr("Path"), QObject::tr("Type"), QObject::tr("Min"), QObject::tr("Max")};
    case Kind::Dmx: return {QObject::tr("Circuit"), QObject::tr("Channel"), QObject::tr("Bits")};
    case Kind::Midi: return {QObject::tr("Path"), QObject::tr("Channel"), QObject::tr("Message"), QObject::tr("Number")};
    default: return {QObject::tr("Path")};
    }
}

QStringList cells(Kind kind, const pxs::core::device::Address &a)
{
    switch (kind) {
    case Kind::Osc: return {qs(a.path), QString(QChar(a.type)), rangeText(a.min), rangeText(a.max)};
    case Kind::Dmx: return {qs(a.path), QString::number(a.channel), a.fine ? QStringLiteral("16") : QStringLiteral("8")};
    case Kind::Midi: return {qs(a.path), QString::number(a.midiChannel), messageName(a), QString::number(a.number)};
    default: return {qs(a.path)};
    }
}

} // namespace

Addresses::Addresses(Context &context, quint64 device, QWidget *parent) : QWidget(parent), m_context(context), m_device(device)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_table = new QTableWidget;
    m_table->setObjectName(QStringLiteral("addresses"));
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setMinimumHeight(140);
    v->addWidget(m_table);
    m_problem = new QLabel;
    m_problem->setObjectName(QStringLiteral("problem"));
    m_problem->setWordWrap(true);
    m_problem->setProperty("role", QStringLiteral("bad"));
    m_problem->hide();
    v->addWidget(m_problem);
    auto *row = new QHBoxLayout;
    m_add = new QPushButton(tr("Add parameter"));
    m_add->setObjectName(QStringLiteral("addAddress"));
    m_remove = new QPushButton(tr("Remove parameter"));
    m_remove->setObjectName(QStringLiteral("removeAddress"));
    m_apply = new QPushButton(tr("Apply"));
    m_apply->setObjectName(QStringLiteral("applyAddresses"));
    row->addWidget(m_add);
    row->addWidget(m_remove);
    row->addStretch(1);
    row->addWidget(m_apply);
    v->addLayout(row);
    connect(m_add, &QPushButton::clicked, this, [this] { addRow(); });
    connect(m_remove, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(m_apply, &QPushButton::clicked, this, [this] { apply(); });
    fill();
}

void Addresses::fill()
{
    const Device *d = m_context.devices.find(m_device);
    if (!d) return;
    const bool editable = d->manual;
    m_table->setRowCount(0);
    m_table->setColumnCount(int(columns(d->kind).size()));
    m_table->setHorizontalHeaderLabels(columns(d->kind));
    m_table->setEditTriggers(editable ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed : QAbstractItemView::NoEditTriggers);
    for (const auto &a : d->addresses) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        const QStringList values = cells(d->kind, a);
        for (int c = 0; c < values.size(); ++c) {
            auto *item = new QTableWidgetItem(values[c]);
            if (c == 0) item->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
            m_table->setItem(row, c, item);
        }
    }
    m_add->setEnabled(editable);
    m_remove->setEnabled(editable);
    m_apply->setEnabled(editable);
}

void Addresses::addRow()
{
    const Device *d = m_context.devices.find(m_device);
    if (!d || !d->manual) return;
    const int row = m_table->rowCount();
    const char *const prefix = d->kind == Kind::Osc    ? "/value/"
                               : d->kind == Kind::Dmx  ? "/circuit/"
                               : d->kind == Kind::Midi ? "/cc/"
                                                       : nullptr;
    if (!prefix) return;
    int number = row + 1; // the next one that is not taken: a row may have been removed before the last
    const auto taken = [&] {
        for (int r = 0; r < row; ++r)
            if (m_table->item(r, 0) && m_table->item(r, 0)->text().trimmed() == QLatin1String(prefix) + QString::number(number))
                return true;
        return false;
    };
    while (taken()) ++number;
    pxs::core::device::Address a;
    a.path = prefix + std::to_string(number);
    if (d->kind == Kind::Dmx) a.channel = number;
    if (d->kind == Kind::Midi) a.number = std::min(number, 127);
    m_table->insertRow(row);
    const QStringList values = cells(d->kind, a);
    for (int c = 0; c < values.size(); ++c) {
        auto *item = new QTableWidgetItem(values[c]);
        if (c == 0) item->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_table->setItem(row, c, item);
    }
    m_table->setCurrentCell(row, 0);
}

void Addresses::removeSelected()
{
    QList<int> rows;
    for (const auto &index : m_table->selectionModel()->selectedRows()) rows << index.row();
    if (rows.isEmpty() && m_table->currentRow() >= 0) rows << m_table->currentRow();
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (const int row : rows) m_table->removeRow(row);
}

void Addresses::write(Device &d) const
{
    d.addresses.clear();
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const auto cell = [this, r](int c) { return m_table->item(r, c) ? m_table->item(r, c)->text().trimmed() : QString(); };
        pxs::core::device::Address a;
        a.path = ss(cell(0));
        switch (d.kind) {
        case Kind::Osc:
            a.type = cell(1).isEmpty() ? 'f' : cell(1).at(0).toLatin1();
            a.min = rangeValue(cell(2));
            a.max = rangeValue(cell(3));
            break;
        case Kind::Dmx:
            a.channel = cell(1).toInt();
            a.fine = cell(2) == QLatin1String("16");
            break;
        case Kind::Midi:
            a.midiChannel = cell(1).toInt();
            a.fine = cell(2).compare(QLatin1String("CC 14-bit"), Qt::CaseInsensitive) == 0;
            a.message = messageFrom(cell(2));
            a.number = cell(3).toInt();
            break;
        default: break;
        }
        d.addresses.push_back(a);
    }
}

bool Addresses::apply()
{
    const Device *held = m_context.devices.find(m_device);
    if (!held || !held->manual) return false;
    Device d = *held;
    write(d);
    if (m_also) m_also(d);
    const bool ranges = std::all_of(d.addresses.begin(), d.addresses.end(), [](const auto &a) { return std::isfinite(a.min) && std::isfinite(a.max); });
    const std::string invalid = ranges ? d.validate() : ss(tr("Min and Max are numbers"));
    const QString refused = m_context.devices.patchProblem(d);
    if (!invalid.empty() || !refused.isEmpty()) {
        m_problem->setText(refused.isEmpty() ? qs(invalid) : refused);
        m_problem->show();
        return false;
    }
    m_problem->hide();
    m_problem->clear();
    bool done = false;
    m_context.history.edit(tr("Edit Device"), [&] { done = m_context.devices.set(d); });
    return done;
}

QString Addresses::problem() const { return m_problem->text(); }

} // namespace pxs::devicemanager
