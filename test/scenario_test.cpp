// The logic of a show, without its views: rules, variables, holds, presets, recording and replay, the document. The scenario runs on its own
// 20 ms clock, so a test waits for a condition. Its outputs are off unless a
// test turns them on: a value written is read back with value().
#include <pxs/Scenario.h>
#include <pxs/LoopPump.h>
#include <pxs/core/net/server.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QtTest>
#include <QtWidgets>

using namespace pxs;
using scenario::Address;
using scenario::Scenario;
using scenario::TimelineHolder;
using scenario::Trigger;
using scenario::Variable;
using scenario::VariableHolder;
using Action = core::timeline::Action;
using State = core::timeline::State;

namespace {

const Address kSensor{1, "/sensor"};

struct Show {
    core::net::Loop loop;
    LoopPump pump{loop};
    devices::Devices devices{loop, "Scenario"};
    devicemanager::Context context{devices, "Scenario"};
    Scenario scenario{context};

    quint64 timeline(const QString &name, double seconds, const std::vector<core::animation::Track> &tracks = {})
    {
        const auto id = scenario.addTimeline(name);
        auto edited = *scenario.animation(id);
        edited.duration = seconds;
        edited.tracks = tracks;
        scenario.setAnimation(id, edited);
        return id;
    }
    quint64 fixture() // a DMX fixture with one circuit, /level: what is sent to it is read back from the devices
    {
        core::device::Device made;
        made.kind = devices::Kind::Dmx;
        made.name = "Fixture";
        made.addresses.emplace_back().path = "/level";
        made.patches = {core::device::Patch{devices::Devices::dmxEndpointOf(1), core::device::Direction::Out, 1, 10, 1}};
        return devices.add(made);
    }
    double sent(quint64 device) const
    {
        double level = -1;
        return devices.value(device, "/level", &level) ? level : -1;
    }
    quint64 variable(const QString &name, Address source = {}, int smoothing = 0)
    {
        Variable v;
        v.name = name;
        v.source = std::move(source);
        v.smoothing = smoothing;
        scenario.saveVariable(v);
        return scenario.variables().last().id;
    }
    State state(quint64 id) const { return scenario.animation(id)->state; }
    double value(const Address &address) const { return scenario.value(address).value_or(-1); }
    int events(const QString &result) const
    {
        return int(std::ranges::count_if(scenario.events(), [&](const auto &e) { return e.result.contains(result); }));
    }
};

Address variableAddress(quint64 id) { return {VariableHolder, QString::number(id)}; }
Address timelineAddress(quint64 id, const QString &field) { return {TimelineHolder, QString::number(id) + '/' + field}; }

core::animation::Track ramp(const Address &target, double from, double to, double seconds)
{
    core::animation::Track track;
    track.holder = target.device;
    track.path = target.path.toStdString();
    track.keys = {{0, from}, {seconds, to}};
    return track;
}

Trigger launch(quint64 timeline, Address source = kSensor)
{
    Trigger rule;
    rule.name = "rule";
    rule.source = std::move(source);
    rule.timeline = timeline;
    rule.debounce = 0;
    return rule;
}

} // namespace

class ScenarioTest : public QObject
{
    Q_OBJECT
private slots:
    void aTimelineTooLongToBeOpenedAgainIsRefused();
    void aPresetKeepsWhatTheConsoleHoldsNow();
    void aCancelledPresetCueAddsNothing();
    void aTimelineRenamedKeepsWhatChangedMeanwhile();
    void aTimelineRenamedIsUndone();
    void aRuleOrAPresetEditedKeepsTheOthers();
    void aMissingHoldIsKept();
    void aPanelGoneUnderItsDialogCancelsIt();
    void aKeyEditedWhilePlayingKeepsWhereTheTrackStarted();
    void aRuleWithoutItsTimelineIsNotKept();
    void aTimelineARuleNoLongerUsesLeavesItAlone();
    void theGraphZoomsOnlyWithTheWheel();
    void aRuleMovedInTheGraphStaysSelected();
    void aRelayShowsWhatHoldsIt();
    void aCueKeepsAReleaseItsFieldsRound();
    void aCrossingLaunchesOnce();
    void aRelayFeedsAVariableThenADevice();
    void aFeedbackLoopIsRefused();
    void anEditKeepsAQueuedLaunch();
    void replayFiresAFallingEdgeAgain();
    void aLateReplayKeepsTheRecordedIntervals();
    void aDrivenSeekDoesNotFloodTheJournal();
    void theLaterTimelineOwnsASharedTarget();
    void losingAHoldFadesToZero();
    void renamingAHoldKeepsItsCue();
    void anInputQueuedDuringAWriteDoesNotEndTheRecording();
    void aFullQueueKeepsTheReleaseAndTheReturnInOrder();
    void theVariableReserveIsBounded();
    void aCurrentValueKeyStartsFromTheDevice();
    void aCueWaitsForItsHold();
    void realInputsPlayWithTheOutputsOff();
    void switchingTheOutputsStopsNothing();
    void aHeartbeatIsLostWithTheOutputsOffToo();
    void aVariableWithoutASourceHoldsItsCue();
    void aReplayNeverReachesTheDevices();
    void onlyTheLeftButtonActsInTheViews();
    void turningTheOutputsOnAsksWhilePlaying();
    void aPresetFadesAndReportsWhatItWrote();
    void removingATimelineClearsItsReferences();
    void aShowSurvivesARoundTrip();
    void aLongShowSurvivesARoundTrip();
    void aBadDocumentChangesNothing();
    void removingAHeldVariableRecallsItsPresetThroughTheRulesLeft();
};

void ScenarioTest::aCrossingLaunchesOnce()
{
    Show s;
    const auto id = s.timeline("A", 10);
    s.scenario.setTriggers({launch(id)});
    s.scenario.simulate(kSensor, 0.6);
    QCOMPARE(s.state(id), State::Stopped);
    s.scenario.simulate(kSensor, 0.7);
    QCOMPARE(s.state(id), State::Playing);
    s.scenario.simulate(kSensor, 0.9); // still above: no second crossing
    QCOMPARE(s.events("Threshold crossed"), 1);
    s.scenario.stopAll(s.scenario.sequencer());
    QCOMPARE(s.state(id), State::Stopped);
}

