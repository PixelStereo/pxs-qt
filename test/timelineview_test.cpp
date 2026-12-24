// The timeline editor, on a host of its own: it shows what the host holds, and what it edits goes back to the host
#include <pxs/FlowLayout.h>
#include <pxs/TimelineEditor.h>

#include <QApplication>
#include <algorithm>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QSlider>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QTimer>

#include <cstdio>

using namespace pxs;
using namespace pxs::interaction;

using namespace pxs::timelineview;
using namespace pxs::timeline;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

namespace {

// One number to drive, "level", from 0 to 10
class Host : public pxs::core::animation::Host {
public:
    std::vector<double> filterValues;
    bool animationFilterSignal(const pxs::core::animation::Player::Key &, double *input, std::vector<double> *after) const override
    {
        if (filterValues.empty()) return false;
        *input = 0.5;
        *after = filterValues;
        return true;
    }
    std::vector<ParamInfo> animatableParams(std::uint64_t) const override
    {
        ParamInfo p;
        p.path = "level";
        p.label = "Output › Level";
        p.min = p.lo = 0;
        p.max = p.hi = 10;
        p.animatable = true;
        return {p};
    }
    bool animParamValue(std::uint64_t, const std::string &path, double *value) const override
    {
        if (path != "level") return false;
        *value = 2.5;
        return true;
    }
};

// The timeline lives here, in memory
class Editor : public AnimEditor
{
public:
    Editor(pxs::core::animation::Host *host, pxs::core::animation::Animation *timeline)
        : AnimEditor(host, nullptr, Layout::Side, false), m_timeline(timeline)
    {
    }
    int stores = 0;
    std::vector<pxs::core::timeline::Action> actions;
    double lastTime = 0;

protected:
    bool fetchPlayback(AnimationPlayback *a) const override
    {
        a->id = m_timeline->id;
        a->state = m_timeline->state;
        a->loop = m_timeline->loop;
        a->duration = m_timeline->duration;
        a->position = m_timeline->position();
        a->clock = m_timeline->clock;
        a->played = m_timeline->played();
        a->tracks = int(m_timeline->tracks.size());
        return true;
    }
    bool fetch(pxs::core::animation::Animation *a) const override
    {
        *a = *m_timeline;
        return true;
    }
    void store(const pxs::core::animation::Animation &, const pxs::core::animation::Animation &after, const QString &, const QString &) override
    {
        *m_timeline = after;
        ++stores;
    }
    void control(pxs::core::timeline::Action action, double time) override
    {
        actions.push_back(action);
        lastTime = time;
    }

private:
    pxs::core::animation::Animation *m_timeline;
};

static pxs::core::animation::Track named(const char *name)
{
    pxs::core::animation::Track track;
    track.name = name;
    track.path = "level";
    track.keys = {pxs::core::timeline::Key{0, 1, 0}, pxs::core::timeline::Key{2, 3, 0}};
    return track;
}

static QLineEdit *nameField(Editor &editor, const QString &name)
{
    for (auto *field : editor.findChildren<QLineEdit *>())
        if (field->text() == name && field->isVisibleTo(&editor)) return field;
    return nullptr;
}

// A name being typed when its row goes away: it is not written to the track that takes its place, nor past the end
static void nameTypedWhileTheRowGoes(pxs::core::animation::Host &host)
{
    for (const bool another : {false, true}) {
        pxs::core::animation::Animation timeline;
        timeline.id = 1;
        timeline.duration = 4;
        timeline.tracks = {named("one"), named("two")};
        Editor editor(&host, &timeline);
        editor.resize(900, 600);
        editor.show();
        editor.activateWindow();
        editor.reload();
        QApplication::processEvents();
        QLineEdit *field = nameField(editor, another ? QStringLiteral("one") : QStringLiteral("two"));
        CHECK(field);
        if (!field) return;
        field->setFocus();
        CHECK(field->hasFocus());
        field->selectAll();
        field->insert(QStringLiteral("typed"));
        if (another) { // the application shows another animation
            timeline.id = 2;
            timeline.tracks = {named("other")};
            editor.reload();
            CHECK(timeline.tracks.size() == 1 && timeline.tracks.front().name == "other");
        } else {
            editor.deleteTrack(1);
            CHECK(timeline.tracks.size() == 1 && timeline.tracks.front().name == "one");
        }
        QApplication::processEvents();
        CHECK(timeline.tracks.front().name == (another ? "other" : "one"));
    }
}

// The keys go (an undo, a remote message) while the menu of the first one is open
static void keysGoneWhileTheMenuIsOpen()
{
    pxs::core::animation::Track track = named("t"), color = track;
    color.color = true;
    CurveLane curve;
    ColorLane colors;
    curve.setTrack(track, 4, 0, 10);
    curve.setView(0, 4, 0, 10);
    colors.setTrack(color, 4);
    colors.setView(0, 4);
    track.keys.clear();
    track.keys.shrink_to_fit();
    color.keys = track.keys;
    int edits = 0;
    QObject::connect(&curve, &CurveLane::edited, &curve, [&] { ++edits; });
    QObject::connect(&colors, &ColorLane::edited, &colors, [&] { ++edits; });
    for (QWidget *lane : {static_cast<QWidget *>(&curve), static_cast<QWidget *>(&colors)}) {
        lane->resize(600, 120);
        lane->show();
        QAction *start = nullptr;
        for (int y = 0; y < lane->height() && !start; y += 4) {
            const QPoint at(CurveLane::kMargin, y);
            QContextMenuEvent ask(QContextMenuEvent::Mouse, at, lane->mapToGlobal(at));
            QApplication::sendEvent(lane, &ask);
            for (QAction *action : lane->findChildren<QAction *>())
                if (action->text() == QStringLiteral("Start from the current value")) start = action;
        }
        CHECK(start);
        if (!start) continue;
        const auto *menu = qobject_cast<QMenu *>(start->parent());
        CHECK(menu && menu->isVisible());
        if (lane == &curve) curve.setTrack(track, 4, 0, 10);
        else colors.setTrack(color, 4);
        start->trigger();
        CHECK(edits == 0);
    }
}

// Two fingers never go quite straight: what goes mostly up or down scrolls the tracks, on every kind of lane
static void aSlantedWheelScrollsTheTracks()
{
    CurveLane curve;
    ColorLane colors;
    EventLane events;
    int pans = 0;
    const auto panned = [&] { ++pans; };
    QObject::connect(&curve, &CurveLane::panTime, &curve, panned);
    QObject::connect(&colors, &ColorLane::panTime, &colors, panned);
    QObject::connect(&events, &EventLane::panTime, &events, panned);
    for (QWidget *lane : {static_cast<QWidget *>(&curve), static_cast<QWidget *>(&colors), static_cast<QWidget *>(&events)}) {
        lane->resize(600, 120);
        const auto turn = [&](QPoint delta) {
            QWheelEvent wheel(QPointF(300, 60), QPointF(300, 60), QPoint(), delta, Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
            QApplication::sendEvent(lane, &wheel);
            return wheel.isAccepted();
        };
        pans = 0;
        CHECK(!turn({3, 40}) && pans == 0);
        CHECK(turn({40, 0}) && pans == 1);
    }
}

// A key added is the one selected, however many the lane already holds: Delete takes that one off again
static void theKeyAddedIsSelected()
{
    EventLane lane;
    pxs::core::animation::Track track;
    track.mode = pxs::core::animation::Mode::Events;
    lane.setTrack(track, 4);
    lane.setView(0, 4);
    lane.resize(600, 120);
    lane.show();
    QObject::connect(&lane, &EventLane::edited, &lane, [&](const pxs::core::animation::Track &t) { track = t; });
    const auto mouse = [&lane](QEvent::Type type, double x, Qt::MouseButtons buttons) {
        const QPointF at(x, 40);
        QMouseEvent event(type, at, lane.mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(&lane, &event);
    };
    for (std::size_t i = 0; i < 9; ++i) { // the vector of keys moves several times on the way
        for (const double x : {40. + 50 * double(i), 60. + 50 * double(i)}) {
            mouse(QEvent::MouseButtonPress, x, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, x, Qt::NoButton);
        }
        CHECK(track.keys.size() == i + 2);
        const double kept = track.keys[i].t;
        QKeyEvent remove(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(&lane, &remove);
        CHECK(track.keys.size() == i + 1 && track.keys.back().t == kept);
    }
}

// The arguments of a flag: a decimal comma is one, and what is no number is not sent as 0
static void anArgumentTyped()
{
    EventLane lane;
    pxs::core::animation::Track track;
    track.mode = pxs::core::animation::Mode::Events;
    track.keys = {pxs::core::timeline::Key{1, 0, 0}};
    track.keys.front().args = {pxs::core::Value(1.f)};
    lane.setTrack(track, 4);
    lane.setView(0, 4);
    lane.resize(600, 120);
    lane.show();
    std::vector<pxs::core::ValueList> sent;
    QObject::connect(&lane, &EventLane::edited, &lane, [&](const pxs::core::animation::Track &t) { sent.push_back(t.keys.front().args); });
    const QPoint at(CurveLane::kMargin + (600 - 2 * CurveLane::kMargin) / 4, 40);
    QContextMenuEvent ask(QContextMenuEvent::Mouse, at, lane.mapToGlobal(at));
    QApplication::sendEvent(&lane, &ask);
    QAction *arguments = nullptr;
    for (QAction *action : lane.findChildren<QAction *>())
        if (action->text() == QStringLiteral("Arguments…")) arguments = action;
    CHECK(arguments);
    if (!arguments) return;
    QTimer::singleShot(0, &lane, [] {
        QWidget *dialog = QApplication::activeModalWidget();
        CHECK(dialog);
        if (!dialog) return;
        auto *field = dialog->findChild<QLineEdit *>();
        auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
        field->setText(QStringLiteral("fast"));
        ok->click();
        CHECK(dialog->isVisible());
        field->setText(QStringLiteral("0,5"));
        ok->click();
        CHECK(!dialog->isVisible());
        if (dialog->isVisible()) dialog->close();
    });
    arguments->trigger();
    CHECK(sent.size() == 1 && sent[0].size() == 1 && sent[0][0] == pxs::core::Value(0.5f));
}

// A row that wraps takes the height of its rows, and a hidden widget no room at all
static void theFlowOfARow()
{
    QWidget row;
    auto *flow = new pxs::FlowLayout(&row, 6);
    flow->setContentsMargins(10, 10, 10, 10);
    std::vector<QWidget *> widgets;
    for (int i = 0; i < 3; ++i) {
        widgets.push_back(new QWidget);
        widgets.back()->setFixedSize(50, 20);
        flow->addWidget(widgets.back());
    }
    widgets[1]->hide();
    row.resize(200, 40);
    row.show();
    QApplication::processEvents();
    CHECK(flow->heightForWidth(200) == 40 && flow->heightForWidth(70) == 66);
    CHECK(widgets[0]->x() == 10 && widgets[2]->x() == 66);
}

// Two quick right clicks on a key ask for its menu: only the left button deletes it with a double click
static void onlyTheLeftButtonDeletesAKey()
{
    for (const auto button : {Qt::RightButton, Qt::LeftButton}) {
        CurveLane curve;
        curve.setTrack(named("t"), 4, 0, 10);
        curve.setView(0, 4, 0, 10);
        curve.resize(600, 120);
        curve.show();
        int edits = 0;
        QObject::connect(&curve, &CurveLane::edited, &curve, [&] { ++edits; });
        for (int y = 0; y < curve.height() && !edits; y += 4) {
            const QPointF at(CurveLane::kMargin, y);
            QMouseEvent click(QEvent::MouseButtonDblClick, at, curve.mapToGlobal(at), button, button, Qt::NoModifier);
            QApplication::sendEvent(&curve, &click);
        }
        CHECK(edits == (button == Qt::LeftButton ? 1 : 0));
    }
}

// The keys change (an undo, a remote message) while the color of one is being picked: it is not written past the end
static void colorKeyGoneWhilePicking()
{
    pxs::core::animation::Track track;
    track.color = true;
    for (int i = 0; i < 3; ++i) {
        pxs::core::timeline::Key key{double(i), 0, 0};
        key.rgb = {1, 0, 0};
        track.keys.push_back(key);
    }
    ColorLane lane;
    lane.setTrack(track, 4);
    lane.setView(0, 4);
    lane.resize(600, 40);
    lane.show();
    int edits = 0;
    QObject::connect(&lane, &ColorLane::edited, &lane, [&edits] { ++edits; });
    bool opened = false;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &lane, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        opened = true;
        timer.stop();
        auto shorter = track;
        shorter.keys.resize(1);
        shorter.keys.shrink_to_fit();
        lane.setTrack(shorter, 4);
        dialog->accept();
    });
    timer.start(10);
    for (int x = lane.width() - 1; x >= 0 && !opened; --x) { // a double click on the last key
        const QPointF at(x, lane.height() / 2.0);
        QMouseEvent click(QEvent::MouseButtonDblClick, at, lane.mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&lane, &click);
    }
    CHECK(opened);
    CHECK(edits == 0);
}

// Fit and All change what is seen of the axis shown, not the axis: once the rows are made again (an undo, another duration), it is still this one
static void theAxisShownStaysAfterAFit(pxs::core::animation::Host &host)
{
    pxs::core::animation::Animation timeline;
    timeline.id = 1;
    pxs::core::animation::Track point;
    point.name = "point";
    point.path = "position";
    point.axes = {named("x"), named("y")};
    timeline.tracks = {point};
    CHECK(timeline.tracks.front().isPoint());
    for (const auto *button : {"Fit", "All"}) {
        Editor editor(&host, &timeline);
        editor.resize(900, 400);
        editor.show();
        editor.reload();
        QApplication::processEvents();
        const auto axis = [&editor] {
            QComboBox *shown = nullptr;
            for (auto *box : editor.findChildren<QComboBox *>(QStringLiteral("xyAnimationAxis")))
                if (box->isVisibleTo(&editor)) shown = box;
            return shown;
        };
        CHECK(axis());
        if (!axis()) return;
        axis()->setCurrentIndex(1);
        emit axis()->activated(1);
        for (auto *b : editor.findChildren<QPushButton *>())
            if (b->text() == QLatin1String(button)) b->click();
        timeline.duration += 1;
        editor.reload();
        QApplication::processEvents();
        CHECK(axis() && axis()->currentIndex() == 1);
    }
}

// A key put before the one that starts from the current value: that one is not the first any more, and says so
static void onlyTheFirstKeyStartsFromTheCurrentValue()
{
    auto track = named("t");
    track.keys.front().t = 1;
    track.keys.front().isCurrentValue = true;
    CurveLane curve;
    curve.setTrack(track, 4, 0, 10);
    curve.setView(0, 4, 0, 10);
    curve.resize(600, 120);
    curve.show();
    pxs::core::animation::Track edited;
    QObject::connect(&curve, &CurveLane::edited, &curve, [&](const pxs::core::animation::Track &t, int) { edited = t; });
    const QPointF at(CurveLane::kMargin + 20, 60);
    QMouseEvent press(QEvent::MouseButtonPress, at, curve.mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&curve, &press);
    CHECK(edited.keys.size() == 3 && !edited.keys[0].isCurrentValue && !edited.keys[1].isCurrentValue);
}

// 12 passes typed: they are not 1 pass on the way there, which would end what plays
static void passesTypedAreTakenWhole(pxs::core::animation::Host &host)
{
    pxs::core::animation::Animation timeline;
    timeline.id = 1;
    timeline.loop = pxs::core::timeline::Loop::Loop;
    timeline.tracks = {named("one")};
    Editor editor(&host, &timeline);
    editor.resize(900, 300);
    editor.show();
    editor.activateWindow();
    editor.reload();
    QApplication::processEvents();
    QSpinBox *passes = nullptr;
    for (auto *box : editor.findChildren<QSpinBox *>())
        if (box->specialValueText() == QStringLiteral("∞")) passes = box;
    CHECK(passes && passes->isEnabled());
    if (!passes) return;
    passes->setFocus();
    passes->selectAll();
    const auto type = [passes](int key, const QString &text) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text), release(QEvent::KeyRelease, key, Qt::NoModifier, text);
        QApplication::sendEvent(passes, &press);
        QApplication::sendEvent(passes, &release);
    };
    type(Qt::Key_1, QStringLiteral("1"));
    CHECK(timeline.repeat == 0);
    type(Qt::Key_2, QStringLiteral("2"));
    type(Qt::Key_Return, QStringLiteral("\r"));
    CHECK(timeline.repeat == 12);
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Host host;
    pxs::core::animation::Animation timeline;
    timeline.id = 1;
    pxs::core::animation::Track t;
    t.path = "level";
    t.oscillating = true;
    t.oscillator.wave = pxs::core::timeline::Wave::Sine;
    timeline.tracks.push_back(t);

