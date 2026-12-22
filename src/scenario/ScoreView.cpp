// The score: every cue with its holds, its weight and its state, and the causes of the one inspected.
#include "ViewKit.h"
#include <pxs/Theme.h>
#include <set>

namespace pxs::scenario {
namespace tl = core::timeline;

namespace {

class CueStrip final : public QWidget {
public:
    using QWidget::QWidget;
    QVector<QColor> colors;
    QList<int> breaks;
    std::function<void(int)> select;
    int position = -1;
    void paintEvent(QPaintEvent *) override {
        if (colors.isEmpty()) return;
        QPainter painter(this);
        const double unit = double(width()) / double(colors.size());
        for (int i = 0; i < colors.size(); ++i)
            painter.fillRect(QRectF(i * unit, 5, qMax(1., unit - 2), 10), colors[i]);
        for (int i : breaks) painter.fillRect(QRectF(i * unit - 2, 1, 2, 18), palette().text());
        if (position >= 0) painter.fillRect(QRectF(position * unit, 17, qMax(2., unit - 2), 3), palette().text());
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (!colors.empty() && width()) select(qBound(0, int(event->position().x() * double(colors.size()) / width()), int(colors.size()) - 1));
    }
};

class Score final : public QWidget {
    Scenario &show;
    Sequencer &seq;
    QTreeWidget *tree = new QTreeWidget;
    QLineEdit *search = new QLineEdit;
    QComboBox *filter = new QComboBox;
    QPushButton *simulate = new QPushButton(tr("Simulate input…"));
    QLabel *detail = new QLabel;
    QLabel *status = new QLabel;
    CueStrip *strip = new CueStrip;
    QStackedWidget *pages = new QStackedWidget;
    QComboBox *target = new QComboBox;
    QTableWidget *flow = nullptr;
    QLabel *heading = new QLabel;
    int inspected() const {
        if (!pages->currentIndex() || target->currentIndex() == 2) return selected();
        return target->currentIndex() == 1 || seq.position() < 0 ? seq.next() : seq.position();
    }
    void updateFlow() {
        const int row = inspected();
        if (row < 0 || row >= rows.size()) {
            flow->setRowCount(0);
            heading->setText(tr("No cue"));
            return;
        }
        const auto &step = steps()[std::size_t(row)];
        heading->setText(QString::fromStdString(step.section + "   /   " + step.group) + "     " + rows[row]->text(0));
        const auto causes = show.causes(step, row == seq.position());
        flow->setRowCount(int(causes.size()));
        for (int i = 0; i < causes.size(); ++i) {
            const auto &cause = causes[i];
            rowValues(flow, i, {cause.input, cause.decision, cause.output});
            flow->item(i, 1)->setForeground(cause.waiting ? current().warn : current().live);
        }
    }
    QCheckBox *follow = new QCheckBox(tr("Follow"));
    QList<QTreeWidgetItem *> rows;
    int list = -2, previous = -2;
    const std::vector<Sequencer::Step> &steps() const { return seq.sequence(seq.current()).steps; }
    int selected() const {
        const auto item = tree->currentItem();
        return item ? item->data(0, Qt::UserRole).toInt() : -1;
    }
    QString variable(quint64 id) const {
        for (const auto &v : show.variables()) if (v.id == id) return v.name;
        return tr("Missing #%1").arg(id);
    }
    void focus(int row) {
        if (row < 0 || row >= rows.size()) return;
        auto item = rows[row];
        for (auto parent = item->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
        tree->setCurrentItem(item);
        tree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
    }
    void rebuild() {
        const int keep = list == seq.current() ? selected() : -1;
        QSet<int> open;
        if (keep >= 0)
            for (int i = 0; i < rows.size(); ++i)
                if (rows[i]->parent()->isExpanded() && (!rows[i]->parent()->parent() || rows[i]->parent()->parent()->isExpanded()))
                    open.insert(i);
        list = seq.current();
        tree->clear();
        rows.clear();
        strip->breaks.clear();
        QTreeWidgetItem *section = nullptr, *group = nullptr;
        for (const auto &step : steps()) {
            const int i = int(rows.size());
            const auto create = [&](QTreeWidgetItem *parent, QString title, bool isHeading) {
                auto item = new QTreeWidgetItem(parent);
                item->setText(0, title);
                item->setData(0, Qt::UserRole, i);
                if (isHeading) {
                    auto font = tree->font();
                    font.setBold(true);
                    item->setFont(0, font);
                    item->setExpanded(keep < 0 ? i < 5 : open.contains(i));
                }
                return item;
            };
            if (!i || steps()[std::size_t(i-1)].section != step.section) {
                if (i) strip->breaks.append(i);
                section = create(tree->invisibleRootItem(), step.section.empty() ? tr("Cues") : QString::fromStdString(step.section), true);
                group = nullptr;
            }
            if (!group || steps()[std::size_t(i-1)].group != step.group)
                group = step.group.empty() ? section : create(section, QString::fromStdString(step.group), true);
            const auto text = show.cueName(step, i);
            auto item = create(group, QString("%1    %2").arg(i+1, 3, 10, QChar('0')).arg(text), false);
            item->setText(3, QString::fromStdString(step.scene));
            rows.append(item);
        }
        previous = -2;
        refresh();
        if (!follow->isChecked()) focus(keep >= 0 ? keep : qMax(0, seq.next()));
    }
    void refresh() {
        if (list != seq.current() || rows.size() != qsizetype(steps().size())) return rebuild();
        const auto theme = current();
        const int next = seq.next(), pos = seq.position();
        strip->position = pos;
        strip->colors.resize(rows.size());
        simulate->setVisible(show.simulation());
        const int chosen = inspected();
        if (pages->currentIndex()) updateFlow();
        int blocked = 0;
        QStringList why;
        for (int i = 0; i < rows.size(); ++i) {
            const auto &step = steps()[std::size_t(i)];
            const auto &control = step.control;
            auto item = rows[i];
            QStringList holds;
            for (auto id : control.holds)
                if (id && !holds.contains(variable(id))) holds.append(variable(id));
            const bool ready = show.permits(control);
            if (!ready) ++blocked;
            QString weight;
            if (control.weight) {
                auto v = show.value({VariableHolder, QString::number(control.weight)});
                weight = variable(control.weight) + (v ? QString(" × %1").arg(control.factor(*v), 0, 'f', 2) : " · —");
            }
            item->setText(1, holds.join(" + "));
            item->setText(2, weight);
            const auto state = i == pos ? tr("CURRENT") : i == next ? tr("NEXT") : QString();
            item->setText(4, ready ? state : (state + tr("  HOLD")).trimmed());
            item->setForeground(4, ready ? theme.live : theme.warn);
            strip->colors[i] = !ready ? theme.warn : i == pos || i == next ? theme.live :
                control.weight ? palette().highlight().color() : palette().mid().color();
            const auto term = search->text().trimmed();
            const auto text = item->text(0) + " " + item->text(1) + " " + weight + " " + item->text(3)
                + " " + QString::fromStdString(step.section + " " + step.group);
            const int mode = filter->currentIndex();
            const bool match = !mode || (mode == 1 && !ready) || (mode == 2 && !holds.empty()) ||
                (mode == 3 && control.weight) || (mode == 4 && !step.scene.empty());
            item->setHidden(!match || !text.contains(term, Qt::CaseInsensitive));
            if (i == chosen) {
                for (int level = 0; level < 3; ++level) {
                    auto id = control.holds[std::size_t(level)];
                    if (!id) continue;
                    core::sequence::CueControl single;
                    single.holds[std::size_t(level)] = id;
                    why << QStringList{tr("Section"), tr("Group"), tr("Cue")}[level] + " · " + variable(id)
                        + (show.permits(single) ? tr(" held") : (show.simulation() ? tr(" needs ≥ 0.5") : tr(" needs ≥ 0.5 + heartbeat")));
                }
                if (control.weight) why << weight + tr("  (%1% depth)").arg(qRound(control.depth*100));
                for (const auto &rule : show.triggers())
                    if (!rule.scene.isEmpty() && rule.scene.toStdString() == step.scene)
                        why << QString("%1 %2 %3 → %4").arg(show.addressName(rule.source),
                            rule.edge == Trigger::Edge::Rising ? "↑" : "↓").arg(rule.threshold).arg(rule.name);
            }
        }
        std::function<void(QTreeWidgetItem *)> summarize = [&](QTreeWidgetItem *node) {
            const int start = node->data(0, Qt::UserRole).toInt();
            int end = start, count = 0;
            bool visible = false;
            for (int i = 0; i < node->childCount(); ++i) {
                auto child = node->child(i);
                if (child->childCount()) summarize(child);
                visible |= !child->isHidden();
                end = child->data(0, Qt::UserRole + 1).isValid() ? child->data(0, Qt::UserRole + 1).toInt() : child->data(0, Qt::UserRole).toInt();
            }
            for (int i = start; i <= end; ++i) count += !show.permits(steps()[std::size_t(i)].control);
            node->setData(0, Qt::UserRole + 1, end);
            node->setText(1, QString("%1 – %2").arg(start+1).arg(end+1));
            node->setText(2, count ? tr("%1 on hold").arg(count) : QString());
            node->setText(4, pos >= start && pos <= end ? tr("CURRENT") : next >= start && next <= end ? tr("NEXT") : QString());
            node->setForeground(4, theme.live);
            node->setHidden(!visible);
        };
        for (int i = 0; i < tree->topLevelItemCount(); ++i) summarize(tree->topLevelItem(i));
        status->setText(tr("%1 cues   ·   %2 on hold").arg(rows.size()).arg(blocked));
        detail->setText(rows.empty() ? tr("Add cues in Edit sequence to begin.") :
            why.empty() ? tr("No local conditions") : why.join("     /     "));
        strip->update();
        if (previous != next && follow->isChecked() && !(pages->currentIndex() && target->currentIndex() == 2)) {
            const int focusRow = next >= 0 ? next : pos;
            if (focusRow >= 0 && focusRow < rows.size()) {
                auto group = rows[focusRow]->parent();
                auto section = group->parent() ? group->parent() : group;
                if (search->text().isEmpty() && !filter->currentIndex()) {
                    for (int i = 0; i < tree->topLevelItemCount(); ++i)
                        tree->topLevelItem(i)->setExpanded(tree->topLevelItem(i) == section);
                    for (int i = 0; i < section->childCount(); ++i)
                        section->child(i)->setExpanded(section->child(i) == group);
                }
                focus(focusRow);
            }
        }
        previous = next;
    }
    void check() {
        QStringList messages;
        QSet<QString> scenes;
        QSet<quint64> variables;
        for (const auto &v : show.variables()) variables.insert(v.id);
        for (const auto &sequence : seq.document().sequences) {
            int row = 0;
            for (const auto &step : sequence.steps) {
                const auto where = QString::fromStdString(sequence.name) + " · " + QString::number(++row) + "   ";
                if (!step.scene.empty()) scenes.insert(QString::fromStdString(step.scene));
                auto verify = [&](quint64 id) {
                    if (id && !variables.contains(id)) messages << where + tr("Missing variable #%1").arg(id);
                };
                for (auto id : step.control.holds) verify(id);
                verify(step.control.weight);
                if (step.control.release.mode == core::sequence::CueRelease::Mode::Preset && !show.hasPreset(step.control.release.snapshot))
                    messages << where + tr("Missing release preset");
                std::set<std::pair<quint64, std::string>> writes;
                bool plays = false;
                auto inspect = [&](const Sequencer::Step &action) {
                    if (action.timeline) {
                        auto a = show.animation(action.timeline);
                        if (!a) messages << where + tr("Missing timeline");
                        else if (action.action == tl::Action::Play) {
                            plays = true;
                            for (const auto &track : a->tracks)
                                if (track.holder && !writes.emplace(track.holder, track.path).second)
                                    messages << where + tr("Shared target · %1").arg(QString::fromStdString(track.path));
                        }
                    } else if (action.preset && !show.hasPreset(action.preset)) messages << where + tr("Missing preset");
                    else if (!action.preset && !action.sequence) messages << where + tr("No action");
                };
                if (step.actions.empty()) inspect(step);
                else for (const auto &action : step.actions) inspect(action);
                if (!plays && step.control.weight) messages << where + tr("Weight requires a timeline Play action");
            }
        }
        QMultiMap<quint64, quint64> edges;
        for (const auto &rule : show.triggers()) {
            if (!rule.scene.isEmpty() && !scenes.contains(rule.scene)) messages << rule.name + tr(" · Unused scene ") + rule.scene;
            for (auto id : {rule.timeline, rule.other, rule.onlyWhile, rule.completed})
                if (id && !show.animation(id)) messages << rule.name + tr(" · Missing timeline");
            if (rule.completed && rule.timeline) edges.insert(rule.completed, rule.timeline);
        }
        for (auto start : edges.uniqueKeys()) {
            auto pending = edges.values(start);
            QSet<quint64> seen;
            while (!pending.empty()) {
                auto id = pending.takeLast();
                if (id == start) {
                    if (auto a = show.animation(start)) messages << tr("Completion cycle · ") + QString::fromStdString(a->name);
                    break;
                }
                if (seen.contains(id)) continue;
                seen.insert(id);
                pending.append(edges.values(id));
            }
        }
        QMessageBox report(this);
        report.setWindowTitle(tr("Check show"));
        report.setText(messages.empty() ? tr("No issues found in the checked cues and rules.") :
            tr("%1 items to review").arg(messages.size()));
        report.setInformativeText(tr("Checks cue references, parallel targets, weights, rule scenes and completion cycles."));
        if (!messages.empty()) report.setDetailedText(messages.join("\n"));
        report.exec();
    }
    void edit() {
        const int row = inspected();
        const int originalList = list;
        if (row < 0 || row >= int(steps().size())) return;
        auto sequence = seq.sequence(list);
        const auto &step = sequence.steps[std::size_t(row)];
        QDialog dialog(this);
        dialog.setWindowTitle(tr("Cue properties"));
        auto *form = new QFormLayout(&dialog);
        auto *last = new QSpinBox;
        last->setRange(row+1, int(steps().size()));
        last->setValue(!pages->currentIndex() && tree->currentItem()->childCount() ? tree->currentItem()->data(0, Qt::UserRole+1).toInt()+1 : row+1);
        form->addRow(tr("From %1 through").arg(row+1), last);
        auto field = [&](QString title, std::string text) {
            auto line = new QLineEdit(QString::fromStdString(text));
            form->addRow(title, line);
            return line;
        };
        auto section = field(tr("Section"), step.section);
        auto group = field(tr("Group"), step.group);
        auto scene = field(tr("Rule scene"), step.scene);
        const auto choice = [&](QString title, quint64 id) {
            auto box = new QComboBox;
            box->addItem(tr("None"), quint64(0));
            for (const auto &v : show.variables()) box->addItem(v.name, v.id);
            if (box->findData(id) < 0) box->addItem(variable(id), id);
            box->setCurrentIndex(box->findData(id));
            form->addRow(title, box);
            return box;
        };
        auto scope = new QComboBox;
        scope->addItems({tr("Whole section"), tr("Whole group"), tr("Cue range")});
        scope->setCurrentIndex(2);
        form->addRow(tr("Hold applies to"), scope);
        auto hold = choice(tr("Hold ≥ 0.5"), step.control.holds[2]);
        connect(scope, &QComboBox::currentIndexChanged, &dialog, [&](int level) {
            hold->setCurrentIndex(hold->findData(quint64(step.control.holds[std::size_t(level)])));
        });
        using Release = core::sequence::CueRelease;
        const auto initial = step.control.release;
        auto *mode = new QComboBox;
        mode->addItems({tr("Stop"), tr("Pause"), tr("Fade to zero"), tr("Stop + recall preset")});
        mode->setCurrentIndex(int(initial.mode));
        form->addRow(tr("On hold loss · cue range"), mode);
        auto *seconds = new QDoubleSpinBox;
        seconds->setRange(.05, 120);
        seconds->setSuffix(" s");
        seconds->setValue(initial.seconds);
        form->addRow(tr("Fade duration"), seconds);
        auto *preset = new QComboBox;
        preset->addItem(tr("Choose a preset…"), quint64(0));
        for (const auto &item : show.presets()) preset->addItem(item.name, item.id);
        preset->setCurrentIndex(qMax(0, preset->findData(quint64(initial.snapshot))));
        form->addRow(tr("Release preset"), preset);
        const auto fields = [=] {
            form->setRowVisible(seconds, mode->currentIndex() == int(Release::Mode::Fade));
            form->setRowVisible(preset, mode->currentIndex() == int(Release::Mode::Preset));
        };
        connect(mode, &QComboBox::currentIndexChanged, &dialog, fields);
        fields();
        auto weight = choice(tr("Timeline weight"), step.control.weight);
        auto depth = new QSpinBox;
        depth->setRange(0,100);
        depth->setSuffix("%");
        depth->setValue(qRound(step.control.depth * 100));
        form->addRow(tr("Depth"), depth);
        form->addRow(new QLabel(tr("Only changed fields apply to the range.")));
        auto buttons = dialogButtons(dialog, *form);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
            if (mode->currentIndex() == int(Release::Mode::Preset) && preset->currentIndex() <= 0) {
                preset->showPopup();
                return;
            }
            dialog.accept();
        });
        connect(&seq, &Sequencer::changed, &dialog, &QDialog::reject);
        if (!dialog.exec() || seq.current() != originalList || list != originalList || seq.sequence(list).id != sequence.id) return;
        const int level = scope->currentIndex();
        const auto gate = hold->currentData().toULongLong();
        const auto mod = weight->currentData().toULongLong();
        const auto old = step.control;
        const Release release{Release::Mode(mode->currentIndex()), seconds->value(), preset->currentData().toULongLong()};
        for (int i = row; i < last->value(); ++i) {
            auto &cue = sequence.steps[std::size_t(i)];
            if (section->isModified()) cue.section = section->text().trimmed().toStdString();
            if (group->isModified()) cue.group = group->text().trimmed().toStdString();
            if (scene->isModified()) cue.scene = scene->text().trimmed().toStdString();
            if (release != initial) cue.control.release = release;
            if (mod != old.weight) cue.control.weight = mod;
            if (depth->value() != qRound(old.depth * 100)) cue.control.depth = depth->value()/100.;
        }
        if (gate != old.holds[std::size_t(level)]) sequence.assignHold(std::size_t(row), std::size_t(last->value()), std::size_t(level), gate);
        show.context().history.stack().push(new sequenceview::SetSequence(seq, list, seq.sequence(list), sequence, tr("Edit cue properties")));
    }
public:
    Score(Scenario &scenario, bool live, QWidget *parent) : QWidget(parent), show(scenario), seq(show.sequencer()) {
        auto layout = column(this);
        auto bar = new QHBoxLayout;
        layout->addLayout(bar);
        search->setPlaceholderText(tr("Find cue, section, variable or scene…"));
        filter->addItems({tr("All cues"), tr("On hold"), tr("Holds"), tr("Weighted"), tr("Scenes")});
        bar->addWidget(search, 1);
        bar->addWidget(filter);
        auto button = [&](QString title, auto fn) {
            auto *b = new QPushButton(title);
            bar->addWidget(b);
            connect(b, &QPushButton::clicked, this, fn);
        };
        auto *causal = new QPushButton(tr("Cause && effect"));
        causal->setObjectName("causalToggle");
        causal->setCheckable(true);
        bar->insertWidget(0, causal);
        auto *navigator = new QWidget;
        auto *nav = new QHBoxLayout(navigator);
        nav->setContentsMargins(0,0,0,0);
        bar->addWidget(navigator);
        auto *outer = bar;
        bar = nav;
        button(tr("Overview"), [this] { tree->collapseAll(); });
        button(tr("Groups"), [this] { tree->collapseAll(); tree->expandToDepth(0); });
        button(tr("All"), [this] { tree->expandAll(); });
        bar = outer;
        target->addItems({tr("Current cue"), tr("Next cue"), tr("Selected cue")});
        target->setCurrentIndex(live ? 0 : 2);
        target->hide();
        bar->addWidget(target);
        heading->setTextFormat(Qt::PlainText);
        heading->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        heading->hide();
        bar->addWidget(heading, 2);
        if (!live) button(tr("Properties…"), [this] { edit(); });
        button(tr("Load next"), [this] { if (inspected() >= 0) seq.loadAsNext(list, inspected()); });
        follow->setChecked(live);
        bar->addWidget(follow);
        bar->addWidget(status);
        layout->addWidget(strip);
        strip->setFixedHeight(22);
        strip->setCursor(Qt::PointingHandCursor);
        strip->setToolTip(tr("Jump to a cue without playing it · amber = on hold"));
        strip->select = [this](int i) {
            search->clear();
            filter->setCurrentIndex(0);
            follow->setChecked(false);
            focus(i);
            target->setCurrentIndex(2);
            refresh();
        };
        tree->setHeaderLabels({tr("Cue  /  action"), tr("Hold"), tr("Weight"), tr("Scene"), tr("State")});
        tree->setUniformRowHeights(true);
        tree->setIndentation(16);
        tree->header()->setStretchLastSection(false);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->setColumnWidth(1, 150);
        tree->setColumnWidth(2, 135);
        tree->setColumnWidth(3, 80);
        tree->setColumnWidth(4, 140);
        tree->setStyleSheet("QTreeView::item { height: 29px; }");
        pages->addWidget(tree);
        flow = table(this, {tr("Input   →"), tr("Condition / action   →"), tr("Output")});
        flow->setObjectName("causalFlow");
        flow->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        flow->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        flow->verticalHeader()->setDefaultSectionSize(34);
        pages->addWidget(flow);
        layout->addWidget(pages, 1);
        connect(causal, &QPushButton::toggled, this, [this, navigator](bool on) {
            pages->setCurrentIndex(on ? 1 : 0);
            navigator->setVisible(!on);
            search->setVisible(!on);
            filter->setVisible(!on);
            follow->setVisible(!on);
            heading->setVisible(on);
            target->setVisible(on);
            refresh();
        });
        connect(target, &QComboBox::currentIndexChanged, this, [this](int index) {
            if (index == 2 && pages->currentIndex()) follow->setChecked(false);
            refresh();
        });
        detail->setTextFormat(Qt::PlainText);
        detail->setWordWrap(true);
        detail->setMinimumHeight(36);
        auto foot = new QHBoxLayout;
        foot->addWidget(detail, 1);
        foot->addWidget(simulate);
        if (!live) {
            auto *validate = new QPushButton(tr("Check show"));
            foot->addWidget(validate);
            connect(validate, &QPushButton::clicked, this, &Score::check);
        }
        layout->addLayout(foot);
        connect(simulate, &QPushButton::clicked, this, [this] {
            QMenu menu(this);
            for (const auto &v : show.variables()) {
                auto source = v.source;
                if (!source.device) continue;
                auto sub = menu.addMenu(v.name + "   ·   " + source.path);
                for (double fraction : {0., .25, .5, .75, 1.}) {
                    const double raw = v.mapping ? std::lerp(v.inputLow, v.inputHigh, fraction) : fraction;
                    sub->addAction(QString::number(raw), this, [this, source, raw] {
                        if (show.simulation()) show.simulate(source, raw);
                    });
                }
            }
            menu.exec(simulate->mapToGlobal(QPoint(0,0)));
        });
        auto *shortcut = new QShortcut(QKeySequence("Ctrl+K"), this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, search, [this] { search->setFocus(); search->selectAll(); });
        connect(search, &QLineEdit::textChanged, this, [this] { refresh(); tree->expandAll(); });
        connect(filter, &QComboBox::currentIndexChanged, this, [this] { refresh(); tree->expandAll(); });
        connect(follow, &QCheckBox::toggled, this, [this] { previous = -2; refresh(); });
        connect(&seq, &Sequencer::changed, this, &Score::rebuild);
        connect(&seq, &Sequencer::positionChanged, this, [this] { if (list != seq.current()) rebuild(); });
        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
        timer->start(200);
        rebuild();
    }
};

} // namespace

QWidget *Scenario::scoreView(bool live, QWidget *parent)
{
    return new Score(*this, live, parent);
}

} // namespace pxs::scenario