void ScenarioTest::aRelayFeedsAVariableThenADevice()
{
    Show s;
    Variable v;
    v.name = "level";
    v.source = kSensor;
    v.mapping = true;
    v.inputHigh = 127;
    v.outputHigh = 10;
    s.scenario.saveVariable(v);
    const auto id = s.scenario.variables().last().id;
    Trigger relay;
    relay.name = "relay";
    relay.source = variableAddress(id);
    relay.target = {2, "/out"};
    s.scenario.setTriggers({relay});
    s.scenario.simulate(kSensor, 63.5);
    QCOMPARE(s.value(variableAddress(id)), 5.);
    QCOMPARE(s.value(relay.target), 5.);
    s.scenario.simulate(kSensor, 500); // clamped
    QCOMPARE(s.value(relay.target), 10.);
}

void ScenarioTest::aFeedbackLoopIsRefused()
{
    Show s;
    const auto a = s.timeline("A", 1), b = s.timeline("B", 1);
    auto first = launch(b), second = launch(a);
    first.completed = a;
    second.completed = b;
    s.scenario.setTriggers({first});
    s.scenario.setTriggers({first, second});
    QCOMPARE(s.scenario.triggers().size(), 1);
    QCOMPARE(s.events("feedback"), 1);
}

// A launch waiting for the end of another timeline is live state: an edit elsewhere in the show must not drop it
void ScenarioTest::anEditKeepsAQueuedLaunch()
{
    Show s;
    const auto first = s.timeline("First", 0.4), second = s.timeline("Second", 10);
    auto rule = launch(second);
    rule.mode = Trigger::Mode::After;
    rule.other = first;
    s.scenario.setTriggers({rule});
    s.scenario.transport(first, Action::Play);
    s.scenario.simulate(kSensor, 1);
    QCOMPARE(s.events("Waiting for completion"), 1);
    s.variable("unrelated");
    QTRY_COMPARE(s.state(second), State::Playing);
}

void ScenarioTest::replayFiresAFallingEdgeAgain()
{
    Show s;
    const auto id = s.timeline("A", 10);
    auto rule = launch(id);
    rule.edge = Trigger::Edge::Falling;
    s.scenario.setTriggers({rule});
    s.scenario.simulate(kSensor, 1);
    s.scenario.simulate(kSensor, 0);
    QCOMPARE(s.state(id), State::Playing);
    s.scenario.transport(id, Action::Stop);
    s.scenario.replay();
    QCOMPARE(s.state(id), State::Playing);
}

// Three presses 200 ms apart, on a rule that ignores what comes within 100 ms, through a variable that a relay writes. Replayed by a thread
// that was busy for the whole session, they are still 200 ms apart
void ScenarioTest::aLateReplayKeepsTheRecordedIntervals()
{
    Show s;
    const auto id = s.timeline("A", 0.05);
    const auto v = s.variable("button");
    Trigger relay;
    relay.name = "relay";
    relay.source = kSensor;
    relay.target = variableAddress(v);
    auto rule = launch(id, variableAddress(v));
    rule.debounce = 100;
    rule.retrigger = Trigger::Retrigger::Restart;
    s.scenario.setTriggers({relay, rule});
    s.scenario.startRecording();
    for (int i = 0; i < 3; ++i) {
        s.scenario.simulate(kSensor, 1);
        s.scenario.simulate(kSensor, 0);
        QTest::qWait(200);
    }
    s.scenario.stopRecording();
    QCOMPARE(s.events("Threshold crossed"), 3);
    QCOMPARE(s.events("debounce"), 0);
    s.scenario.replaySession();
    QTest::qSleep(700);
    QTRY_VERIFY(!s.scenario.replaying());
    QCOMPARE(s.events("Threshold crossed"), 6);
    QCOMPARE(s.events("debounce"), 0);
}

// A track that moves another timeline's playhead writes 50 times a second: the journal is for what an operator reads
void ScenarioTest::aDrivenSeekDoesNotFloodTheJournal()
{
    Show s;
    const auto driven = s.timeline("Driven", 10);
    const auto driver = s.timeline("Driver", 0.5, {ramp(timelineAddress(driven, "seek"), 1, 5, 0.5)});
    s.scenario.transport(driven, Action::Play);
    s.scenario.transport(driver, Action::Play);
    QTRY_COMPARE(s.state(driver), State::Stopped);
    QVERIFY(s.scenario.animation(driven)->position() >= 4.5);
    QVERIFY2(s.scenario.events().size() <= 5, qPrintable(QString::number(s.scenario.events().size())));
    QVERIFY2(s.scenario.runs().size() <= 3, qPrintable(QString::number(s.scenario.runs().size())));
}

void ScenarioTest::theLaterTimelineOwnsASharedTarget()
{
    Show s;
    const Address out{2, "/out"};
    const auto a = s.timeline("A", 10, {ramp(out, 1, 1, 10)}), b = s.timeline("B", 10, {ramp(out, 2, 2, 10)});
    s.scenario.transport(b, Action::Play);
    s.scenario.transport(a, Action::Play);
    QCOMPARE(s.value(out), 2.);
    QCOMPARE(s.events("Shared target"), 1);
    s.scenario.transport(b, Action::Stop);
    QTRY_COMPARE(s.value(out), 1.);
}

void ScenarioTest::losingAHoldFadesToZero()
{
    Show s;
    const Address out{2, "/out"};
    const auto id = s.timeline("A", 10, {ramp(out, 8, 8, 10)});
    const auto hold = s.variable("hold", kSensor);
    s.scenario.simulate(kSensor, 1);
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = hold;
    step.control.release = {core::sequence::CueRelease::Mode::Fade, 0.2, 0};
    s.scenario.cueTimeline(step);
    QCOMPARE(s.state(id), State::Playing);
    QTRY_COMPARE(s.value(out), 8.);
    s.scenario.simulate(kSensor, 0);
    QTRY_VERIFY(s.value(out) > 0 && s.value(out) < 8);
    QTRY_COMPARE(s.value(out), 0.);
    QTRY_COMPARE(s.state(id), State::Stopped);
}

void ScenarioTest::renamingAHoldKeepsItsCue()
{
    Show s;
    const auto id = s.timeline("A", 10);
    const auto hold = s.variable("hold", kSensor);
    s.scenario.simulate(kSensor, 1);
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = hold;
    s.scenario.cueTimeline(step);
    auto edited = s.scenario.variables().first();
    edited.name = "presence";
    s.scenario.saveVariable(edited);
    QCOMPARE(s.state(id), State::Playing);
    QCOMPARE(s.value(variableAddress(hold)), 1.);
    edited.source = {1, "/other"}; // another input: nothing is known of it yet
    s.scenario.saveVariable(edited);
    QCOMPARE(s.state(id), State::Stopped);
}