    Editor editor(&host, &timeline);
    editor.reload();
    editor.addOverlayControls();
    editor.resize(900, 300);
    editor.show();
    app.processEvents();

    // The wave of the track: chosen in its menu, it goes to the host
    const auto waveMenu = [&] {
        QComboBox *found = nullptr;
        for (QComboBox *box : editor.findChildren<QComboBox *>())
            if (box->isVisibleTo(&editor) && box->count() == pxs::core::timeline::kWaveCount && box->itemText(1) == animWaveName(pxs::core::timeline::Wave::Triangle)) found = box;
        return found;
    };
    QComboBox *waves = waveMenu();
    CHECK(waves);
    if (waves) {
        CHECK(waves->currentIndex() == int(pxs::core::timeline::Wave::Sine));
        emit waves->activated(int(pxs::core::timeline::Wave::Saw));
        CHECK(timeline.tracks.front().oscillator.wave == pxs::core::timeline::Wave::Saw);
        CHECK(editor.stores >= 1);
    }

    // What the host holds now is shown when it reloads
    timeline.tracks.front().oscillator.wave = pxs::core::timeline::Wave::Square;
    timeline.duration = 7;
    editor.reload();
    app.processEvents(); // the rows made again: the old ones go
    waves = waveMenu();
    CHECK(waves && waves->currentIndex() == int(pxs::core::timeline::Wave::Square));
    bool durationShown = false;
    for (QDoubleSpinBox *box : editor.findChildren<QDoubleSpinBox *>())
        if (box->value() == 7) durationShown = true;
    CHECK(durationShown);

