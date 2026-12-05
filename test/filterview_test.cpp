#include "pxs/FilterEditor.h"
#include "pxs/CurveLane.h"
#include "pxs/AdsrCurve.h"
#include "pxs/Theme.h"

#include <QApplication>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QLabel>
#include <QToolButton>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QListWidget>
#include <QMimeData>
#include <QProgressBar>
#include <QScrollBar>
#include <QtTest/QTest>
#include <QMouseEvent>
#include <QKeyEvent>
#include <cmath>
#include <cstdio>

using namespace pxs::filterview;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

static Signal measure()
{
    Signal s;
    s.title = "/face/jawOpen";
    s.text = [](double v) { return QString::number(v, 'f', 3); };
    return s;
}

static std::vector<QProgressBar *> bars(FilterEditor &editor)
{
    std::vector<QProgressBar *> shown;
    for (auto *bar : editor.findChildren<QProgressBar *>("signalValue"))
        if (bar->isVisibleTo(&editor)) shown.push_back(bar);
    return shown;
}

static void barsAndTrace()
{
    FilterEditor editor;
    editor.resize(320, 480);
    editor.show();
    CHECK(!editor.hasSignal() && bars(editor).empty());
    editor.setSignal(measure(), {});
    CHECK(bars(editor).size() == 1);
    auto *input = editor.findChild<QProgressBar *>("signalValue");
    auto *list = editor.findChild<QListWidget *>();
    CHECK(input && list && !list->isAncestorOf(input));
    if (!input || !list) return;
    QApplication::processEvents();
    const int inputTop = input->mapTo(&editor, QPoint()).y();
    FilterChain chain{InteractionStage::made(InteractionFilter::Average), InteractionStage::made(InteractionFilter::Hold)};
    editor.setSignal(measure(), chain);
    QApplication::processEvents();
    CHECK(bars(editor).size() == 1 && input->mapTo(&editor, QPoint()).y() == inputTop);
    CHECK(editor.findChildren<QProgressBar *>().size() == 3);
    auto *first = list->itemWidget(list->item(0))->findChild<QProgressBar *>("filterLevel");
    auto *last = list->itemWidget(list->item(1))->findChild<QProgressBar *>("filterLevel");
    CHECK(first && last);
    if (!first || !last) return;
    CHECK(first->size() == input->size() && first->mapTo(&editor, QPoint()).x() == input->mapTo(&editor, QPoint()).x());
    CHECK(first->property("role") == input->property("role"));
    editor.setTrace(true, 1.0, {0.25, 0.5});
    CHECK(input->format() == "1.000" && input->value() == 1000);
    CHECK(first->format() == "0.250" && first->value() == 250);
    CHECK(last->format() == "0.500" && last->value() == 500);
    editor.setTrace(false, 0, {});
    CHECK(input->format() == QString::fromUtf8("—"));

    editor.setSignal(measure(), FilterChain(16, chain.front()));
    QApplication::processEvents();
    auto *scroll = list->verticalScrollBar();
    CHECK(scroll->maximum() > 0);
    scroll->setValue(scroll->maximum());
    QApplication::processEvents();
    const auto *bottom = list->itemWidget(list->item(list->count() - 1))->findChild<QProgressBar *>("filterLevel");
    CHECK(bottom && bottom->size() == input->size() && bottom->mapTo(&editor, QPoint()).x() == input->mapTo(&editor, QPoint()).x());
    CHECK(input->mapTo(&editor, QPoint()).y() == inputTop);
}

static void sentValue()
{
    Signal s = measure();
    s.sent = [](double v) { return v >= 0.5 ? 1.0 : 0.0; }; // a switch
    s.text = [](double v) { return v >= 0.5 ? QString("on") : QString("off"); };
    FilterEditor editor;
    editor.show();
    editor.setSignal(s, {InteractionStage::made(InteractionFilter::Hold)});
    editor.setTrace(true, 0.7, {0.2});
    const auto *input = editor.findChild<QProgressBar *>("signalValue");
    const auto *last = editor.findChild<QProgressBar *>("filterLevel");
    CHECK(input && last && input->format() == "on" && last->format() == "off" && last->value() == 0);
}