// What a device sends while a value is being written waits for the next tick: a later simulated input is then recorded before it
void ScenarioTest::anInputQueuedDuringAWriteDoesNotEndTheRecording()
{
    Show s;
    const auto id = s.timeline("A", 10);
    s.scenario.startRecording();
    const auto once = connect(&s.scenario, &Scenario::eventAdded, this, [&] {
        if (s.state(id) == State::Playing && s.scenario.recordedSamples() == 0) emit s.devices.received(1, "/queued", 1);
    });
    s.scenario.transport(id, Action::Play);
    disconnect(once);
    QTest::qSleep(5);
    s.scenario.simulate(kSensor, 1);
    QTRY_COMPARE(s.value({1, "/queued"}), 1.);
    QVERIFY(s.scenario.recording());
    QCOMPARE(s.scenario.recordedSamples(), 2);
}

void ScenarioTest::aFullQueueKeepsTheReleaseAndTheReturnInOrder()
{
    Show s;
    const auto id = s.timeline("Held", 10);
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = s.variable("hold", kSensor);
    emit s.devices.received(kSensor.device, kSensor.path, 1);
    s.scenario.startRecording();
    // The frame is emitted during a write, so all of these are queued before the next tick.
    const auto burst = connect(&s.scenario, &Scenario::frame, this, [&] {
        for (int i = 0; i < 4096; ++i) emit s.devices.received(2, "/level", i);
        emit s.devices.received(2, "/unrelated", 1);
        emit s.devices.received(kSensor.device, kSensor.path, 0);
        emit s.devices.received(kSensor.device, kSensor.path, 1);
    });
    s.scenario.cueTimeline(step);
    disconnect(burst);
    QCOMPARE(s.state(id), State::Playing);
    QTRY_COMPARE(s.scenario.recordedSamples(), 4098);
    QCOMPARE(s.value({2, "/level"}), 4095.);
    QVERIFY(!s.scenario.value({2, "/unrelated"}));
    QCOMPARE(s.value(variableAddress(step.control.holds[2])), 1.);
    QCOMPARE(s.state(id), State::Stopped);
    QCOMPARE(s.scenario.runs().size(), 1);
    QCOMPARE(s.events("Input buffer full"), 1);
}

void ScenarioTest::theVariableReserveIsBounded()
{
    Show s;
    const auto id = s.timeline("A", 10);
    const auto variable = s.variable("level", kSensor);
    s.scenario.startRecording();
    const auto burst = connect(&s.scenario, &Scenario::frame, this, [&] {
        for (int i = 0; i < 4200; ++i) emit s.devices.received(kSensor.device, kSensor.path, i);
    });
    s.scenario.transport(id, Action::Play);
    disconnect(burst);
    QTRY_COMPARE(s.events("Input buffer full"), 1);
    QCOMPARE(s.scenario.recordedSamples(), 4096 + 64);
    QCOMPARE(s.value(variableAddress(variable)), 4159.);
    emit s.devices.received(kSensor.device, kSensor.path, 0);
    QCOMPARE(s.value(variableAddress(variable)), 0.);
}

void ScenarioTest::aCurrentValueKeyStartsFromTheDevice()
{
    Show s;
    const auto device = s.fixture();
    QVERIFY(device);
    QVERIFY(s.devices.send(device, "/level", 0.5));
    double known = -1;
    QVERIFY(s.devices.value(device, "/level", &known));
    QCOMPARE(s.value({device, "/level"}), known);
    double seen = -1;
    QVERIFY(s.scenario.animParamValue(device, "/level", &seen));
    QCOMPARE(seen, known);
}

void ScenarioTest::aCueWaitsForItsHold()
{
    Show s;
    const auto id = s.timeline("A", 10);
    const auto hold = s.variable("hold", kSensor);
    Sequencer::Sequence sequence;
    auto &step = sequence.steps.emplace_back();
    step.timeline = id;
    step.control.holds[2] = hold;
    auto &seq = s.scenario.sequencer();
    seq.setCurrent(seq.add(sequence));
    seq.go();
    QCOMPARE(s.state(id), State::Stopped);
    QVERIFY(s.scenario.waitingFor(step.control).contains("hold"));
    s.scenario.simulate(kSensor, 1);
    seq.goTo(0);
    QCOMPARE(s.state(id), State::Playing);
    s.scenario.simulate(kSensor, 0);
    QCOMPARE(s.state(id), State::Stopped); // the release: Stop
}

void ScenarioTest::realInputsPlayWithTheOutputsOff()
{
    Show s;
    const auto device = s.fixture();
    const auto before = s.sent(device);
    const auto id = s.timeline("A", 10, {ramp({device, "/level"}, 100, 100, 10)});
    s.scenario.setTriggers({launch(id)});
    QVERIFY(!s.scenario.outputsEnabled());
    emit s.devices.received(kSensor.device, kSensor.path, 1);
    QCOMPARE(s.state(id), State::Playing);
    QTRY_COMPARE(s.value({device, "/level"}), 100.);
    QCOMPARE(s.sent(device), before);
}

void ScenarioTest::switchingTheOutputsStopsNothing()
{
    Show s;
    const auto device = s.fixture();
    auto held = ramp({device, "/level"}, 100, 100, 10);
    const auto id = s.timeline("A", 10, {held});
    s.scenario.simulate(kSensor, 0.3);
    s.scenario.transport(id, Action::Play);
    s.scenario.setOutputsEnabled(true);
    QTRY_COMPARE(s.sent(device), 100.);
    s.scenario.setOutputsEnabled(false);
    QCOMPARE(s.state(id), State::Playing);
    QCOMPARE(s.value(kSensor), 0.3);
    held.keys = {{0, 200}, {10, 200}};
    auto edited = *s.scenario.animation(id);
    edited.tracks = {held};
    s.scenario.setAnimation(id, edited);
    QTRY_COMPARE(s.value({device, "/level"}), 200.);
    QCOMPARE(s.sent(device), 100.); // the device keeps the last value sent
}

