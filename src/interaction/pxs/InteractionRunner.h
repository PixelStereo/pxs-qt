#pragma once
// The interactions run, for an application written on Qt types: the list of interactions and the graph, the events of their sources, and
// the chains stepped each frame, their results written to their targets. pxs-core runs them (pxs/core/interaction/runner.h, the same code
// as the Dart applications); this is its Qt face, converting at the edge (pxs/InteractionCore.h). This header names no pxs-core type.
//
// The application gives an InteractionHost: what is at an address of a holder (its declaration, its value now) and how a value is written
// there. A holder is a layer, a device…, by its id; 0 is the application's own. Everything else an application does around a write (a
// locked layer, a fade let go, its own outputs, OSC sent, audio measured, an ADSR control, its journal) is a hook, none of them needed.
//
// Threads: feed() and the learning are safe from any thread (the runner's own lock) and never call the host. Everything else is called with
// the application's lock held (the one its values are under), on the thread that steps; the host is called only from inside those calls.
// There is no clock: time moves by the dt given to step(), the learning's settle time too.
//
// What stays the application's, around the runner: its journal of the events (log them before feed()), its own output buffers (cleared
// before step() when they are rebuilt each frame), what follows an edit of the list or the graph (the setters only change the runner: the
// application updates its MIDI inputs with wantsMidi() and tells its views), and how its views read the levels (sampleLevels() wants the
// application's lock: a view takes it with a try).
#include "InteractionGraph.h"
#include "Interactions.h"
#include <pxs/core/interaction/onset_analysis.h>

#include <pxs/Parameter.h>

#include <QString>
#include <QVariant>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace pxs::interaction {

class InteractionHost
{
public:
    virtual ~InteractionHost() = default;

    // ---- needed

    // The declaration of what is at that address (its type, access, range, step, choices, colour or point component); false: nothing
    virtual bool parameterInfo(quint64 holder, const QString &path, ParamInfo *info) const = 0;
    // Its value now as a number: a number, a switch 0 / 1, a choice's index (what an Internal source follows, what a pick-up compares)
    virtual bool readNumber(quint64 holder, const QString &path, double *value) const = 0;
    // Writes a value: a number (double), a switch (bool), a choice's key (QString); an invalid QVariant fires an action. False: not written
    virtual bool writeValue(quint64 holder, const QString &path, const QVariant &value) = 0;

    // ---- hooks (by default: nothing)

    virtual bool holderWritable(quint64 holder) const { Q_UNUSED(holder) return true; } // false: a locked layer
    virtual void written(quint64 holder, const QString &path) { Q_UNUSED(holder) Q_UNUSED(path) } // a fade on it lets go
    // An output of the application's own at that address of holder 0 (a device, OSC, DMX, MIDI…): true when it is one, written or not
    virtual bool writeOutput(const QString &path, double value, bool action) { Q_UNUSED(path) Q_UNUSED(value) Q_UNUSED(action) return false; }
    virtual bool rewritesEachFrame(const QString &path) const { Q_UNUSED(path) return false; } // written each frame, even unchanged (DMX)
    // An Action's consequence that sets a value: true when the application did it (NyxMap ramps a number over its time); false lets it be
    // done the default way (an output of its own, else the value set at once). An OSC consequence goes to sendOsc
    virtual bool runConsequence(const InteractionConsequence &c, double sourceValue) { Q_UNUSED(c) Q_UNUSED(sourceValue) return false; }
    virtual void sendOsc(const InteractionConsequence &c, double sourceValue) { Q_UNUSED(c) Q_UNUSED(sourceValue) }
    // Audio: the program mix (input false) or the live input. A band's level (Hz), the overall level, the onset, the flux of the last hops
    virtual double audioBand(bool input, double low, double high) { Q_UNUSED(input) Q_UNUSED(low) Q_UNUSED(high) return 0; }
    virtual double audioLevel(bool input) { Q_UNUSED(input) return 0; }
    virtual double audioOnset(bool input) { Q_UNUSED(input) return 0; }
    virtual pxs::core::interaction::OnsetFlux audioFlux(bool input)
    {
        Q_UNUSED(input)
        return {};
    }
    // An ADSR control of the application (an Envelope filter follows its four numbers): false, none of that key
    virtual bool adsr(const QString &key, std::array<double, 4> *attackDecaySustainRelease) const { Q_UNUSED(key) Q_UNUSED(attackDecaySustainRelease) return false; }
    virtual void fired(quint64 interaction, bool met) { Q_UNUSED(interaction) Q_UNUSED(met) } // an Action's answer changed
};

class InteractionRunner
{
public:
    explicit InteractionRunner(InteractionHost &host);
    ~InteractionRunner();
    InteractionRunner(const InteractionRunner &) = delete;
    InteractionRunner &operator=(const InteractionRunner &) = delete;

    // ---- the list
    std::vector<Interaction> interactions() const;
    std::vector<InteractionGroup> groups() const;
    // The whole list (undo, a file); ids 0 are given one, names made unique; the state of those that stay is kept (a fader held is not let
    // go by an edit), unless what drives them changed. With the groups: those of an unknown parent go to the top level
    void setInteractions(const std::vector<Interaction> &list);
    void setInteractions(const std::vector<Interaction> &list, const std::vector<InteractionGroup> &groups);
    quint64 addInteraction(const Interaction &it); // its id
    bool setInteraction(const Interaction &it);    // by its id
    bool removeInteraction(quint64 id);
    // Where a target is set: a point (path/x, path/y) gets its Y input, made from the X one
    void configureTarget(Interaction &it, quint64 holder, const QString &path) const;

    // ---- the graph
    InteractionGraph graph() const;
    bool setGraph(const InteractionGraph &graph, QString *error = nullptr);

    // ---- a document: {"interactions": […], "interaction_groups": […], "interaction_graph": {…}}, the keys of a NyxMap project. All or
    // nothing: a document that is not one, is past pxs-core's limits, or whose graph does not compile changes nothing
    QByteArray toJson() const;
    bool load(const QByteArray &json, QString *error = nullptr);

    // ---- the sources' events (any thread)
    void feed(const InteractionEvent &e);
    void setLearning(bool on, std::optional<InteractionSource> kind = std::nullopt);
    bool learning() const;
    // The distinct sources heard while learning (pressed keys only), once `settleSeconds` of steps have passed since the first one
    std::vector<InteractionEvent> takeLearned(double settleSeconds = 0.3);
    std::uint64_t droppedEvents() const;
    // An Internal Action follows an application's control ("control/…" of holder 0): each value, as an event. The application's lock held
    void feedControlAction(const QString &path, double value);

    // ---- each frame: the chains step by dt seconds and their targets are written through the host
    void step(double dt);
    void reset(); // every chain starts again
    void invalidateOutputs(const QString &prefix);
    void remapControlEvents(const std::function<void(QString &)> &remap);

    // ---- what is shown and asked
    bool levels(quint64 id, double *level, double *output, double *curveIn) const;
    void sampleLevels(std::vector<InteractionTelemetry> *out) const; // sorted by id
    bool oscAddressClaimed(const QString &address) const;            // an enabled OSC source listens to it
    bool wantsMidi() const;                                          // an enabled MIDI source (or learning)
    std::optional<double> lastOutput(quint64 id) const;              // a Mapping's last result
    std::optional<double> sharedOutput(quint64 id) const;            // a Mapping's last result after its shared filters

private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace pxs::interaction
