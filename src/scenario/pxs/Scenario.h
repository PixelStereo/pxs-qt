#pragma once

#include <pxs/devicemanager/Context.h>
#include <pxs/core/animation/animation.h>
#include <pxs/core/animation/host.h>
#include <pxs/core/scenario/scenario.h>
#include <pxs/core/sequence/clock_follower.h>
#include <QPointF>
#include <pxs/SequenceView.h>

#include <QElapsedTimer>
#include <QTimer>
#include <functional>
#include <map>
#include <set>

class QUndoStack;

namespace pxs::scenario {

struct Address {
    quint64 device = 0;
    QString path;
    bool operator==(const Address &) const = default;
};

// Track holders are serialized as exact JSON numbers.
inline constexpr quint64 VariableHolder = (quint64(1) << 53) - 1;
inline constexpr quint64 TimelineHolder = VariableHolder - 1;

struct Variable {
    quint64 id = 0;
    QString name;
    Address source;
    bool mapping = false;
    bool clamp = true;
    double inputLow = 0, inputHigh = 1, outputLow = 0, outputHigh = 1;
    int smoothing = 0; // response time in milliseconds
    // The same input read the same way: what is known of one holds for the other, whatever their names and their smoothing
    bool sameSignal(const Variable &o) const
    {
        return source == o.source && mapping == o.mapping && clamp == o.clamp && inputLow == o.inputLow && inputHigh == o.inputHigh
            && outputLow == o.outputLow && outputHigh == o.outputHigh;
    }
};

struct Trigger {
    using Mode = core::scenario::Mode;
    using Retrigger = core::scenario::Retrigger;
    using Edge = core::scenario::Edge;
    QString name;
    Address source, target; // target for a numeric relay
    quint64 timeline = 0;  // or launch this timeline on a rising edge
    quint64 other = 0;     // timeline to replace or wait for
    double threshold = 0.65;
    int debounce = 300;
    Mode mode = Mode::Parallel;
    Retrigger retrigger = Retrigger::Ignore;
    quint64 onlyWhile = 0;
    Edge edge = Edge::Rising;
    quint64 completed = 0;
    std::optional<QPointF> graphPosition;
    QString scene;
};

struct Preset {
    using Scope = core::scenario::CaptureScope::Mode;
    struct Entry { Address target; double value = 0; };
    QString name;
    Scope scope = Scope::Empty;
    QList<Entry> entries;
    core::tree::Preset timing{};
    static std::string key(const Address &target);
    void syncValues();
    quint64 id = 0; // Zero requests a new identity on insertion.
};

struct Event {
    double time;
    QString source, result;
    quint64 cause = 0;
};

struct Sample {
    double time;
    Address source;
    double value, threshold;
    quint64 cause;
};

struct RunSpan {
    quint64 timeline;
    double start, end, passDuration;
    int passes; // 0: endless
    bool completed = false;
};

class Scenario : public QObject, public Sequencer::Host, public sequenceview::SequenceViewHost,
             public core::animation::Host, private core::animation::Sink
{
    Q_OBJECT
public:
    using Animation = core::animation::Animation;
    explicit Scenario(devicemanager::Context &context, QObject *parent = nullptr);
    devicemanager::Context &context() const { return m_context; }
    Sequencer &sequencer() { return m_seq; }
    const Animation *animation(quint64 id) const;
    void setAnimation(quint64 id, const Animation &animation);
    quint64 addTimeline(const QString &name);
    void removeTimeline(quint64 id);
    void setCurrentTimeline(quint64 id);
    void setTriggers(QList<Trigger> triggers);
    const QList<Variable> &variables() const { return m_variables; }
    void saveVariable(Variable variable);
    bool connected(quint64 variable) const; // to a source. One that is not is set by hand or by a rule, and keeps its value
    void removeVariable(quint64 id);
    QString addressName(const Address &address) const;
    std::optional<double> value(const Address &address) const;
    static bool capturable(const core::tree::ParamInfo &param);
    QList<Address> presetScope() const;
    core::scenario::CaptureScope::Result capture(const core::scenario::CaptureScope &scope) const;
    std::optional<double> captureValue(const Address &target) const;
    quint64 timelineFromPreset(int index, const QString &name);
    QWidget *setupView(QUndoStack *undo, QWidget *parent = nullptr);
    void appendPresetCue(int preset, QUndoStack *undo);
    void confirmRemoveTimeline(QWidget *parent, quint64 id, QUndoStack *undo);
    void setPresets(QList<Preset> presets);
    const QList<Trigger> &triggers() const { return m_triggers; }
    const QList<Preset> &presets() const { return m_presets; }
    const QList<Event> &events() const { return m_events; }
    const QList<RunSpan> &runs() const { return m_runs; }
    const QList<Sample> &samples() const { return m_samples; }
    double elapsed() const { return double(m_uptime.elapsed()) / 1000.0; }
    // A value put in by hand, as if the source had sent it. It has no heartbeat to lose: it holds until the source's next value.
    // A variable connected to nothing is set by its own address
    void simulate(const Address &source, double value);
    void replay();
    void startRecording();
    void stopRecording();
    void replaySession();
    void stopReplay();
    bool recording() const { return m_recording; }
    bool replaying() const { return m_replaying; }
    int recordedSamples() const { return int(m_session.samples().size()); }
    void editRule(QWidget *parent, int rule);
    QWidget *graphView(QUndoStack *undo, QWidget *parent = nullptr);
    std::optional<QPointF> timelinePosition(quint64 id) const;
    void setTimelinePosition(quint64 id, QPointF position);
    void setRulePosition(int index, QPointF position);
    // Whether what the show plays is sent to the devices. Off (a new or loaded show): everything runs the same, on the real inputs too,
    // and nothing leaves. Switching stops nothing: turned on, what is playing is sent from its next tick; what was recalled or relayed
    // before is not. A replay turns it off, and turning it on ends a replay
    void setOutputsEnabled(bool on);
    bool outputsEnabled() const { return m_outputs; }
    // The same, for a button: asks first when turning it on would send at once
    void switchOutputs(QWidget *parent, bool on);
    bool playing() const; // a timeline, a preset's fade or a cue is on its way
    // The former names: outputs that are off
    void setSimulation(bool on) { setOutputsEnabled(!on); }
    bool simulation() const { return !m_outputs; }
    bool recall(int index);
    void transport(quint64 id, core::timeline::Action action, double value = 0);
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject &object, const std::function<bool()> &prepare = {});