// A real source must repeat itself, whether the outputs are on or not; a value put in by hand holds
void ScenarioTest::aHeartbeatIsLostWithTheOutputsOffToo()
{
    Show s;
    const auto id = s.timeline("A", 10);
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = s.variable("hold", kSensor);
    s.scenario.simulate(kSensor, 1);
    s.scenario.cueTimeline(step);
    QTest::qWait(900);
    QCOMPARE(s.state(id), State::Playing);
    emit s.devices.received(kSensor.device, kSensor.path, 1); // the source is back
    QTest::qWait(300);
    QCOMPARE(s.state(id), State::Playing);
    QTRY_COMPARE_WITH_TIMEOUT(s.state(id), State::Stopped, 1500);
}

// Connected to nothing, a variable is set by hand or by a rule: its value is enough, it has no heartbeat to lose
void ScenarioTest::aVariableWithoutASourceHoldsItsCue()
{
    Show s;
    const auto id = s.timeline("A", 10);
    const auto hold = s.variable("hold");
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = hold;
    QVERIFY(!s.scenario.permits(step.control)); // no value yet
    s.scenario.simulate(variableAddress(hold), 1);
    QVERIFY(s.scenario.permits(step.control));
    s.scenario.cueTimeline(step);
    QTest::qWait(900);
    QCOMPARE(s.state(id), State::Playing);
    s.scenario.simulate(variableAddress(hold), 0.4);
    QCOMPARE(s.state(id), State::Stopped);

    // By a rule: the sensor that fed it may go quiet
    Trigger relay;
    relay.name = "relay";
    relay.source = kSensor;
    relay.target = variableAddress(hold);
    s.scenario.setTriggers({relay});
    emit s.devices.received(kSensor.device, kSensor.path, 1);
    s.scenario.cueTimeline(step);
    QTest::qWait(900);
    QCOMPARE(s.state(id), State::Playing);

    // Connected again: what was put in by hand is forgotten, its source must speak
    auto connected = s.scenario.variables().first();
    connected.source = kSensor;
    s.scenario.saveVariable(connected);
    QCOMPARE(s.state(id), State::Stopped);
    QVERIFY(!s.scenario.permits(step.control));

    // The button of the table is for the variables without a source
    std::unique_ptr<QWidget> view(s.scenario.variablesView());
    auto *table = view->findChild<QTableWidget *>();
    auto *set = view->findChild<QPushButton *>("setVariable");
    QVERIFY(table && set);
    table->selectRow(0);
    QVERIFY(!set->isEnabled());
    connected.source = {};
    s.scenario.saveVariable(connected);
    QVERIFY(set->isEnabled());
}

void ScenarioTest::aReplayNeverReachesTheDevices()
{
    Show s;
    const auto device = s.fixture();
    Trigger relay;
    relay.name = "relay";
    relay.source = kSensor;
    relay.target = {device, "/level"};
    s.scenario.setTriggers({relay});
    s.scenario.setOutputsEnabled(true);
    s.scenario.startRecording();
    s.scenario.simulate(kSensor, 1);
    QCOMPARE(s.sent(device), 1.);
    QTest::qWait(100);
    s.scenario.simulate(kSensor, .75);
    s.scenario.stopRecording();
    s.scenario.simulate(kSensor, 0); // after the session: what it replays stays up, however late it is looked at
    QCOMPARE(s.sent(device), 0.);
    s.scenario.replaySession();
    QVERIFY(!s.scenario.outputsEnabled());
    QTRY_VERIFY(s.value(relay.target) >= .75);
    QCOMPARE(s.sent(device), 0.);
    s.scenario.setOutputsEnabled(true);
    QVERIFY(!s.scenario.replaying());
    QVERIFY(!s.scenario.fromJson({}));
    QVERIFY(s.scenario.outputsEnabled());
    QVERIFY(s.scenario.fromJson(s.scenario.toJson()));
    QVERIFY(!s.scenario.outputsEnabled()); // a show opens with its outputs off
}

void ScenarioTest::onlyTheLeftButtonActsInTheViews()
{
    Show s;
    const auto first = s.timeline("A", 10), second = s.timeline("B", 10);
    s.scenario.setTriggers({launch(first)});
    const auto reset = [&] { s.scenario.setCurrentTimeline(first); };

    // The graph: a double click opens a timeline, a drag from an output connects it
    std::unique_ptr<QWidget> graph(s.scenario.graphView(nullptr));
    graph->resize(1200, 500);
    graph->show();
    auto *view = qobject_cast<QGraphicsView *>(graph.get());
    if (!view) view = graph->findChild<QGraphicsView *>();
    QVERIFY(view);
    QCoreApplication::processEvents();
    const auto box = [&](const QString &title) { // of the node of this name, in the scene
        for (auto *item : view->scene()->items())
            if (auto *text = dynamic_cast<QGraphicsSimpleTextItem *>(item); text && text->text() == title && text->parentItem())
                return QRectF(text->parentItem()->pos(), QSizeF(208, 58));
        return QRectF();
    };
    const auto at = [&](QPointF point) { return view->mapFromScene(point); };
    const auto target = [&] { return s.scenario.triggers().first().timeline; };
    const auto drag = [&](Qt::MouseButton button) {
        const auto from = at(box("rule").topRight() + QPointF(0, 29)), to = at(box("B").center());
        QTest::mousePress(view->viewport(), button, {}, from);
        QTest::mouseMove(view->viewport(), to);
        QTest::mouseRelease(view->viewport(), button, {}, to);
    };
    QVERIFY(!box("B").isNull() && !box("rule").isNull());
    reset();
    QTest::mouseDClick(view->viewport(), Qt::RightButton, {}, at(box("B").center()));
    QCOMPARE(s.scenario.currentTimeline(), first);
    QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at(box("B").center()));
    QCOMPARE(s.scenario.currentTimeline(), second);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(box("B").center()));
    drag(Qt::RightButton);
    QCOMPARE(target(), first);
    drag(Qt::LeftButton);
    QCOMPARE(target(), second);

    // The trace: a click on the name of a track selects its timeline
    std::unique_ptr<QWidget> trace(s.scenario.traceView());
    trace->resize(800, 300);
    trace->show();
    QWidget *lanes = nullptr;
    for (auto *w : trace->findChildren<QWidget *>())
        if (w->accessibleName() == "Timeline execution trace") lanes = w;
    QVERIFY(lanes);
    const auto pick = [&](Qt::MouseButton button) { // down the names, until one other than the first is selected
        reset();
        for (int y = 0; y < lanes->height() && s.scenario.currentTimeline() == first; y += 4) QTest::mouseClick(lanes, button, {}, {10, y});
        return s.scenario.currentTimeline();
    };
    QCOMPARE(pick(Qt::RightButton), first);
    QCOMPARE(pick(Qt::LeftButton), second);

    // The strip of the score: a click goes to a cue
    Sequencer::Sequence sequence;
    sequence.steps.resize(2);
    sequence.steps[0].timeline = first;
    sequence.steps[1].timeline = second;
    auto &seq = s.scenario.sequencer();
    seq.setCurrent(seq.add(sequence));
    std::unique_ptr<QWidget> score(s.scenario.scoreView(false));
    score->resize(1000, 600);
    score->show();
    QCoreApplication::processEvents();
    QWidget *strip = nullptr;
    for (auto *w : score->findChildren<QWidget *>())
        if (w->toolTip().startsWith("Jump to a cue")) strip = w;
    auto *tree = score->findChild<QTreeWidget *>();
    QVERIFY(strip && tree);
    const auto click = [&](Qt::MouseButton button, double along) { QTest::mouseClick(strip, button, {}, {int(strip->width() * along), 8}); return tree->currentItem(); };
    const auto *here = click(Qt::LeftButton, .25);
    QVERIFY(click(Qt::RightButton, .75) == here);
    QVERIFY(click(Qt::LeftButton, .75) != here);
}

