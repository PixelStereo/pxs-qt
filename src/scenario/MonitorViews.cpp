// What is running, what is awaited, and the journal.
#include "ViewKit.h"
#include <pxs/Popup.h>
#include <pxs/FadeBar.h>
#include <pxs/Theme.h>

namespace pxs::scenario {
namespace tl = core::timeline;

QWidget *Scenario::activityView(QWidget *parent, bool showStopAll)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *play = new QPushButton(tr("Play selected"), panel);
    auto *stop = new QPushButton(tr("Stop selected"), panel);
    auto *running = new QCheckBox(tr("Active only"), panel);
    running->setChecked(!showStopAll);
    actions->addWidget(running);
    auto *all = new QPushButton(tr("Stop all"), panel);
    for (auto *action : {play, stop, all}) actions->addWidget(action);
    all->setVisible(showStopAll);
    actions->addStretch();
    layout->addLayout(actions);
    auto *view = table(panel, {tr("Timeline"), tr("State"), tr("Pass"), tr("Position"), tr("Progress")});
    auto *split = new QSplitter(Qt::Vertical, panel);
    split->setObjectName("activitySplit");
    split->setHandleWidth(7);
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    split->addWidget(view);
    auto *waiting = table(panel, {tr("Rule"), tr("Waiting for"), tr("Current value"), tr("Action")});
    split->addWidget(waiting);
    auto *cues = table(panel, {tr("Cue list"), tr("State"), tr("Next cue")});
    split->addWidget(cues);
    split->setSizes({360, 240, 150});
    view->setObjectName("playback");
    for (auto *grid : {view, waiting, cues}) {
        if (grid != view) grid->setObjectName("monitor");
        grid->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        grid->verticalHeader()->setDefaultSectionSize(38);
        grid->horizontalHeader()->setMinimumSectionSize(110);
        grid->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    for (auto *grid : {waiting, cues}) {
        grid->horizontalHeader()->setStretchLastSection(false);
        grid->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        grid->horizontalHeader()->setSectionResizeMode(grid->columnCount() - 1, QHeaderView::Stretch);
    }
    auto *progress = new QTableWidget(0, 3, panel);
    progress->setObjectName("presetTransitions");
    progress->setHorizontalHeaderLabels({tr("Preset"), tr("Fade progress"), tr("Remaining")});
    progress->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    progress->setColumnWidth(0, 230);
    progress->setColumnWidth(2, 170);
    progress->verticalHeader()->hide();
    progress->setEditTriggers(QAbstractItemView::NoEditTriggers);
    progress->setMaximumHeight(155);
    progress->hide();
    layout->insertWidget(0, progress);
    auto *lastPreset = new QLabel(panel);
    lastPreset->setTextFormat(Qt::PlainText);
    lastPreset->setWordWrap(true);
    layout->insertWidget(0, lastPreset);
    const auto update = [this, view, waiting, cues, lastPreset, split, running, play, stop, progress] {
        if (!split->isVisible()) return;
        const bool timelines = !m_animations.empty();
        view->setVisible(timelines);
        running->setVisible(timelines);
        play->setVisible(timelines);
        stop->setVisible(timelines);
        const int rowHeight = split->height() < 450 ? 28 : 38;
        for (auto *grid : {view, waiting, cues}) {
            if (grid->verticalHeader()->defaultSectionSize() != rowHeight)
                grid->verticalHeader()->setDefaultSectionSize(rowHeight);
        }
        const auto timelineName = [this](quint64 id) {
            const auto *a = animation(id);
            return a ? QString::fromStdString(a->name) : tr("Missing timeline");
        };
        QList<int> active;
        for (int i = 0; i < m_triggers.size(); ++i)
            if (armed(m_triggers[i])) active.append(i);
        waiting->setRowCount(int(active.size()));
        for (int row = 0; row < active.size(); ++row) {
            const int i = active[row];
            const auto &rule = m_triggers[i];
            QString readingText = QStringLiteral("—");
            bool rearm = false;
            if (!rule.completed) {
                if (const auto reading = value(rule.source)) {
                    readingText = QString::number(*reading, 'g', 5);
                    rearm = (*reading >= rule.threshold) == (rule.edge == Trigger::Edge::Rising);
                }
            }
            QString condition;
            if (m_graph.waiting(std::size_t(i))) {
                const auto dependency = rule.mode == Trigger::Mode::After &&
                    state(rule.other) != core::scenario::State::Stopped ? rule.other : rule.timeline;
                condition = tr("Queued · %1 to finish").arg(timelineName(dependency));
            } else if (rule.onlyWhile && state(rule.onlyWhile) != core::scenario::State::Playing) {
                condition = tr("%1 to play").arg(timelineName(rule.onlyWhile));
            } else if (rule.completed) {
                condition = tr("%1 to finish").arg(timelineName(rule.completed));
            } else if (rule.timeline) {
                const bool rising = rule.edge == Trigger::Edge::Rising;
                if (rearm)
                    condition = tr("Rearm · %1 %2 %3").arg(addressName(rule.source), rising ? "<" : "≥").arg(rule.threshold);
                else
                    condition = tr("%1 crosses %2 %3").arg(addressName(rule.source))
                        .arg(rule.threshold).arg(rising ? "↑" : "↓");
            } else {
                condition = tr("Value from %1").arg(addressName(rule.source));
            }
            rowValues(waiting, row, {rule.name, condition, readingText, rule.timeline
                ? tr("Play %1").arg(timelineName(rule.timeline)) : addressName(rule.target)});
            waiting->item(row, 1)->setForeground(current().warn);
        }
        waiting->setVisible(!active.isEmpty());
        cues->setRowCount(m_seq.count());
        for (int i = 0; i < m_seq.count(); ++i) {
            const auto &sequence = m_seq.sequence(i);
            const int position = m_seq.positionOf(i);
            int next = i == m_seq.current() ? m_seq.next() : position + 1;
            if (next >= int(sequence.steps.size())) next = sequence.loop && !sequence.steps.empty() ? 0 : -1;
            QString cue = tr("End of list");
            if (next >= 0 && next < int(sequence.steps.size())) {
                const auto &step = sequence.steps[std::size_t(next)];
                cue = cueName(step, next);
            }
            const auto status = next >= 0 && next < int(sequence.steps.size()) && !permits(sequence.steps[std::size_t(next)].control)
                ? waitingFor(sequence.steps[std::size_t(next)].control) : m_seq.active(i) ? tr("Cue in progress")
                : next < 0 || sequence.steps.empty() ? tr("Idle")
                : !sequence.clockParam.empty() && sequence.steps[std::size_t(next)].at >= 0
                    ? tr("Waiting for GO or timecode %1 s").arg(sequence.steps[std::size_t(next)].at) : tr("Waiting for GO");
            rowValues(cues, i, {QString::fromStdString(sequence.name), status, cue});
        }
        cues->setVisible(m_seq.count() > 0);
        const auto activePresets = m_ramps.progress();
        progress->setVisible(!activePresets.empty());
        progress->setRowCount(int(activePresets.size()));
        progress->setFixedHeight(progress->horizontalHeader()->height() + 2
            + std::min(4, int(activePresets.size())) * progress->verticalHeader()->defaultSectionSize());
        int line = 0;
        for (const auto &[id, summary] : activePresets) {
            const double age = elapsed() - summary.start;
            rowValues(progress, line, {QString::fromStdString(summary.name), {}, tr("%1 s · %2 active")
                .arg(std::max(0., summary.end - age), 0, 'f', 1).arg(summary.count)});
            auto *bar = static_cast<FadeBar *>(progress->cellWidget(line, 1));
            if (!bar) {
                bar = new FadeBar;
                progress->setCellWidget(line, 1, bar);
            }
            bar->setProgress(age, summary.delay, summary.end - summary.delay);
            ++line;
        }
        lastPreset->setText(m_lastPreset);
        lastPreset->setVisible(!m_lastPreset.isEmpty());
        view->setRowCount(int(m_animations.size()));
        int row = 0;
        for (const auto &[id, a] : m_animations) {
            view->setRowHidden(row, running->isChecked() && a.state == tl::State::Stopped);
            const QString state[] = {tr("Stopped"), tr("Playing"), m_fades.contains(id) ? tr("Fading") : tr("Paused")};
            const auto &history = runs();
            const auto last = std::find_if(history.crbegin(), history.crend(), [id](const RunSpan &run) { return run.timeline == id; });
            const bool completed = a.state == tl::State::Stopped && last != history.crend() && last->completed;
            const QString passes = a.loop == tl::Loop::Once ? "1" : a.repeat ? QString::number(a.repeat) : "∞";
            const int pass = completed ? last->passes : a.pass();
            rowValues(view, row, {QString::fromStdString(a.name), completed ? tr("Completed") : state[int(a.state)],
                QString("%1 / %2").arg(pass).arg(passes), QString("%1 s").arg(completed ? a.passDuration() : a.position(), 0, 'f', 2)});
            view->item(row, 0)->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
            view->item(row, 1)->setForeground(a.state == tl::State::Playing ? current().live : current().text);
            auto *bar = qobject_cast<QProgressBar *>(view->cellWidget(row, 4));
            if (!bar) {
                bar = new QProgressBar(view);
                bar->setTextVisible(false);
                view->setCellWidget(row, 4, bar);
            }
            bar->setValue(completed ? 100 : qBound(0, int(a.progress() * 100), 100));
            ++row;
        }
    };
    auto *refresh = new QTimer(panel);
    refresh->setInterval(100);
    connect(refresh, &QTimer::timeout, panel, update);
    refresh->start();
    connect(this, &Scenario::changed, panel, [view, update] {
        view->setCurrentCell(-1, -1);
        update();
    });
    const auto selected = [view] {
        auto *item = view->item(view->currentRow(), 0);
        return item ? item->data(Qt::UserRole).toULongLong() : 0;
    };
    const auto enableTransport = [=] {
        play->setEnabled(selected() != 0);
        stop->setEnabled(selected() != 0);
    };
    connect(view, &QTableWidget::currentCellChanged, panel, enableTransport);
    enableTransport();
    connect(play, &QPushButton::clicked, panel, [this, selected] { transport(selected(), tl::Action::Play); });
    connect(stop, &QPushButton::clicked, panel, [this, selected] { transport(selected(), tl::Action::Stop); });
    connect(all, &QPushButton::clicked, panel, [this] { stopAll(m_seq); });
    connect(view, &QTableWidget::cellDoubleClicked, panel, [this, selected] { setCurrentTimeline(selected()); });
    return panel;
}

void Scenario::switchOutputs(QWidget *parent, bool on)
{
    if (on && !m_outputs && playing()
        && ask(parent, tr("Turn the outputs on"),
               tr("The show is playing: its values are sent to the devices at once. Turn the outputs on?"),
               QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    setOutputsEnabled(on);
}

QWidget *Scenario::eventView(QWidget *parent)
{
    auto *panel = new QWidget(parent);
    auto *layout = column(panel);
    auto *actions = new QHBoxLayout;
    auto *outputs = new QCheckBox(tr("Outputs on"), panel);
    outputs->setObjectName("outputs");
    outputs->setToolTip(tr("Send what the show plays to the devices. Off, the show runs the same and nothing leaves."));
    outputs->setChecked(m_outputs);
    auto *replay = new QPushButton(tr("Replay last input"), panel);
    auto *record = new QPushButton(tr("Record session"), panel);
    auto *playSession = new QPushButton(tr("Replay session"), panel);
    auto *count = new QLabel(panel);
    actions->addWidget(record);
    actions->addWidget(playSession);
    actions->addWidget(count);
    actions->addWidget(outputs);
    actions->addWidget(replay);
    actions->addStretch();
    layout->addLayout(actions);
    auto *log = table(panel, {tr("Time"), tr("Source"), tr("Result")});
    log->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    log->verticalHeader()->setDefaultSectionSize(24);
    log->setColumnWidth(0, 110);
    log->setColumnWidth(1, 245);
    layout->addWidget(log);
    const auto update = [this, log, replay] {
        auto *scroll = log->verticalScrollBar();
        const bool follow = scroll->value() == scroll->maximum();
        log->setRowCount(int(m_events.size()));
        for (int i = 0; i < m_events.size(); ++i) {
            const auto &event = m_events[i];
            rowValues(log, i, {QString("%1 s").arg(event.time, 0, 'f', 3), event.source, event.result});
        }
        replay->setEnabled(!m_outputs && !recording() && !replaying() && m_lastTest.has_value());
        if (follow) log->scrollToBottom();
    };
    const auto session = [this, record, playSession, count, replay] {
        record->setText(recording() ? tr("Stop capture") : tr("Record session"));
        record->setEnabled(!replaying());
        playSession->setText(replaying() ? tr("Stop replay") : tr("Replay session"));
        playSession->setEnabled(!recording() && recordedSamples() > 0);
        replay->setEnabled(!m_outputs && !recording() && !replaying() && m_lastTest.has_value());
        count->setText(tr("%1 samples").arg(recordedSamples()));
    };
    connect(this, &Scenario::sessionChanged, panel, session);
    connect(record, &QPushButton::clicked, panel, [this] { recording() ? stopRecording() : startRecording(); });
    connect(playSession, &QPushButton::clicked, panel, [this] {
        if (replaying()) stopAll(m_seq);
        else replaySession();
    });
    auto *flush = new QTimer(panel);
    flush->setSingleShot(true);
    flush->setInterval(100);
    connect(flush, &QTimer::timeout, panel, update);
    connect(this, &Scenario::eventAdded, panel, [flush] {
        if (!flush->isActive()) flush->start();
    });
    connect(this, &Scenario::outputsChanged, panel, update);
    connect(outputs, &QCheckBox::clicked, panel, [this, panel, outputs](bool on) {
        switchOutputs(panel, on);
        outputs->setChecked(m_outputs); // refused: as it was
    });
    connect(this, &Scenario::outputsChanged, outputs, &QCheckBox::setChecked);
    connect(replay, &QPushButton::clicked, this, &Scenario::replay);
    update();
    session();
    return panel;
}

} // namespace pxs::scenario
