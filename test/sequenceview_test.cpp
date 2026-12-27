// The cue list on screen (pxs/SequenceView.h): its rows from a sequence, an edit as an undo step, GO from the view, a step on its way
#include <pxs/LibraryTree.h>
#include <pxs/SequenceView.h>
#include <pxs/TimeText.h>

#include <QApplication>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QMimeData>
#include <QPushButton>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <cmath>

#include <cstdio>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace pxs;

namespace {

int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

class Host : public pxs::core::sequence::Host, public pxs::sequenceview::SequenceViewHost
{
public:
    std::vector<std::pair<quint64, pxs::core::timeline::Action>> controlled;
    BeatClock clock;
    void controlTimeline(std::uint64_t id, pxs::core::timeline::Action a, double, pxs::core::timeline::Loop, int) override { controlled.emplace_back(id, a); }
    double timelinePlayTime(std::uint64_t) const override { return 0; }
    double timelineRemaining(std::uint64_t) const override { return 0; }
    const BeatClock &beatClock() const override { return clock; }
    std::vector<std::pair<quint64, QString>> timelines() const override { return {{5, QStringLiteral("Intro")}, {6, QStringLiteral("Song")}}; }
    quint64 currentTimeline() const override { return 6; }
};

// Three plain cues in a view of their own
struct Three {
    Host host;
    Sequencer seq{host};
    QUndoStack undo;
    QWidget window;
    pxs::sequenceview::SequenceView *view = nullptr;
    QTableWidget *table = nullptr;
    Three()
    {
        seq.setTimeScale(0);
        Sequencer::Sequence s;
        for (const char *name : {"one", "two", "three"}) {
            Sequencer::Step step;
            step.description = name;
            step.timeline = 5;
            s.steps.push_back(step);
        }
        seq.add(s);
        seq.setCurrent(0);
        view = new pxs::sequenceview::SequenceView(seq, &host, &undo, &window);
        table = view->findChild<QTableWidget *>(QStringLiteral("sequenceSteps"));
        window.resize(900, 400);
        view->resize(900, 360);
        window.show();
        window.activateWindow();
        QApplication::processEvents();
    }
    std::string name(int row) const { return seq.sequence(0).steps[size_t(row)].description; }
};

void editsAndChangesFromElsewhere()
{
    { // the text of a cue is being typed; meanwhile another cue changes: what was typed is taken, the other change stays
        Three t;
        t.table->editItem(t.table->item(0, 0));
        auto *editor = t.table->viewport()->findChild<QLineEdit *>();
        check(editor && editor->hasFocus(), "a cue's text is typed in its cell");
        if (!editor) return;
        auto s = t.seq.sequence(0);
        s.steps[2].description = "elsewhere";
        t.seq.setSequence(0, s);
        editor->setText("typed");
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(editor, &enter);
        QApplication::processEvents();
        QApplication::processEvents();
        check(t.name(0) == "typed", "what was typed is taken");
        check(t.name(2) == "elsewhere", "a change made elsewhere while typing stays");
        check(t.table->item(2, 0)->text() == "elsewhere", "and it is shown once the typing is over");
    }
    { // a cue drives a timeline that is not there: an edit of another cue leaves its target
        Three t;
        auto s = t.seq.sequence(0);
        s.steps[1].timeline = 999;
        t.seq.setSequence(0, s);
        t.table->item(0, 0)->setText("renamed");
        QApplication::processEvents();
        check(t.name(0) == "renamed" && t.seq.sequence(0).steps[1].timeline == 999, "a target that is missing is not cleared by another edit");
    }
    { // a choice in a cell keeps the focus: the row follows it all the same, and its undo
        Three t;
        auto *action = qobject_cast<QComboBox *>(t.table->cellWidget(0, 2));
        action->setFocus();
        action->setCurrentIndex(int(pxs::core::timeline::Action::Seek));
        QApplication::processEvents();
        check(t.seq.sequence(0).steps[0].action == pxs::core::timeline::Action::Seek, "the action chosen is taken");
        check(t.table->item(0, 4)->flags() & Qt::ItemIsEditable, "the value of a seek can be edited at once");
        t.undo.undo();
        QApplication::processEvents();
        action = qobject_cast<QComboBox *>(t.table->cellWidget(0, 2));
        check(action->currentIndex() == int(pxs::core::timeline::Action::Play), "an undo is shown");
    }
}

// A cue on its way marks its own cells many times a second: what is typed in one of them stays
void typingInACueThatPlays()
{
    for (const int column : {0, 1}) {
        Three t;
        auto s = t.seq.sequence(0);
        s.steps[0].preWait = 10;
        t.seq.setSequence(0, s);
        t.seq.go();
        t.seq.advance(1);
        t.table->editItem(t.table->item(0, column));
        auto *cell = t.table->viewport()->findChild<QLineEdit *>();
        check(cell, "a cell of the cue that plays is edited");
        if (!cell) return;
        cell->selectAll();
        QTest::keyClicks(cell, "12");
        t.seq.advance(1);
        QTest::qWait(120);
        check(cell->text() == "12", "what is typed stays while the cue is on its way");
        QTest::keyClick(cell, Qt::Key_Return);
        QTest::qWait(20);
        const auto &step = t.seq.sequence(0).steps[0];
        check(column ? step.preWait == 12 : step.description == "12", "and it is taken");
    }
}

// Times finer than what a field shows: opening a cell, or applying another field of the inspector, does not round them
void timesAreNotRounded()
{
    Three t;
    auto s = t.seq.sequence(0);
    s.clockParam = "/clock";
    s.steps[0].preWait = 0.125;
    s.steps[0].postWait = 1.0 / 3;
    s.steps[0].at = 12.0 + 1.0 / 30;
    t.seq.setSequence(0, s);
    t.table->editItem(t.table->item(0, 1));
    if (auto *cell = t.table->viewport()->findChild<QLineEdit *>()) QTest::keyClick(cell, Qt::Key_Return);
    QTest::qWait(20);
    check(t.seq.sequence(0).steps[0].preWait == 0.125, "a cell opened and left keeps its time");
    std::unique_ptr<QWidget> panel;
    t.view->setInspectorSink([&](QWidget *details) { panel.reset(details); });
    t.view->inspectStep(0);
    panel->findChild<QLineEdit *>()->setText("renamed");
    panel->findChild<QPushButton *>(QStringLiteral("applyStep"))->click();
    const auto &step = t.seq.sequence(0).steps[0];
    check(step.description == "renamed" && step.preWait == 0.125 && step.postWait == 1.0 / 3 && step.at == 12.0 + 1.0 / 30,
          "a name applied from the inspector leaves the times");
}

// A cue put between two cues of a folder leaves two folders, each its own
void aFolderCutInTwo()
{
    Three t;
    auto s = t.seq.sequence(0);
    s.steps[0].folder = s.steps[1].folder = 4;
    t.seq.setSequence(0, s);
    QMimeData drag;
    drag.setData("application/x-pxs-timeline", QByteArray("6"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    const QPointF at(10, t.table->rowViewportPosition(1) + 2);
#else
    const QPoint at(10, t.table->rowViewportPosition(1) + 2);
#endif
    QDragEnterEvent enter(at, Qt::CopyAction, &drag, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(t.table->viewport(), &enter);
    QDropEvent drop(at, Qt::CopyAction, &drag, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(t.table->viewport(), &drop);
    const auto &steps = t.seq.sequence(0).steps;
    check(steps.size() == 4 && steps[1].timeline == 6 && steps[0].folder && steps[2].folder && steps[0].folder != steps[2].folder,
          "the two halves of a folder are no longer the same one");
}

// Delete is for the cue list when it has the focus, and takes all the cues selected
void deleteKey()
{
    Three t;
    const auto press = [](QWidget *to) {
        QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(to, &shortcut);
        QTest::keyClick(to, Qt::Key_Delete);
        QApplication::processEvents();
    };
    QPushButton other(&t.window);
    other.setFocusPolicy(Qt::StrongFocus);
    other.show();
    t.table->selectRow(0);
    other.setFocus();
    press(&other);
    check(t.seq.sequence(0).steps.size() == 3, "Delete elsewhere in the window leaves the cues");
    t.table->setFocus();
    t.table->selectRow(0);
    t.table->selectionModel()->select(t.table->model()->index(2, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    press(t.table);
    check(t.seq.sequence(0).steps.size() == 1 && t.name(0) == "two", "Delete removes the cues selected");
}

// A cue's menu is about that cue, wherever it is by the time something is chosen
// What a drop does, with one cue or several
void movedCues()
{
    const auto names = [](Three &t) {
        std::string all;
        for (const auto &step : t.seq.sequence(0).steps) all += step.description + " ";
        return all;
    };
    const auto select = [](Three &t, const std::vector<int> &rows) {
        t.table->clearSelection();
        for (const int row : rows) t.table->selectionModel()->select(t.table->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    };
    const auto move = [](Three &t, int target) { t.view->moveSelection(target); };
    const auto selected = [](Three &t) {
        std::set<int> rows;
        for (const auto &index : t.table->selectionModel()->selectedRows()) rows.insert(index.row());
        return rows;
    };
    Three t;
    select(t, {0, 1});
    move(t, 3);
    check(names(t) == "three one two ", "the selected cues move together, in their order");
    check(selected(t) == std::set<int>{1, 2}, "and stay selected");
    t.undo.undo();
    check(names(t) == "one two three ", "one undo puts them all back");
    select(t, {0, 2});
    move(t, 1);
    check(names(t) == "one three two ", "cues apart come together where they are dropped");
    t.undo.undo();
    const int edits = t.undo.index();
    select(t, {0, 1});
    for (const int target : {0, 1, 2}) move(t, target);
    check(t.undo.index() == edits, "dropped where they are, they change nothing");
    select(t, {2});
    move(t, 0);
    check(names(t) == "three one two ", "one cue alone moves as well");
}

void menuOfACueThatMoves()
{
    const auto choose = [](Three &t, int row, const char *entry, const std::function<void()> &meanwhile) {
        QTimer::singleShot(0, [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            check(menu, "a right click on a cue opens its menu");
            if (!menu) return;
            meanwhile();
            for (auto *action : menu->actions())
                if (action->text() == QLatin1String(entry)) action->trigger();
            menu->close();
        });
        emit t.table->customContextMenuRequested(QPoint(5, t.table->rowViewportPosition(row) + 5));
        QApplication::processEvents();
    };
    const auto withoutFirst = [](Three &t) {
        auto s = t.seq.sequence(0);
        s.steps.erase(s.steps.begin());
        t.seq.setSequence(0, s);
    };
    {
        Three t;
        choose(t, 1, "Delete step", [&] { withoutFirst(t); });
        check(t.seq.sequence(0).steps.size() == 1 && t.name(0) == "three", "the cue whose menu it is goes, not the one that took its row");
    }
    {
        Three t;
        choose(t, 1, "Play this step", [&] { withoutFirst(t); });
        check(t.seq.position() == 0, "the cue whose menu it is plays");
    }
    {
        Three t;
        choose(t, 0, "Delete step", [&] { withoutFirst(t); });
        check(t.seq.sequence(0).steps.size() == 2, "a cue that is gone already takes no other with it");
    }
}

// The library is made again (somebody stores a snapshot) while a group's menu is open: Rename is for that group's row, not the one that was there
void menuOfAGroupMadeAgain()
{
    using namespace pxs::sequenceview;
    constexpr int memberRole = Qt::UserRole, groupRole = Qt::UserRole + 1;
    LibraryGroups::Tree tree(2);
    tree[0].group = 1;
    tree[0].name = QStringLiteral("Act 1");
    tree[1].group = 2;
    tree[1].name = QStringLiteral("Act 2");
    bool filling = false;
    LibraryList list(memberRole, groupRole, "application/x-test-node");
    list.setColumnCount(2);
    const auto fill = [&] {
        filling = true;
        list.clear();
        for (const auto &node : tree) LibraryGroups::styleGroup(new QTreeWidgetItem(&list), node, groupRole, QStringLiteral("Snapshots"));
        filling = false;
    };
    LibraryGroups groups(&list, QStringLiteral("Snapshots"), {[&] { return tree; },
        [&](const LibraryGroups::Tree &, const LibraryGroups::Tree &after, const QString &) { tree = after; }, [](const LibraryGroups::Tree &) {},
        [&] { return filling; }, [] { return quint64(9); }});
    fill();
    list.resize(300, 200);
    list.show();
    QMenu menu;
    groups.fillMenu(menu, list.topLevelItem(1));
    std::swap(tree[0], tree[1]);
    fill();
    for (auto *action : menu.actions())
        if (action->text() == QLatin1String("Rename Group")) action->trigger();
    check(list.currentItem() == list.topLevelItem(0) && list.viewport()->findChild<QLineEdit *>(), "Rename opens the name of the group, on its new row");
    const QString name = tree[0].name;
    list.topLevelItem(0)->setText(0, QStringLiteral("  "));
    check(tree[0].name == name && list.topLevelItem(0)->text(0) == name, "an emptied name is not taken, and the row says the one it keeps");
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false); // the views come and go: a menu opened later still waits
    Host host;
    Sequencer seq(host);
    seq.setTimeScale(0); // the test moves time by hand
    Sequencer::Sequence s;
    Sequencer::Step a;
    a.description = "Intro";
    a.timeline = 5;
    a.preWait = 1;
    s.steps = {a};
    seq.add(s);
    seq.setCurrent(0);
    QUndoStack undo;
    pxs::sequenceview::SequenceView view(seq, &host, &undo);
    view.resize(900, 400);
    view.show();
    auto *poll = view.findChild<QTimer *>(QStringLiteral("sequenceProgress"));
    check(poll && !poll->isActive(), "no idle refresh");
    seq.go();
    check(poll->isActive(), "progress starts with a wait");
    view.hide();
    check(!poll->isActive(), "hidden view stops polling");
    view.show();
    check(poll->isActive(), "progress resumes on show");
    seq.stopAll();
    seq.setPosition(-1);
    check(!poll->isActive(), "no polling after stop");
    auto *table = view.findChild<QTableWidget *>();
    check(table && table->rowCount() == 1, "a row for the step");
    auto *timeline = qobject_cast<QComboBox *>(table->cellWidget(0, 3));
    check(timeline && timeline->currentText() == QLatin1String("Intro") && timeline->count() == 3, "its timeline among the host's");
    check(table->item(0, 1)->data(Qt::EditRole).toDouble() == 1.0 && pxs::secondsText(1) == QLatin1String("1.0") &&
              pxs::secondsText(65) == QLatin1String("1:05.0") && pxs::secondsText(59.96) == QLatin1String("1:00.0") &&
              pxs::secondsText(INFINITY) == QStringLiteral("\u221e"),
          "its pre-wait, as the list shows times");

    auto *header = table->horizontalHeader();
    const int oldStepWidth = header->sectionSize(0);
    const int oldWaitWidth = header->sectionSize(1);
    const QPointF handle(header->sectionViewportPosition(0) + oldStepWidth - 1, header->height() / 2);
    const auto mouse = [&](QEvent::Type type, const QPointF &point, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, point, header->viewport()->mapToGlobal(point.toPoint()), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(header->viewport(), &event);
    };
    mouse(QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, handle + QPointF(22, 0), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, handle + QPointF(22, 0), Qt::LeftButton, Qt::NoButton);
    check(header->sectionSize(0) == oldStepWidth + 22 && header->sectionSize(1) == oldWaitWidth,
          "dragging the separator resizes only its column");

    // A timeline dragged below the last cue is inserted as an undoable step.
    QMimeData timelineDrag;
    timelineDrag.setData("application/x-pxs-timeline", QByteArray("6"));
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    const QPointF dropAt(10, table->rowHeight(0) + 10);
#else
    const QPoint dropAt(10, table->rowHeight(0) + 10);
#endif
    QDragEnterEvent enter(dropAt, Qt::CopyAction, &timelineDrag, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(table->viewport(), &enter);
    check(enter.isAccepted(), "timeline drag accepted");
    QDropEvent drop(dropAt, Qt::CopyAction, &timelineDrag, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(table->viewport(), &drop);
    check(seq.sequence(0).steps.size() == 2 && seq.sequence(0).steps[1].timeline == 6 && undo.count() == 1, "a step made, on the current timeline, undoable");
    check(table->rowCount() == 2, "its row");
    undo.undo();
    check(seq.sequence(0).steps.size() == 1 && table->rowCount() == 1, "undone");

    // GO: the step's pre-wait fills its cell, then its timeline plays
    QPushButton *go = view.findChild<QPushButton *>(QStringLiteral("go"));
    check(go && go->isEnabled(), "GO enabled");
    if (go) go->click();
    seq.advance(0.5);
    QApplication::processEvents();
    QTimer::singleShot(80, &app, &QApplication::quit);
    app.exec(); // the view polls the steps on their way
    const QVariant half = table->item(0, 1)->data(Qt::UserRole + 1);
    check(half.isValid() && std::abs(half.toDouble() - 0.5) < 0.05, "half its pre-wait gone by, shown");
    seq.advance(0.6);
    check(!host.controlled.empty() && host.controlled.back().first == 5 && host.controlled.back().second == pxs::core::timeline::Action::Play, "then its timeline plays");

    // Load as Next
    seq.stopAll();
    Sequencer::Step b;
    b.description = "Outro";
    b.timeline = 6;
    s = seq.sequence(0);
    s.steps.push_back(b);
    seq.setSequence(0, s);
    view.rebuild();
    QString inspected;
    int inspections = 0;
    view.setInspectorSink([&](QWidget *details) {
        const auto *name = details->findChild<QLineEdit *>();
        inspected = name ? name->text() : QString();
        ++inspections;
        delete details;
    });
    table->setCurrentCell(0, 0);
    QApplication::processEvents();
    const auto press = [&](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QApplication::sendEvent(table, &event);
        QApplication::processEvents();
    };
    press(Qt::Key_Down);
    check(table->currentRow() == 1 && inspected == QLatin1String("Outro"), "Down shows the next step in the inspector");
    const int beforeRight = inspections;
    press(Qt::Key_Right);
    check(inspections == beforeRight, "moving within the same row keeps the inspector");
    press(Qt::Key_Up);
    check(table->currentRow() == 0 && inspected == QLatin1String("Intro"), "Up shows the previous step in the inspector");

    check(seq.position() == 0 && seq.next() == 1, "next is 1 after playing 0");
    check(seq.loadAsNext(0, 0), "loadAsNext succeeds");
    check(seq.next() == 0, "loadAsNext sets next to 0");

    editsAndChangesFromElsewhere();
    typingInACueThatPlays();
    timesAreNotRounded();
    aFolderCutInTwo();
    deleteKey();
    movedCues();
    menuOfACueThatMoves();
    menuOfAGroupMadeAgain();

    if (failures) std::fprintf(stderr, "sequenceview: %d failure(s)\n", failures);
    else std::puts("sequenceview: ok");
    return failures ? 1 : 0;
}