void ScenarioTest::turningTheOutputsOnAsksWhilePlaying()
{
    Show s;
    const std::unique_ptr<QWidget> view(s.scenario.eventView());
    auto *outputs = view->findChild<QCheckBox *>("outputs");
    QVERIFY(outputs && !outputs->isChecked());
    int asked = 0;
    const auto answer = [&](QMessageBox::StandardButton button) {
        QTimer::singleShot(0, this, [&asked, button] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ++asked;
                box->button(button)->click();
            }
        });
        outputs->click();
        QCoreApplication::processEvents();
    };
    answer(QMessageBox::Yes); // nothing plays: no question
    QCOMPARE(asked, 0);
    QVERIFY(s.scenario.outputsEnabled() && outputs->isChecked());
    s.scenario.setOutputsEnabled(false);
    s.scenario.transport(s.timeline("A", 10), Action::Play);
    answer(QMessageBox::Cancel);
    QCOMPARE(asked, 1);
    QVERIFY(!s.scenario.outputsEnabled() && !outputs->isChecked());
    answer(QMessageBox::Yes);
    QCOMPARE(asked, 2);
    QVERIFY(s.scenario.outputsEnabled() && outputs->isChecked());
}

void ScenarioTest::aPresetFadesAndReportsWhatItWrote()
{
    Show s;
    const Address out{2, "/out"};
    s.scenario.simulate(out, 0);
    scenario::Preset preset;
    preset.name = "Look";
    preset.scope = scenario::Preset::Scope::Custom;
    preset.entries = {{out, 10}, {variableAddress(999), 1}}; // the variable does not exist
    preset.timing.fade = 0;
    s.scenario.setPresets({preset});
    QVERIFY(!s.scenario.recall(0));
    QCOMPARE(s.value(out), 10.);
    QCOMPARE(s.events("1 / 2 values"), 1);
    preset = s.scenario.presets().first();
    preset.entries = {{out, 0}};
    preset.timing.fade = 0.2;
    s.scenario.setPresets({preset});
    QVERIFY(s.scenario.recall(0));
    QVERIFY(s.scenario.fadingPresets());
    QTRY_VERIFY(s.value(out) > 0 && s.value(out) < 10);
    QTRY_COMPARE(s.value(out), 0.);
    QVERIFY(!s.scenario.fadingPresets());
}

// "From its current value" is read when the timeline starts: the editor's copy, older, does not know it
void ScenarioTest::aKeyEditedWhilePlayingKeepsWhereTheTrackStarted()
{
    Show s;
    const Address out{2, "/out"};
    auto track = ramp(out, 0, 0.6, 100);
    track.keys[0].isCurrentValue = true;
    const auto id = s.timeline("A", 100, {track});
    s.scenario.simulate(out, 0.5);
    auto edited = *s.scenario.animation(id); // as the editor read it
    s.scenario.transport(id, Action::Play);
    QVERIFY(s.value(out) >= 0.5);
    edited.tracks[0].keys[1].v = 0.7;
    s.scenario.setAnimation(id, edited);
    s.scenario.transport(id, Action::Seek, 1);
    QVERIFY2(s.value(out) >= 0.5 && s.value(out) < 0.51, qPrintable(QString::number(s.value(out))));
    // Another target has no such value
    edited.tracks[0].path = "/other";
    s.scenario.setAnimation(id, edited);
    s.scenario.transport(id, Action::Seek, 1);
    QVERIFY(s.value({2, "/other"}) < 0.1);
}

// A document that names a timeline it has not is refused: the show must not come to hold such a rule (undone after the timeline went)
void ScenarioTest::aRuleWithoutItsTimelineIsNotKept()
{
    Show s;
    const auto a = s.timeline("A", 1);
    auto waits = launch(a);
    waits.onlyWhile = 77;
    s.scenario.setTriggers({launch(77), launch(a), waits});
    QCOMPARE(s.scenario.triggers().size(), 1);
    QCOMPARE(s.events("Missing timeline"), 2);
    Show other;
    QVERIFY(other.scenario.fromJson(s.scenario.toJson()));
}

void ScenarioTest::aTimelineARuleNoLongerUsesLeavesItAlone()
{
    Show s;
    const auto a = s.timeline("A", 1), gone = s.timeline("Gone", 1);
    auto parallel = launch(a); // it replaced the other one before
    parallel.other = gone;
    s.scenario.setTriggers({parallel});
    s.scenario.removeTimeline(gone);
    QCOMPARE(s.scenario.triggers().size(), 1);
    Show other;
    QVERIFY(other.scenario.fromJson(s.scenario.toJson()));
}

