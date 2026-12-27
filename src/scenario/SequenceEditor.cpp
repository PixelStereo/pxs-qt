// The cue lists: their editor, their clock source, the preset cues.
#include "ViewKit.h"
#include <pxs/Popup.h>
#include <pxs/DeviceTargetMenu.h>

namespace pxs::scenario {

void Scenario::appendPresetCue(int preset, QUndoStack *undo)
{
    if (preset < 0 || preset >= m_presets.size()) return;
    if (m_seq.current() < 0) {
        Sequencer::Sequence sequence;
        sequence.name = tr("Preset sequence").toStdString();
        m_seq.setCurrent(m_seq.add(std::move(sequence)));
    }
    const int index = m_seq.current();
    if (index < 0) return;
    const auto before = m_seq.sequence(index);
    auto after = before;
    auto &step = after.steps.emplace_back();
    step.preset = m_presets.at(preset).id;
    if (undo) undo->push(new sequenceview::SetSequence(m_seq, index, before, after, tr("Add preset cue")));
    else m_seq.setSequence(index, after);
}

QWidget *Scenario::sequenceEditor(QUndoStack *undo, QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *toolbar = new QHBoxLayout;
    auto *selector = new QComboBox(panel);
    toolbar->addWidget(selector, 1);
    auto *add = new QPushButton(tr("+ Sequence"), panel);
    auto *loop = new QCheckBox(tr("Wrap GO"), panel);
    auto *clock = new QPushButton(tr("Clock source"), panel);
    auto *preset = new QPushButton(tr("+ Preset cue"), panel);
    auto *group = new QPushButton(tr("+ Parallel cue"), panel);
    toolbar->addWidget(add);
    toolbar->addWidget(loop);
    toolbar->addWidget(preset);
    toolbar->addWidget(group);
    toolbar->addWidget(clock);
    layout->addLayout(toolbar);
    auto *view = new sequenceview::SequenceView(m_seq, this, undo, panel);
    view->fillStepColumn(true);
    layout->addWidget(view, 1);
    const auto update = [this, selector, view, loop, preset, group, clock] {
        QSignalBlocker selectBlock(selector), loopBlock(loop);
        selector->clear();
        for (int i = 0; i < m_seq.count(); ++i)
            selector->addItem(QString::fromStdString(m_seq.sequence(i).name));
        const int index = m_seq.current();
        selector->setCurrentIndex(index);
        loop->setChecked(index >= 0 && m_seq.sequence(index).loop);
        loop->setEnabled(index >= 0);
        preset->setEnabled(!m_presets.isEmpty());
        group->setEnabled(index >= 0 && m_animations.size() > 1);
        clock->setEnabled(index >= 0);
        const auto &sequence = m_seq.sequence(index);
        clock->setText(sequence.clockParam.empty() ? tr("Clock source")
            : label(*this, {sequence.clockLayer, QString::fromStdString(sequence.clockParam)}));
        view->rebuild();
    };
    connect(this, &Scenario::changed, panel, update);
    connect(&m_seq, &Sequencer::positionChanged, panel, [this, selector, update] {
        if (selector->currentIndex() != m_seq.current()) update();
    });
    connect(selector, &QComboBox::currentIndexChanged, panel, [this, update](int index) {
        m_seq.setCurrent(index);
        update();
    });
    connect(add, &QPushButton::clicked, panel, [this, panel, update] {
        const auto name = QInputDialog::getText(panel, tr("New sequence"), tr("Name")).trimmed();
        if (name.isEmpty()) return;
        Sequencer::Sequence sequence;
        sequence.name = name.toStdString();
        m_seq.setCurrent(m_seq.add(std::move(sequence)));
        update();
    });
    const auto edit = [this, undo](const QString &text, const std::function<void(Sequencer::Sequence &)> &apply) {
        const int index = m_seq.current();
        if (index < 0) return;
        const auto before = m_seq.sequence(index);
        auto after = before;
        apply(after);
        if (undo) undo->push(new sequenceview::SetSequence(m_seq, index, before, after, text));
        else m_seq.setSequence(index, after);
    };
    connect(clock, &QPushButton::clicked, panel, [this, clock, edit] {
        const Popup<QMenu> popup(clock);
        QMenu &menu = *popup;
        const auto &sequence = m_seq.sequence(m_seq.current());
        const auto configure = [edit](quint64 id, const QString &path) {
            edit(tr("Change clock source"), [=](auto &seq) {
                seq.clockLayer = id;
                seq.clockParam = path.toStdString();
            });
        };
        menu.addAction(tr("Clear clock"), clock, [configure] { configure(0, {}); });
        menu.addSeparator();
        addShowAddresses(menu, *this, true, false, [configure](Address address) { configure(address.device, address.path); });
        devices::addDeviceSources(&menu, m_context.devices, clock, [configure](quint64 id, const ParamInfo &param) {
            configure(id, QString::fromStdString(param.path));
        }, sequence.clockLayer, QString::fromStdString(sequence.clockParam));
        menu.exec(clock->mapToGlobal(QPoint(0, clock->height())));
    });
    connect(loop, &QCheckBox::toggled, panel, [edit](bool on) {
        edit(tr("Change sequence loop"), [on](auto &seq) { seq.loop = on; });
    });
    connect(preset, &QPushButton::clicked, panel, [this, panel, undo] {
        QStringList names;
        const auto choices = m_presets;
        for (int i = 0; i < choices.size(); ++i) names << QString("%1 · %2").arg(i + 1).arg(choices[i].name);
        bool chosen = false; // cancelled, the dialog still gives its first item
        const auto selected = QInputDialog::getItem(panel, tr("Preset cue"), tr("Preset"), names, 0, false, &chosen);
        const auto at = names.indexOf(selected);
        if (!chosen || at < 0) return;
        for (int i = 0; i < m_presets.size(); ++i) // the presets may have changed while the dialog was open
            if (m_presets[i].id == choices[at].id) return appendPresetCue(i, undo);
    });
    connect(group, &QPushButton::clicked, panel, [this, panel, edit] {
        const Popup<QDialog> popup(panel);
        QDialog &dialog = *popup;
        dialog.setWindowTitle(tr("Parallel cue"));
        auto *dialogLayout = column(&dialog);
        auto *list = new QListWidget(&dialog);
        list->setSelectionMode(QAbstractItemView::MultiSelection);
        for (const auto &[id, name] : timelines()) {
            auto *item = new QListWidgetItem(name, list);
            item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        }
        dialogLayout->addWidget(list);
        auto *limit = new QLabel(&dialog);
        dialogLayout->addWidget(limit);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        dialogLayout->addWidget(buttons);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
        connect(list, &QListWidget::itemSelectionChanged, &dialog, [=] {
            const auto chosen = std::size_t(list->selectedItems().size());
            const bool tooMany = chosen > core::sequence::kMaxGroup;
            buttons->button(QDialogButtonBox::Ok)->setEnabled(chosen > 1 && !tooMany);
            limit->setText(tooMany ? tr("%1 timelines · a cue has %2 at most").arg(chosen).arg(core::sequence::kMaxGroup) : QString());
        });
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        if (dialog.exec() != QDialog::Accepted) return;
        Sequencer::Step step;
        step.description = tr("Parallel timelines").toStdString();
        for (auto *item : list->selectedItems()) {
            Sequencer::Step action;
            action.timeline = item->data(Qt::UserRole).toULongLong();
            action.description = item->text().toStdString();
            step.actions.push_back(action);
        }
        edit(tr("Add parallel cue"), [step](auto &seq) { seq.steps.push_back(step); });
    });
    update();
    return panel;
}

} // namespace pxs::scenario