    // Independent embeddable views of the same model.
    QWidget *variablesView(QWidget *parent = nullptr);
    QWidget *timelineList(QUndoStack *undo, QWidget *parent = nullptr);
    QWidget *parameterView(QWidget *parent = nullptr);
    QWidget *timelineEditor(QUndoStack *undo, QWidget *parent = nullptr);
    QWidget *sequenceEditor(QUndoStack *undo, QWidget *parent = nullptr);
    QWidget *interactionEditor(QWidget *parent = nullptr);
    QWidget *presetEditor(QWidget *parent = nullptr, bool allowAdd = true);
    QWidget *scoreView(bool live, QWidget *parent = nullptr);
    struct Cause {
        QString input, decision, output;
        bool waiting = false;
    };
    QList<Cause> causes(const Sequencer::Step &step, bool currentCue) const;
    core::sequence::CueControl::Assessment assess(const core::sequence::CueControl &) const;
    QString waitingFor(const core::sequence::CueControl &control) const;
    bool permits(const core::sequence::CueControl &) const override;
    void cueTimeline(const Sequencer::Step &) override;
    QWidget *activityView(QWidget *parent = nullptr, bool showStopAll = true);
    QWidget *eventView(QWidget *parent = nullptr);
    QWidget *traceView(QWidget *parent = nullptr);