void ScenarioTest::theGraphZoomsOnlyWithTheWheel()
{
    Show s;
    s.timeline("A", 1);
    std::unique_ptr<QWidget> graph(s.scenario.graphView(nullptr));
    graph->resize(1200, 500);
    graph->show();
    auto *view = graph->findChild<QGraphicsView *>();
    QCoreApplication::processEvents();
    const auto wheel = [&](QPoint delta) {
        const double before = view->transform().m11();
        const auto at = view->viewport()->rect().center();
        QWheelEvent event(at, view->viewport()->mapToGlobal(at), {}, delta, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(view->viewport(), &event);
        return view->transform().m11() / before;
    };
    QCOMPARE(wheel({120, 0}), 1.); // sideways
    QCOMPARE(wheel({0, 0}), 1.);   // a trackpad's gesture that starts or ends
    QVERIFY(wheel({0, -120}) < 0.9);
    QVERIFY(wheel({0, 120}) > 1.1);
    const double small = wheel({0, 4}); // a trackpad: many small steps
    QVERIFY(small > 1 && small < 1.02);
}

void ScenarioTest::aRuleMovedInTheGraphStaysSelected()
{
    Show s;
    s.scenario.setTriggers({launch(s.timeline("A", 1))});
    std::unique_ptr<QWidget> graph(s.scenario.graphView(nullptr));
    graph->resize(1200, 500);
    graph->show();
    auto *view = graph->findChild<QGraphicsView *>();
    QPushButton *edit = nullptr;
    for (auto *button : graph->findChildren<QPushButton *>())
        if (button->text() == "Edit rule") edit = button;
    QVERIFY(view && edit);
    QCoreApplication::processEvents();
    const auto rule = [&]() -> QGraphicsItem * {
        for (auto *item : view->scene()->items())
            if (auto *text = dynamic_cast<QGraphicsSimpleTextItem *>(item); text && text->text() == "rule") return text->parentItem();
        return nullptr;
    };
    const QPoint at = view->mapFromScene(rule()->sceneBoundingRect().center());
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at);
    QTest::mouseMove(view->viewport(), at + QPoint(30, 20));
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at + QPoint(30, 20));
    QVERIFY(s.scenario.triggers().first().graphPosition.has_value());
    QCoreApplication::processEvents();
    QVERIFY(rule()->isSelected() && edit->isEnabled());
    s.scenario.setTriggers({}); // gone: nothing takes its place
    QCoreApplication::processEvents();
    QVERIFY(!edit->isEnabled());
}

// "Only while playing" holds a relay too: hidden, a relay stayed silent and nothing said why
void ScenarioTest::aRelayShowsWhatHoldsIt()
{
    Show s;
    auto relay = launch(0);
    relay.target = {2, "/out"};
    relay.onlyWhile = s.timeline("A", 1);
    s.scenario.setTriggers({relay});
    bool shown = false;
    QTimer::singleShot(0, this, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        for (auto *label : dialog->findChildren<QLabel *>())
            if (label->text() == "Only while playing") shown = label->isVisible() && label->buddy() && label->buddy()->isVisible();
        dialog->reject();
    });
    s.scenario.editRule(nullptr, 0);
    QVERIFY(shown);
}