static void editsAreTold()
{
    FilterEditor editor;
    editor.resize(320, 480);
    editor.show();
    int told = 0;
    FilterChain last;
    QObject::connect(&editor, &FilterEditor::chainChanged, [&](const FilterChain &c, bool) { ++told; last = c; });
    Signal s = measure();
    s.invert = {InteractionStage::made(InteractionFilter::Math)};
    editor.setSignal(s, {InteractionStage::made(InteractionFilter::Average)});
    auto *list = editor.findChild<QListWidget *>();
    CHECK(list && list->count() == 1);
    auto *card = list->itemWidget(list->item(0));
    CHECK(card);
    auto *remove = card->findChild<QWidget *>(); // the first widget of a card is not the button: look for it by accessible name
    for (auto *w : card->findChildren<QWidget *>())
        if (w->accessibleName() == "Remove filter") remove = w;
    QTest::mouseClick(remove, Qt::LeftButton);
    QTest::qWait(50);
    CHECK(told == 1 && last.empty() && list->count() == 0);
}

static void reorder()
{
    FilterEditor editor;
    editor.resize(320, 600);
    editor.show();
    FilterChain chain{InteractionStage::made(InteractionFilter::Average), InteractionStage::made(InteractionFilter::Hold),
                      InteractionStage::made(InteractionFilter::Delay)};
    FilterChain last;
    QObject::connect(&editor, &FilterEditor::chainChanged, [&](const FilterChain &c, bool) { last = c; });
    editor.setSignal(measure(), chain);
    auto *list = editor.findChild<QListWidget *>();
    // The first card dropped below the last one
    QMimeData mime;
    mime.setData("application/x-pxs-filter", "0");
    const QPoint where(list->viewport()->width() / 2, list->viewport()->height() - 2);
    QDragEnterEvent enter(where, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(list->viewport(), &enter);
    QDragMoveEvent move(where, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(list->viewport(), &move);
    QDropEvent drop(where, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(list->viewport(), &drop);
    QTest::qWait(100);
    CHECK(last.size() == 3 && last[2].kind == InteractionFilter::Average && last[0].kind == InteractionFilter::Hold);
}

static void richFilters()
{
    FilterEditor editor;
    editor.resize(360, 900);
    editor.show();
    QStringList texts, merges;
    QObject::connect(&editor, &FilterEditor::chainEdited, [&](const FilterChain &, const QString &t, const QString &m) { texts << t; merges << m; });
    int decorated = 0, extras = 0;
    Signal s = measure();
    s.decorate = [&](int, const QString &, QWidget *label, QWidget *field) { CHECK(field); ++decorated; };
    s.extra = [&](int, const InteractionStage &) -> QWidget * { ++extras; return new QWidget; };
    FilterChain chain{InteractionStage::made(InteractionFilter::Curve), InteractionStage::made(InteractionFilter::Envelope),
                      InteractionStage::made(InteractionFilter::Average)};
    editor.setSignal(s, chain);
    CHECK(editor.findChildren<pxs::curveview::CurveLane *>().size() == 1); // the curve editor of the Curve filter
    CHECK(editor.findChild<QWidget *>("adsrCurve") != nullptr); // the envelope in the hand
    CHECK(decorated > 0 && extras == 3);
    // The signal going into the curve marks it
    editor.setTrace(true, 0.4, {0.4, 0.4, 0.4});
    // The envelope sees the signal going in and the level coming out, and forgets them when the signal goes
    auto *adsr = static_cast<pxs::curveview::AdsrCurve *>(editor.findChild<QWidget *>("adsrCurve"));
    CHECK(adsr != nullptr && adsr->hasLive() && adsr->liveSamples() == 1);
    editor.setTrace(true, 0.5, {0.5, 0.9, 0.9});
    CHECK(adsr->liveSamples() == 2);
    editor.grab(); // painting the trace and the dot on the curve does not trip
    editor.setTrace(false, 0, {});
    CHECK(!adsr->hasLive() && adsr->liveSamples() == 0);
    // A name: shown with the type, and told
    editor.renameFilter(2, "Calm");
    CHECK(editor.chain()[2].name == "Calm" && texts.back() == "Rename Filter");
    // A setting edited as a drag: one merge key, and the last step final
    editor.editStage(2, [](InteractionStage &st) { st.a = 0.5; }, "Change Filter", "filter2/0", false);
    CHECK(texts.back() == "Change Filter" && merges.back() == "filter2/0" && editor.chain()[2].a == 0.5);
    // The ranges follow the chain
    FilterChain remapped{InteractionStage::remap(0, 0.3, 0, 1)};
    CHECK(FilterEditor::spanAfter(remapped, 0, 1, 1) == std::make_pair(0.0, 1.0));
    FilterChain clamped{InteractionStage::made(InteractionFilter::Clamp)};
    clamped[0].a = 0.2;
    clamped[0].b = 0.6;
    CHECK(FilterEditor::spanAfter(clamped, 0, 1, 1) == std::make_pair(0.2, 0.6));
    CHECK(FilterEditor::spanAfter(clamped, 0, 1, 0) == std::make_pair(0.0, 1.0)); // before it: as it comes in
    // The bar after the filters follows: a signal at the top of a clamp's range is full
    editor.setSignal(measure(), clamped);
    editor.setTrace(true, 0.6, {0.6});
    const auto *list = editor.findChild<QListWidget *>();
    const auto *last = list->itemWidget(list->item(0))->findChild<QProgressBar *>("filterLevel");
    CHECK(last && last->value() == 1000);
}

static void infos()
{
    for (int k = 0; k < kInteractionFilterCount; ++k) {
        const auto info = filterInfo(InteractionFilter(k));
        CHECK(filterGroups().contains(info.group));
    }
}

// The group's arrow folds the whole list; the search keeps the cards whose name holds its text
static void groupAndSearch()
{
    FilterEditor editor;
    editor.resize(320, 480);
    editor.show();
    editor.setSignal(measure(), {InteractionStage::made(InteractionFilter::Average), InteractionStage::made(InteractionFilter::Hold)});
    auto *list = editor.findChild<QListWidget *>();
    auto *group = editor.findChild<QToolButton *>("filtersGroupFold");
    auto *search = editor.findChild<QLineEdit *>("filterSearch");
    auto *first = editor.findChild<QLabel *>("filterName0");
    CHECK(list && group && search && first);
    QTest::mouseClick(group, Qt::LeftButton);
    QTest::qWait(20);
    CHECK(!list->isVisible());
    QTest::mouseClick(group, Qt::LeftButton);
    QTest::qWait(20);
    CHECK(list->isVisible());
    search->setText(first->text());
    CHECK(!list->item(0)->isHidden() && list->item(1)->isHidden() != list->item(0)->isHidden());
    search->clear();
    CHECK(!list->item(0)->isHidden() && !list->item(1)->isHidden());
}

// The curve editor's selection: several keys selected and moved together (in order, held by the keys around them), a
// rectangle over the keys, Delete for the selection, and the value axis it keeps (min, max, fit)
static void curveSelection()
{
    using pxs::curveview::CurveLane;
    // A lane 500 by 200: time 0..1 across (10 px margin), values 0..1 up (8 px)
    const auto fresh = [](CurveLane &lane) {
        lane.resize(500, 200);
        AnimTrack t;
        t.keys = {AnimKey{0.1, 0.2, 0}, AnimKey{0.3, 0.4, 0}, AnimKey{0.5, 0.6, 0}, AnimKey{0.9, 0.8, 0}};
        lane.setTrack(t, 1.0, 0.0, 1.0);
        lane.setView(0.0, 1.0, 0.0, 1.0);
    };
    const auto at = [](double t, double v) { return QPoint(int(std::lround(10 + t * 480)), int(std::lround(8 + (1 - v) * 184))); };
    const auto send = [](QWidget *w, QEvent::Type type, QPoint p, Qt::MouseButton b, Qt::KeyboardModifiers m) {
        QMouseEvent e(type, QPointF(p), QPointF(p), b, b == Qt::NoButton ? Qt::NoButton : b, m);
        QApplication::sendEvent(w, &e);
    };
    const auto press = [&](QWidget *w, QPoint p, Qt::KeyboardModifiers m = Qt::NoModifier) { send(w, QEvent::MouseButtonPress, p, Qt::LeftButton, m); };
    const auto move = [&](QWidget *w, QPoint p) { send(w, QEvent::MouseMove, p, Qt::NoButton, Qt::NoModifier); };
    const auto release = [&](QWidget *w, QPoint p) { send(w, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoModifier); };

    {   // Ctrl/⌘+click adds keys to the selection; a plain click on a key selects it alone
        CurveLane lane;
        fresh(lane);
        press(&lane, at(0.1, 0.2), Qt::ControlModifier); release(&lane, at(0.1, 0.2));
        press(&lane, at(0.3, 0.4), Qt::ControlModifier); release(&lane, at(0.3, 0.4));
        CHECK(lane.selection().size() == 2);
        press(&lane, at(0.5, 0.6)); release(&lane, at(0.5, 0.6));
        CHECK(lane.selection().size() == 1 && lane.selection()[0] == 2);
    }
    {   // A drag of a selected key moves the selection together, and stops against the unselected key after it
        CurveLane lane;
        fresh(lane);
        press(&lane, at(0.1, 0.2), Qt::ControlModifier); release(&lane, at(0.1, 0.2));
        press(&lane, at(0.3, 0.4), Qt::ControlModifier); release(&lane, at(0.3, 0.4));
        press(&lane, at(0.3, 0.4));
        move(&lane, at(0.4, 0.4));
        release(&lane, at(0.4, 0.4));
        const auto &k = lane.track().keys;
        CHECK(std::abs(k[0].t - 0.2) < 0.01 && std::abs(k[1].t - 0.4) < 0.01);
        CHECK(std::abs(k[2].t - 0.5) < 1e-9 && std::abs(k[3].t - 0.9) < 1e-9); // the others did not move
        press(&lane, at(0.4, 0.4));
        move(&lane, at(0.95, 0.4)); // far past the unselected key at 0.5: held there
        release(&lane, at(0.95, 0.4));
        CHECK(lane.track().keys[1].t < 0.5 + 1e-6 && lane.track().keys[0].t < lane.track().keys[1].t);
    }
    {   // Shift+drag over the empty place selects the keys inside the rectangle; Ctrl/⌘ adds to what was selected
        CurveLane lane;
        fresh(lane);
        press(&lane, at(0.1, 0.2), Qt::ControlModifier); release(&lane, at(0.1, 0.2));
        press(&lane, at(0.95, 0.05), Qt::ShiftModifier);
        move(&lane, at(0.45, 0.9));
        release(&lane, at(0.45, 0.9));
        CHECK(lane.selection().size() == 2 && lane.selection()[0] == 2 && lane.selection()[1] == 3); // key 0 stayed out, the Shift drag was a rectangle
    }
    {   // Delete removes the selection; Ctrl/⌘+A selects all
        CurveLane lane;
        fresh(lane);
        press(&lane, at(0.3, 0.4), Qt::ControlModifier); release(&lane, at(0.3, 0.4));
        press(&lane, at(0.9, 0.8), Qt::ControlModifier); release(&lane, at(0.9, 0.8));
        QTest::keyClick(&lane, Qt::Key_Delete);
        CHECK(lane.track().keys.size() == 2 && lane.selection().empty());
        QTest::keyClick(&lane, Qt::Key_A, Qt::ControlModifier);
        CHECK(lane.selection().size() == 2);
    }
    {   // The value axis: its min and max are set, a range that is not ascending is refused; fit shows the whole curve
        CurveLane lane;
        fresh(lane);
        lane.setValueRange(-1.0, 2.0);
        CHECK(lane.visibleLo() == -1.0 && lane.visibleHi() == 2.0);
        lane.setValueRange(3.0, 2.0);
        CHECK(lane.visibleLo() == -1.0 && lane.visibleHi() == 2.0);
        lane.setOwnView(true);
        lane.fitView();
        CHECK(lane.visibleLo() <= 0.2 && lane.visibleHi() >= 0.8 && lane.visibleHi() - lane.visibleLo() < 1.2);
    }
}


// The Add filter menu starts with a search field: typing lists the filters that match, flat; Return adds the first; empty, the groups
static void menuSearch()
{
    FilterEditor editor;
    editor.setSignal(measure(), {});
    auto *add = editor.findChild<QPushButton *>("addFilter");
    CHECK(add && add->menu());
    if (!add || !add->menu()) return;
    QMenu *menu = add->menu();
    auto *search = menu->findChild<QLineEdit *>("filterMenuSearch");
    CHECK(search != nullptr);
    if (!search) return;
    const auto shown = [menu] {
        QStringList names;
        for (QAction *a : menu->actions())
            if (a->objectName() == QLatin1String("filterMenuResult") && a->isVisible()) names << a->text();
        return names;
    };
    const auto groupsShown = [menu] {
        int n = 0;
        for (QAction *a : menu->actions()) n += a->menu() && a->isVisible();
        return n;
    };
    CHECK(shown().isEmpty() && groupsShown() > 0);
    search->setText(QStringLiteral("damp"));
    CHECK(shown() == QStringList{QStringLiteral("Damper")} && groupsShown() == 0);
    search->setText(QStringLiteral("zzz"));
    CHECK(shown().isEmpty());
    int added = 0;
    QObject::connect(&editor, &FilterEditor::chainChanged, [&added](const FilterChain &chain, bool) { added = int(chain.size()); });
    search->setText(QStringLiteral("toggle"));
    emit search->returnPressed();
    CHECK(added == 1 && editor.chain().size() == 1 && editor.chain().front().kind == InteractionFilter::Toggle);
    search->clear();
    CHECK(shown().isEmpty() && groupsShown() > 0);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    pxs::apply(app, pxs::graphite());
    barsAndTrace();
    groupAndSearch();
    sentValue();
    editsAreTold();
    reorder();
    richFilters();
    infos();
    curveSelection();
    menuSearch();
    if (failures) return 1;
    std::printf("filterview passed\n");
    return 0;
}