    std::vector<std::pair<quint64, QString>> timelines() const override;
    quint64 currentTimeline() const override { return m_current; }
    void controlTimeline(std::uint64_t id, core::timeline::Action action, double value,
                         core::timeline::Loop loop, int repeat) override;
    double timelinePlayTime(std::uint64_t id) const override;
    double timelineRemaining(std::uint64_t id) const override;
    const pxs::BeatClock &beatClock() const override { return m_beat; }
    void stopAll(Sequencer &sequencer) override;
    QString presetTargetName(const std::string &path) const override;
    QString cueName(const Sequencer::Step &step, int index) const;
    QString presetName(quint64 id) const;
    const core::tree::Preset *preset(quint64 id) const override;
    bool hasPreset(std::uint64_t id) const override;
    bool recallPreset(std::uint64_t id, const Sequencer::StepFade &, const core::tree::Preset &) override;
    double presetDuration(std::uint64_t id, const Sequencer::StepFade &, const core::tree::Preset &) const override;
    void finishRecalls() override;
    bool fadingPresets() const { return m_ramps.active(); }
    std::vector<core::tree::ParamInfo> animatableParams(std::uint64_t holder) const override;
    bool animParamValue(std::uint64_t holder, const std::string &path, double *value) const override;
    bool animationFilterSignal(const core::animation::Player::Key &key, double *input,
                               std::vector<double> *stages) const override;

signals:
    void changed();
    void selectionChanged();
    void timelineEditorRequested();
    void sequenceEditorRequested();
    void projectLoaded();
    void deviceManagerRequested();
    void frame();
    void eventAdded();
    void outputsChanged(bool on);
    void simulationChanged(bool on); // the former name: true when the outputs are off
    void sessionChanged();
    void graphLayoutChanged();

private:
    std::map<quint64, core::sequence::CueControl> m_controls;
    static constexpr qint64 HeartbeatMs = 750;
    struct Reception { qint64 time; bool lasting; }; // lasting: by hand, or replayed
    std::map<quint64, Reception> m_received;
    using OutputKey = std::pair<quint64, QString>;
    using Fade = core::sequence::ReleaseFade<OutputKey>;
    std::map<OutputKey, quint64> m_owners;
    std::map<quint64, Fade> m_fades;
    void advanceFades();
    void checkHolds();
    bool armed(const Trigger &) const;
    using Values = std::map<OutputKey, double>;
    void dropReferences(const std::function<bool(const Address &)> &gone, quint64 timeline = 0);
    void syncGraph();
    void seedGraph();
    void restart(Values values);
    // The time of the input or of the step being played (a replay's is the recorded one), else the clock's
    core::scenario::Time now() const { return m_passTime.value_or(m_uptime.elapsed()); }
    void input(const Address &source, double value, core::scenario::Time time, bool lasting);
    quint64 driver(const OutputKey &key);
    core::scenario::State state(core::scenario::Id id) const;
    void dispatch(const core::scenario::Decision &decision);
    void tick();
    void advanceTimelines(double dt, core::scenario::Time time);
    void receive(Address source, double value);
    void drainInputs();
    void note(const QString &source, const QString &result);
    void endSpan(quint64 id, bool completed = false);
    bool output(Address address, double value, bool event = false);
    bool setNumber(std::uint64_t holder, const std::string &path, double value) override;
    bool setColor(std::uint64_t holder, const std::string &path, const std::array<double, 3> &value) override;
    bool setPoint(std::uint64_t holder, const std::string &path, double x, double y) override;
    bool setEvent(std::uint64_t holder, const std::string &path, const core::timeline::Key &key) override;
    bool currentNumber(std::uint64_t holder, const std::string &path, double *value) const override;
    void evaluate(const Address &source, double value);
    void publishTimelineSignals();

    devicemanager::Context &m_context;
    pxs::BeatClock m_beat;
    Sequencer m_seq;
    core::sequence::ClockFollower m_sequenceClock;
    std::map<quint64, Animation> m_animations;
    core::animation::Player m_player;
    quint64 m_current = 0, m_next = 1, m_writing = 0;
    QList<Trigger> m_triggers;
    core::scenario::Graph m_graph;
    core::scenario::Session m_session;
    QElapsedTimer m_sessionClock;
    qint64 m_captureOrigin = 0, m_replayOrigin = 0, m_replayOffset = 0;
    quint64 m_replayGeneration = 0;
    struct PendingInput { Address source; double value; qint64 time; };
    QList<PendingInput> m_inputs;
    bool m_draining = false;
    bool m_overflow = false;
    bool m_recording = false, m_replaying = false;
    QTimer m_sessionUiTimer;
    std::map<quint64, QPointF> m_positions;
    std::map<quint64, double> m_sessionBaseline;
    Values m_sessionInitialValues;
    int presetIndex(quint64 id) const;
    quint64 m_nextPreset = 1;
    QList<Preset> m_presets;
    QString m_lastPreset;
    core::tree::NumericPresetPlayback<OutputKey> m_ramps;
    void advancePresets(bool finish = false);
    QList<Variable> m_variables;
    std::map<quint64, double> m_variableTargets;
    struct DeferredWrite { Address address; double value; bool event; };
    QList<DeferredWrite> m_deferredWrites;
    std::set<OutputKey> m_evaluating;
    QList<Event> m_events;
    QList<RunSpan> m_runs;
    QList<Sample> m_samples;
    QList<quint64> m_testBaseline;
    quint64 m_cause = 0, m_nextCause = 1;
    struct Test { Address source; double value; Values before; };
    std::optional<Test> m_lastTest;
    std::optional<core::scenario::Time> m_passTime;
    std::map<OutputKey, quint64> m_drivers; // see driver()
    bool m_driversStale = true;
    QTimer m_timer;
    QElapsedTimer m_clock, m_uptime;
    bool m_outputs = false;
    bool m_ticking = false;
    Values m_values;
    std::set<std::tuple<quint64, QString, quint64>> m_conflicts;
};

} // namespace pxs::scenario