// The release fades in 0.025 s, which its field cannot say (0.05 at least): another property edited must not change it
void ScenarioTest::aCueKeepsAReleaseItsFieldsRound()
{
    Show s;
    Sequencer::Sequence sequence;
    auto &step = sequence.steps.emplace_back();
    step.section = "Intro";
    step.control.release = {core::sequence::CueRelease::Mode::Fade, 0.025, 0};
    s.scenario.sequencer().add(sequence);
    s.scenario.sequencer().setCurrent(0);
    const std::unique_ptr<QWidget> view(s.scenario.scoreView(false));
    view->resize(800, 500);
    view->show();
    auto *tree = view->findChild<QTreeWidget *>();
    QVERIFY(tree && tree->topLevelItemCount());
    auto *item = tree->topLevelItem(0);
    while (item->childCount()) item = item->child(0);
    tree->setCurrentItem(item);
    const auto buttons = view->findChildren<QPushButton *>();
    const auto properties = std::ranges::find_if(buttons, [](auto *b) { return b->text().startsWith("Properties"); });
    QVERIFY(properties != buttons.end());
    bool opened = false;
    QTimer::singleShot(0, this, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        for (auto *field : dialog->findChildren<QLineEdit *>())
            if (field->text() == "Intro") {
                field->selectAll();
                QTest::keyClicks(field, "Verse");
                opened = true;
            }
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    (*properties)->click();
    QVERIFY(opened);
    const auto now = s.scenario.sequencer().sequence(0).steps[0];
    QCOMPARE(QString::fromStdString(now.section), "Verse");
    QCOMPARE(now.control.release.seconds, 0.025);
}

void ScenarioTest::removingATimelineClearsItsReferences()
{
    Show s;
    const auto gone = s.timeline("Gone", 1), kept = s.timeline("Kept", 1);
    auto edited = *s.scenario.animation(kept);
    edited.tracks = {ramp(timelineAddress(gone, "seek"), 0, 1, 1), ramp({2, "/out"}, 0, 1, 1)};
    s.scenario.setAnimation(kept, edited);
    s.scenario.setTriggers({launch(gone), launch(kept)});
    scenario::Preset preset;
    preset.name = "P";
    preset.entries = {{timelineAddress(gone, "speed"), 1}, {{2, "/out"}, 1}};
    s.scenario.setPresets({preset});
    Sequencer::Sequence sequence;
    sequence.steps.emplace_back().timeline = gone;
    s.scenario.sequencer().add(sequence);
    s.scenario.removeTimeline(gone);
    QVERIFY(!s.scenario.animation(gone));
    QCOMPARE(s.scenario.triggers().size(), 1);
    QCOMPARE(s.scenario.presets().first().entries.size(), 1);
    QCOMPARE(s.scenario.animation(kept)->tracks[0].holder, 0u);
    QCOMPARE(s.scenario.animation(kept)->tracks[1].holder, 2u);
    QCOMPARE(s.scenario.sequencer().sequence(0).steps[0].timeline, 0u);
}

void ScenarioTest::aShowSurvivesARoundTrip()
{
    Show s;
    const auto a = s.timeline("A", 2, {ramp({2, "/out"}, 0, 1, 2)}), b = s.timeline("B", 3);
    const auto v = s.variable("v", kSensor, 50);
    auto rule = launch(b, variableAddress(v));
    rule.mode = Trigger::Mode::After;
    rule.other = a;
    rule.scene = "scene";
    rule.graphPosition = QPointF(3, 4);
    s.scenario.setTriggers({rule});
    s.scenario.setTimelinePosition(a, {1, 2});
    scenario::Preset preset;
    preset.name = "P";
    preset.entries = {{{2, "/out"}, 0.5}};
    preset.timing.fade = 1.5;
    s.scenario.setPresets({preset});
    s.scenario.startRecording();
    s.scenario.simulate(kSensor, 1);
    s.scenario.stopRecording();
    const auto saved = s.scenario.toJson();
    Show other;
    QVERIFY(other.scenario.fromJson(saved));
    QCOMPARE(QJsonDocument(other.scenario.toJson()).toJson(), QJsonDocument(saved).toJson());
    QCOMPARE(other.scenario.recordedSamples(), 1);
}

void ScenarioTest::aTimelineTooLongToBeOpenedAgainIsRefused()
{
    using core::animation::kMaxKeys;
    using core::animation::kMaxTracks;
    Show s;
    const auto opens = [&s] { Show other; return other.scenario.fromJson(s.scenario.toJson()); };
    const auto preset = [](std::size_t values) {
        scenario::Preset p;
        p.name = "Full";
        for (std::size_t i = 0; i < values; ++i) p.entries.append({{2, QString("/out%1").arg(i)}, 0.5});
        return p;
    };
    s.scenario.setPresets({preset(kMaxTracks), preset(kMaxTracks + 1)});
    const auto id = s.scenario.timelineFromPreset(0, "Most");
    QVERIFY(id && opens());
    const auto said = s.scenario.events().size();
    QCOMPARE(s.scenario.timelineFromPreset(1, "Too many"), quint64(0));
    QCOMPARE(s.scenario.events().size(), said + 1);
    QVERIFY(s.scenario.timelines().size() == 1 && opens());

    auto edited = *s.scenario.animation(id);
    edited.tracks.emplace_back();
    s.scenario.setAnimation(id, edited);
    QCOMPARE(s.scenario.animation(id)->tracks.size(), kMaxTracks);
    edited.tracks.resize(1);
    edited.tracks[0].keys.assign(kMaxKeys, {});
    s.scenario.setAnimation(id, edited);
    QVERIFY(s.scenario.animation(id)->tracks[0].keys.size() == kMaxKeys && opens());
    edited.tracks[0].keys.emplace_back();
    s.scenario.setAnimation(id, edited);
    QVERIFY(s.scenario.animation(id)->tracks[0].keys.size() == kMaxKeys && opens());
}

// The console is moved by its own hands, and nobody looks at it here: the preset has where it is, not where it was when it was read
void ScenarioTest::aPresetKeepsWhatTheConsoleHoldsNow()
{
    Show s;
    core::tree::Tree tree;
    float level = 0.5f;
    auto &node = tree.add("/level");
    node.type = "f";
    node.access = 3;
    node.get = [&level] { return core::ValueList{core::Value(level)}; };
    node.set = [](const core::ValueList &) { return true; };
    core::net::OscService server(s.loop, tree, "Mixer");
    core::net::ServiceOptions options;
    options.localOnly = true;
    QVERIFY(server.start(options));
    const quint64 id = s.devices.addOscQuery("127.0.0.1", server.httpPort());
    QTRY_VERIFY(s.devices.online(id));
    level = 0.75f;
    tree.changed("/level");
    const Address target{id, "/level"};
    bool read = false;
    s.scenario.readValues({target, {VariableHolder, "1"}}, [&read](const QList<Address> &missing) { read = missing.isEmpty(); });
    QTRY_VERIFY(read);
    QCOMPARE(s.scenario.captureValue(target), std::optional<double>(0.75));
}

// What can be made and saved can be read again, however long
void ScenarioTest::aLongShowSurvivesARoundTrip()
{
    constexpr int count = 10001;
    Show s;
    QList<Trigger> rules(count, launch(s.timeline("A", 2)));
    s.scenario.setTriggers(rules);
    s.scenario.setPresets(QList<scenario::Preset>(count, scenario::Preset{"P", scenario::Preset::Scope(0), {}}));
    const auto saved = s.scenario.toJson();
    QCOMPARE(saved["presets"].toArray().size(), count);
    Show other;
    QVERIFY(other.scenario.fromJson(saved));
    QCOMPARE(other.scenario.triggers().size(), count);
    QVERIFY(other.scenario.toJson() == saved);
}

void ScenarioTest::aBadDocumentChangesNothing()
{
    Show s;
    const auto a = s.timeline("A", 2);
    s.scenario.setTriggers({launch(a)});
    s.variable("v", kSensor);
    const auto saved = s.scenario.toJson();
    const auto refused = [&](const std::function<void(QJsonObject &)> &damage) {
        auto broken = saved;
        damage(broken);
        return !s.scenario.fromJson(broken) && s.scenario.toJson() == saved;
    };
    QVERIFY(refused([](auto &o) { o["version"] = 1; }));
    QVERIFY(refused([](auto &o) { o["session"] = {}; }));
    QVERIFY(refused([](auto &o) { o["nextPresetId"] = "0"; }));
    for (const auto *list : {"timelines", "variables"})
        QVERIFY2(refused([&](auto &o) { // the same id twice
            auto rows = o[list].toArray();
            rows.append(rows.first());
            o[list] = rows;
        }), list);
    QVERIFY(refused([](auto &o) {
        auto rules = o["triggers"].toArray();
        auto rule = rules[0].toObject();
        rule["timeline"] = "77";
        rules[0] = rule;
        o["triggers"] = rules;
    }));
    QVERIFY(!s.scenario.fromJson(saved, [] { return false; })); // the host may refuse too
    QCOMPARE(s.scenario.toJson(), saved);
}

// The release writes while the rules of the removed variable are already gone: the graph must not still number them
void ScenarioTest::removingAHeldVariableRecallsItsPresetThroughTheRulesLeft()
{
    Show s;
    const Address out{2, "/out"};
    const auto id = s.timeline("A", 10);
    const auto hold = s.variable("hold", kSensor), level = s.variable("level");
    s.scenario.simulate(kSensor, 1);
    Trigger first, second;
    first.source = variableAddress(hold);
    first.target = {2, "/first"};
    second.source = variableAddress(level);
    second.target = out;
    s.scenario.setTriggers({first, second});
    scenario::Preset preset;
    preset.name = "Release";
    preset.entries = {{variableAddress(level), 0.25}};
    preset.timing.fade = 0;
    s.scenario.setPresets({preset});
    core::sequence::Step step;
    step.timeline = id;
    step.control.holds[2] = hold;
    step.control.release = {core::sequence::CueRelease::Mode::Preset, 1, s.scenario.presets().first().id};
    s.scenario.cueTimeline(step);
    QCOMPARE(s.state(id), State::Playing);
    s.scenario.removeVariable(hold);
    QCOMPARE(s.state(id), State::Stopped);
    QCOMPARE(s.value(out), 0.25);
}

void ScenarioTest::aCancelledPresetCueAddsNothing()
{
    Show s;
    scenario::Preset one, two;
    one.name = "One";
    two.name = "Two";
    s.scenario.setPresets({one, two});
    const std::unique_ptr<QWidget> editor(s.scenario.sequenceEditor(nullptr));
    QPushButton *add = nullptr;
    for (auto *button : editor->findChildren<QPushButton *>())
        if (button->text() == "+ Preset cue") add = button;
    QVERIFY(add);
    const auto answer = [&](bool accept) {
        QTimer::singleShot(0, this, [accept] {
            if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) accept ? dialog->accept() : dialog->reject();
        });
        add->click();
    };
    const auto cues = [&] { return s.scenario.sequencer().current() < 0 ? size_t(0) : s.scenario.sequencer().sequence(s.scenario.sequencer().current()).steps.size(); };
    const auto before = cues();
    answer(false);
    QCOMPARE(cues(), before);
    answer(true);
    QCOMPARE(cues(), before + 1);
}

