// The tables of the variables and of the rules.
#include "ViewKit.h"
#include <pxs/Popup.h>

namespace pxs::scenario {

QWidget *Scenario::variablesView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *controls = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Variable"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *set = new QPushButton(tr("Set value"), panel);
    set->setObjectName(QStringLiteral("setVariable"));
    set->setToolTip(tr("Set by hand a variable that has no source. It keeps the value, and holds its cues from 0.5 up."));
    for (auto *button : {add, edit, remove, set}) controls->addWidget(button);
    controls->addStretch();
    layout->addLayout(controls);
    auto *view = table(panel, {tr("Variable"), tr("Source"), tr("Input"), tr("Value")});
    layout->addWidget(view);
    const auto refresh = [=, this] {
        const QSignalBlocker blocker(view);
        view->setRowCount(int(m_variables.size()));
        const auto text = [this](const Address &address) {
            const auto current = value(address);
            return current ? QString::number(*current, 'g', 7) : QStringLiteral("—");
        };
        for (int row = 0; row < m_variables.size(); ++row) {
            const auto &variable = m_variables[row];
            rowValues(view, row, {variable.name, addressName(variable.source), text(variable.source),
                                  text({VariableHolder, QString::number(variable.id)})});
        }
        const auto chosen = m_variables.value(view->currentRow());
        edit->setEnabled(chosen.id);
        remove->setEnabled(chosen.id);
        set->setEnabled(chosen.id && !chosen.source.device);
    };
    auto *timer = new QTimer(panel);
    connect(timer, &QTimer::timeout, panel, [=] { if (view->isVisible()) refresh(); });
    timer->start(100);
    connect(this, &Scenario::changed, panel, refresh);
    connect(view, &QTableWidget::itemSelectionChanged, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [=, this] { editVariable(*this, panel, {}); });
    const auto open = [=, this] {
        if (view->currentRow() >= 0) editVariable(*this, panel, m_variables.value(view->currentRow()));
    };
    connect(edit, &QPushButton::clicked, panel, open);
    connect(view, &QTableWidget::cellDoubleClicked, panel, open);
    connect(set, &QPushButton::clicked, panel, [=, this] {
        const auto variable = m_variables.value(view->currentRow());
        if (!variable.id || variable.source.device) return;
        const Address address{VariableHolder, QString::number(variable.id)};
        bool ok = false;
        const double entered = QInputDialog::getDouble(panel, tr("Set value"), variable.name, value(address).value_or(0), -1e9, 1e9, 4, &ok);
        if (ok) simulate(address, entered);
        refresh();
    });
    connect(remove, &QPushButton::clicked, panel, [=, this] {
        const auto variable = m_variables.value(view->currentRow());
        if (variable.id && ask(panel, tr("Delete variable"),
                tr("Delete “%1” and clear its references in rules, presets, tracks and clocks? Cues requiring this variable will stay blocked until reassigned.").arg(variable.name),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            removeVariable(variable.id);
    });
    refresh();
    return panel;
}

QWidget *Scenario::interactionEditor(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(tr("+ Rule"), panel);
    auto *edit = new QPushButton(tr("Edit"), panel);
    auto *remove = new QPushButton(tr("Delete"), panel);
    auto *simulate = new QPushButton(tr("Simulate input"), panel);
    for (auto *action : {add, edit, remove, simulate}) actions->addWidget(action);
    actions->addStretch();
    layout->addLayout(actions);
    auto *rules = table(panel, {tr("Rule"), tr("Source"), tr("Destination"), tr("Execution")});
    layout->addWidget(rules);
    const auto selection = [this, rules, simulate, edit, remove] {
        const int row = rules->currentRow();
        const bool valid = row >= 0 && row < m_triggers.size();
        edit->setEnabled(valid);
        remove->setEnabled(valid);
        simulate->setEnabled(valid && !m_triggers[row].completed);
    };
    connect(rules, &QTableWidget::currentCellChanged, panel, selection);
    const auto refresh = [this, rules, selection] {
        rules->setRowCount(int(m_triggers.size()));
        for (int i = 0; i < m_triggers.size(); ++i) {
            const auto &t = m_triggers[i];
            const auto *a = animation(t.timeline);
            const QString mode[] = {tr("In parallel"), tr("Replace"), tr("After completion")};
            const auto *completed = animation(t.completed);
            const auto source = t.completed
                ? (completed ? tr("End of %1").arg(QString::fromStdString(completed->name)) : tr("Missing timeline"))
                : label(*this, t.source);
            rowValues(rules, i, {t.name, source,
                t.timeline ? (a ? QString::fromStdString(a->name) : tr("Missing timeline")) : label(*this, t.target),
                t.timeline ? mode[int(t.mode)] : tr("Relay value")});
        }
        selection();
    };
    connect(this, &Scenario::changed, panel, refresh);
    connect(&m_context.devices, &devices::Devices::changed, panel, refresh);
    connect(add, &QPushButton::clicked, panel, [this, panel] { editTrigger(*this, panel, -1); });
    const auto open = [this, panel, rules] { if (rules->currentRow() >= 0) editTrigger(*this, panel, rules->currentRow()); };
    connect(edit, &QPushButton::clicked, panel, open);
    connect(rules, &QTableWidget::cellDoubleClicked, panel, open);
    connect(remove, &QPushButton::clicked, panel, [this, rules] {
        if (rules->currentRow() < 0) return;
        auto updated = m_triggers;
        updated.removeAt(rules->currentRow());
        setTriggers(std::move(updated));
    });

    connect(simulate, &QPushButton::clicked, panel, [this, panel, rules] {
        const int row = rules->currentRow();
        if (row < 0) return;
        const auto rule = m_triggers[row];
        bool ok = false;
        const double value = QInputDialog::getDouble(panel, tr("Simulate input"), label(*this, rule.source),
            rule.edge == Trigger::Edge::Rising ? std::max(1.0, rule.threshold) : std::min(0.0, rule.threshold - 0.0001),
            -1e9, 1e9, 4, &ok);
        if (ok) this->simulate(rule.source, value);
    });
    refresh();
    return panel;
}

} // namespace pxs::scenario