    // The menu of the numbers a track can drive, by category
    const auto params = animationMenuParams(&host, 0);
    CHECK(params.size() == 1 && params.front().path == "level");
    CHECK(animWaveName(pxs::core::timeline::Wave::Square) == "Step (square)");

    // Overlay selection changes the editable lane without writing to either curve.
    t.oscillating = true;
    t.oscillator.center = 2;
    t.oscillator.amplitude = 0;
    auto other = t;
    other.oscillator.center = 8;
    timeline.tracks = {t, other};
    editor.reload();
    app.processEvents();
    auto *overlay = editor.findChild<QCheckBox *>("overlayTracks");
    auto *picker = editor.findChild<QComboBox *>("overlayEditTrack");
    auto *clickSelect = editor.findChild<QCheckBox *>("overlayClickSelect");
    CHECK(overlay && picker && clickSelect);
    if (overlay && picker && clickSelect) {
        overlay->setChecked(true);
        app.processEvents();
        const auto editorLane = [&]() -> pxs::curveview::CurveLane * {
            pxs::curveview::CurveLane *visible = nullptr;
            for (auto *lane : editor.findChildren<pxs::curveview::CurveLane *>())
                if (lane->isVisibleTo(&editor)) {
                    CHECK(!visible);
                    visible = lane;
                }
            return visible;
        };
        const auto clickValue = [&](double value) {
            auto *lane = editorLane();
            CHECK(lane);
            if (!lane) return;
            const double lo = t.oscillator.center - 1e-6, hi = other.oscillator.center + 1e-6;
            const QPointF point(lane->width() / 2., 8 + (hi - value) / (hi - lo) * (lane->height() - 16));
            QMouseEvent event(QEvent::MouseButtonPress, point, lane->mapToGlobal(point.toPoint()),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(lane, &event);
            app.processEvents();
        };
        const int before = editor.stores;
        picker->setCurrentIndex(1);
        CHECK(editorLane() && editorLane()->track().oscillator.center == 8);
        clickValue(2);
        CHECK(picker->currentIndex() == 0);
        clickSelect->setChecked(false);
        clickValue(8);
        CHECK(picker->currentIndex() == 0 && editor.stores == before);
    }

    // The unfiltered meter is present without a filter, on the curve's own scale.
    t.oscillator.center = 0.5;
    t.oscillator.amplitude = 0.5;
    timeline.tracks = {t};
    editor.reload();
    app.processEvents();
    const auto visibleMeters = [&](const QString &name) {
        QList<QSlider *> visible;
        for (auto *meter : editor.findChildren<QSlider *>(name))
            if (meter->isVisibleTo(&editor)) visible.append(meter);
        return visible;
    };
    editor.poll();
    auto outputs = visibleMeters(QStringLiteral("animationTimelineSignal"));
    CHECK(outputs.size() == 1 && outputs.front()->value() == 500);
    CHECK(outputs.size() == 1 && outputs.front()->accessibleDescription() == QStringLiteral("Range: 0 to 1"));
    CHECK(visibleMeters(QStringLiteral("animationFilterSignal")).empty());

    timeline.tracks[0].filters.push_back(pxs::core::interaction::Stage::remap(0, 1, 0, 255));
    auto clamp = pxs::core::interaction::Stage::made(InteractionFilter::Clamp);
    clamp.a = 0;
    clamp.b = 200;
    timeline.tracks[0].filters.push_back(clamp);
    host.filterValues = {127.5, 127.5};
    editor.reload();
    app.processEvents();
    editor.poll();
    outputs = visibleMeters(QStringLiteral("animationTimelineSignal"));
    CHECK(outputs.size() == 1 && outputs.front()->value() == 500);
    // The chain is the shared filter editor's: a card per filter, in order (its bars show the values)
    // The selected track's filters are in the inspector's panel (the row has none)
    QList<QWidget *> cards = editor.filterPanel()->findChildren<QWidget *>("filterCard");
    CHECK(cards.size() == 2);
    CHECK(editor.findChildren<QWidget *>("filterCard").size() == 2);
    CHECK(editor.findChild<QWidget *>("animationFilters") != nullptr);
    CHECK(outputs.size() == 1 && outputs.front()->value() == 500);
    CHECK(visibleMeters(QStringLiteral("animationFilterSignal")).empty());

    // In the rows: each track shows its own chain under its lane, the panel none, and a click on a row does not move them
    {
        pxs::core::animation::Track second = timeline.tracks[0];
        second.filters = {pxs::core::interaction::Stage::remap(0, 1, 0, 100)};
        timeline.tracks.push_back(second);
        editor.setFiltersInRows(true);
        editor.reload();
        app.processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // what the rows let go of
        const auto chains = editor.findChildren<QWidget *>("animationFilters");
        CHECK(chains.size() == 2); // one for each track
        QList<int> cardCounts;
        for (auto *chain : chains) cardCounts.append(int(chain->findChildren<QWidget *>("filterCard").size()));
        std::sort(cardCounts.begin(), cardCounts.end());
        CHECK(cardCounts == QList<int>({1, 2}));
        for (auto *chain : chains) CHECK(!editor.filterPanel()->isAncestorOf(chain));
        CHECK(editor.filterPanel()->findChildren<QWidget *>("filterCard").empty());
        editor.setFiltersInRows(false);
        app.processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(editor.findChildren<QWidget *>("filterCard").size() == 2); // the panel again: the selected track's
        timeline.tracks.pop_back();
        editor.reload();
        app.processEvents();
    }

    // Navigate by timeline position even when a ping-pong pass runs backwards.
    t.oscillating = false;
    t.keys = {{1, 2}, {4, 3}, {6, 2}};
    timeline.tracks = {t};
    timeline.duration = 7;
    pxs::core::animation::Track disabled = timeline.tracks.front();
    disabled.enabled = false;
    disabled.keys = {{3, 2}};
    timeline.tracks.push_back(disabled);
    timeline.loop = pxs::core::timeline::Loop::PingPong;
    timeline.state = pxs::core::timeline::State::Paused;
    timeline.clock = 12; // second pass, at 2 s of a 7 s timeline
    editor.reload();
    QPushButton *next = nullptr;
    QPushButton *previous = nullptr;
    for (auto *button : editor.findChildren<QPushButton *>()) {
        if (button->accessibleName() == "Next keyframe") next = button;
        if (button->accessibleName() == "Previous keyframe") previous = button;
    }
    CHECK(next && previous);
    if (next && previous) {
        next->click();
        CHECK(!editor.actions.empty() && editor.actions.back() == pxs::core::timeline::Action::Seek && editor.lastTime == 10);
        previous->click();
        CHECK(!editor.actions.empty() && editor.actions.back() == pxs::core::timeline::Action::Seek && editor.lastTime == 13);
    }

    // The track's own line: on, its name, its kind, then Interpolate and Hold, which keep the target and the keys
    {
        pxs::core::animation::Track only;
        only.path = "level";
        only.oscillating = true;
        only.oscillator.wave = pxs::core::timeline::Wave::Sine;
        timeline.tracks = {only};
        editor.reload();
        app.processEvents();
        QCheckBox *on = nullptr;
        QLineEdit *name = nullptr;
        QComboBox *kind = nullptr;
        for (auto *box : editor.findChildren<QCheckBox *>())
            if (box->toolTip().startsWith("On:")) on = box;
        for (auto *edit : editor.findChildren<QLineEdit *>())
            if (edit->accessibleName() == "Track name") name = edit;
        for (auto *box : editor.findChildren<QComboBox *>())
            if (box->count() == 2 && box->itemText(1) == "Wave") kind = box;
        CHECK(on && name && kind);
        if (on && name && kind) {
            CHECK(on->isChecked());
            on->setChecked(false);
            CHECK(!timeline.tracks.front().enabled);
            name->setText("Pad");
            emit name->editingFinished();
            CHECK(timeline.tracks.front().name == "Pad");
            emit kind->activated(0);
            CHECK(!timeline.tracks.front().oscillating);
            app.processEvents();
            timeline.tracks.front().keys = {pxs::core::timeline::Key{0, 0.25, 0}, pxs::core::timeline::Key{1, 0.75, 0}};
            editor.reload();
            app.processEvents();
            const auto box = [&](const char *objectName) -> QCheckBox * {
                for (auto *b : editor.findChildren<QCheckBox *>(objectName))
                    if (b->isVisibleTo(&editor)) return b; // not the rows of before, hidden until they are deleted
                return nullptr;
            };
            QCheckBox *interpolate = box("trackInterpolate"), *hold = box("trackHold");
            CHECK(interpolate && hold);
            if (interpolate && hold) {
                CHECK(interpolate->isChecked() && !hold->isEnabled());
                interpolate->setChecked(false);
                CHECK(timeline.tracks.front().mode == pxs::core::animation::Mode::Steps && hold->isChecked());
                hold->setChecked(false);
                CHECK(timeline.tracks.front().isEvents() && timeline.tracks.front().path == "level" &&
                      timeline.tracks.front().keys.size() == 2);
                interpolate->setChecked(true);
                CHECK(timeline.tracks.front().mode == pxs::core::animation::Mode::Interpolated && timeline.tracks.front().keys.size() == 2);
            }
        }
        editor.deleteTrack(0);
        CHECK(timeline.tracks.empty());
    }

    colorKeyGoneWhilePicking();
    nameTypedWhileTheRowGoes(host);
    keysGoneWhileTheMenuIsOpen();
    onlyTheLeftButtonDeletesAKey();
    aSlantedWheelScrollsTheTracks();
    theKeyAddedIsSelected();
    anArgumentTyped();
    theFlowOfARow();
    passesTypedAreTakenWhole(host);
    theAxisShownStaysAfterAFit(host);
    onlyTheFirstKeyStartsFromTheCurrentValue();

    if (failures) std::fprintf(stderr, "timelineview: %d check(s) failed\n", failures);
    else std::printf("timelineview: ok\n");
    return failures ? 1 : 0;
}