void ScenarioTest::aTimelineRenamedKeepsWhatChangedMeanwhile()
{
    Show s;
    const auto id = s.timeline("A", 1);
    s.scenario.setCurrentTimeline(id);
    const std::unique_ptr<QWidget> view(s.scenario.timelineEditor(nullptr));
    QPushButton *rename = nullptr;
    for (auto *button : view->findChildren<QPushButton *>())
        if (button->text().startsWith("Rename")) rename = button;
    QVERIFY(rename);
    QTimer::singleShot(0, this, [&] {
        auto edited = *s.scenario.animation(id);
        edited.duration = 7;
        s.scenario.setAnimation(id, edited);
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue("B");
            dialog->accept();
        }
    });
    rename->click();
    QCOMPARE(QString::fromStdString(s.scenario.animation(id)->name), QString("B"));
    QCOMPARE(s.scenario.animation(id)->duration, 7.);
}

void ScenarioTest::aTimelineRenamedIsUndone()
{
    Show s;
    const auto id = s.timeline("A", 1);
    s.scenario.setCurrentTimeline(id);
    QUndoStack undo;
    const std::unique_ptr<QWidget> view(s.scenario.timelineEditor(&undo));
    const auto buttons = view->findChildren<QPushButton *>();
    const auto rename = std::ranges::find_if(buttons, [](auto *b) { return b->text().startsWith("Rename"); });
    QVERIFY(rename != buttons.end());
    QTimer::singleShot(0, this, [] {
        if (auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
            dialog->setTextValue("B");
            dialog->accept();
        }
    });
    (*rename)->click();
    const auto name = [&] { return QString::fromStdString(s.scenario.animation(id)->name); };
    QCOMPARE(name(), QString("B"));
    QCOMPARE(undo.count(), 1);
    undo.undo();
    QCOMPARE(name(), QString("A"));
    undo.redo();
    QCOMPARE(name(), QString("B"));
}

// What changes elsewhere while the dialog is open (an input, another window) stays
void ScenarioTest::aRuleOrAPresetEditedKeepsTheOthers()
{
    Show s;
    const auto id = s.timeline("A", 1);
    auto first = launch(id), second = launch(id);
    first.name = "first";
    second.name = "second";
    s.scenario.setTriggers({first, second});
    const auto during = [&](const std::function<void()> &change) {
        QTimer::singleShot(0, this, [change] {
            change();
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                dialog->findChildren<QLineEdit *>().first()->setText("edited");
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            }
        });
    };
    const auto names = [](const auto &list) {
        QStringList out;
        for (const auto &x : list) out << x.name;
        return out;
    };
    during([&] { // the rule before it goes, another comes
        auto third = launch(id);
        third.name = "third";
        s.scenario.setTriggers({second, third});
    });
    s.scenario.editRule(nullptr, 1);
    QCOMPARE(names(s.scenario.triggers()), QStringList({"edited", "third"}));
    scenario::Preset one, two;
    one.name = "one";
    two.name = "two";
    s.scenario.setPresets({one, two});
    const std::unique_ptr<QWidget> editor(s.scenario.presetEditor());
    editor->findChild<QTableWidget *>("savedPresets")->setCurrentCell(1, 0);
    auto *edit = editor->findChild<QPushButton *>("editPreset");
    QVERIFY(edit->isEnabled());
    during([&] {
        auto presets = s.scenario.presets();
        presets.removeFirst();
        scenario::Preset three;
        three.name = "three";
        presets.append(three);
        s.scenario.setPresets(presets);
    });
    edit->click();
    QCOMPARE(names(s.scenario.presets()), QStringList({"edited", "three"}));
}

// A section held by a variable that is no longer there: looking at its properties and saying OK does not take the hold off
void ScenarioTest::aMissingHoldIsKept()
{
    Show s;
    Sequencer::Sequence sequence;
    for (int i = 0; i < 2; ++i) {
        auto &step = sequence.steps.emplace_back();
        step.section = "Intro";
        step.control.holds[0] = 99;
    }
    s.scenario.sequencer().add(sequence);
    s.scenario.sequencer().setCurrent(0);
    const std::unique_ptr<QWidget> view(s.scenario.scoreView(false));
    view->resize(800, 500);
    view->show();
    auto *tree = view->findChild<QTreeWidget *>();
    QVERIFY(tree && tree->topLevelItemCount());
    auto *item = tree->topLevelItem(0);
    while (item->childCount()) item = item->child(0);
    tree->setCurrentItem(item);
    const auto buttons = view->findChildren<QPushButton *>();
    const auto properties = std::ranges::find_if(buttons, [](auto *b) { return b->text().startsWith("Properties"); });
    QVERIFY(properties != buttons.end());
    bool opened = false;
    QTimer::singleShot(0, this, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        opened = true;
        for (auto *box : dialog->findChildren<QComboBox *>())
            if (box->itemText(0) == "Whole section") box->setCurrentIndex(0);
        dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
    });
    (*properties)->click();
    QVERIFY(opened);
    QCOMPARE(s.scenario.sequencer().sequence(0).steps[0].control.holds[0], 99u);
}

void ScenarioTest::aPanelGoneUnderItsDialogCancelsIt()
{
    Show s;
    QPointer<QWidget> panel = new QWidget;
    QTimer::singleShot(0, this, [&] { delete panel; });
    s.scenario.editRule(panel, -1);
    QVERIFY(!panel);
    QVERIFY(s.scenario.triggers().isEmpty());
}

QTEST_MAIN(ScenarioTest)
#include "scenario_test.moc"
