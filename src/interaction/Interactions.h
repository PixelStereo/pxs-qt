#pragma once
// Interactions: a value of the show driven from outside (a key, a MIDI controller, an OSC message) or by another value
// of the show (Internal), without a protocol in between.
//
// An interaction takes its source's value, as the source gives it (a key 1 / 0, MIDI 0..1, OSC as sent, Internal in
// the value's own units), through its filters, one after the other in their order, each on or off (as a layer's
// effects) — none: the value as it comes:
//     ranges — Remap (a range of values to another: In Min..Max to Out Min..Max, held within Out at its ends);
//     over time — Average (of the last moments), Weighted Average (smoothed), Pulse Detection (a pulse on each sudden
//     rise, decaying), Attack Release (rises and falls at speeds of their own), Damper (a spring that follows,
//     overshooting more or less), Delay (the value of a moment ago), Speed (how fast it moves), Hold (a fall waits),
//     Debounce (a change is followed once it lasts), Auto Return (back to its rest after a time);
//     on the value — Curve (0..1 to 0..1, drawn as an animation's keys), Math (+, −, ×, ÷, modulo, power, min, max,
//     absolute, floor / ceil / round to a step, 1 − x), Clamp (kept within two values), Steps (a few levels in 0..1),
//     Threshold (0 or 1, with a margin against flicker), Toggle (flips between 0 and 1 each time it goes up past its
//     threshold: a key, a pad: on, then off);
// then the master level scales the result, which the target receives as it is, in its own units: a number that
// value; a switch is on from 0.5; a choice takes the one of that index in its list; an action (trigger) fires each
// time it goes up past 0.5.
//
// Pick-up (faders, knobs): once the target was moved by something else (a snapshot, the interface), the interaction
// leaves it alone until its own value meets the target's (it is not made to jump). Jump: it sets it at once.
//
// A whole color (an OSC 'r', or 3 / 4 numbers; or an Internal source that is a color, its address without /r /g /b) driving a color: each channel goes through the same chain — its
// filters, the master (not the alpha's) — with a filter state of its own, the result kept within 0..1; a Toggle does
// not apply. Pick-up waits for every channel to have met the target's (each within the tolerance, or crossed it) before
// it takes the color over. Alpha only with Map alpha and a fourth channel. A single number driving a color: a gray.
//
// Action mode (instead of that chain, the Mapping mode): each value the source gives (in its own units: a key 1 / 0,
// MIDI 0..1, OSC as sent, Internal in the value's own units — seconds, a switch 0 / 1, a choice's index) is tested
// against its conditions (all of them, or any). When the answer becomes true, the "if true" actions are done; when it
// becomes false, the "if false" ones (the very first answer: only if true); with no condition, each value does the
// "if true" ones. Changed conditions are tried again on an Internal source's current value, from the answer it had.
// Each action sets a value of the show — an
// action fired, a switch on / off, a choice (its index), a number — as an event of a timeline does.
//
// Sources feed events into the engine from any thread (Engine::feedInteraction); the engine runs the chains each frame
// (its lock held) and sets the targets, as an animation does (the snapshots' fades let them go).

#include <pxs/core/filter/filter.h>
#include <pxs/core/interaction/interaction.h>
#include <pxs/core/timeline/timeline.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include "OnsetAnalysis.h"
#include <array>
#include <deque>
#include <optional>
#include <set>

namespace pxs::interaction {

// The enumerations and the condition are pxs-core's own (pxs/core/interaction/interaction.h), under the names of this layer
using InteractionSource = pxs::core::interaction::Source;
inline constexpr int kInteractionSourceCount = pxs::core::interaction::kSourceCount;
// The filters and their operations are pxs-core's (pxs/core/filter/filter.h): the chain is run there; this is their Qt face
using InteractionFilter = pxs::core::filter::Kind;
inline constexpr int kInteractionFilterCount = pxs::core::filter::kKindCount;
inline constexpr int kFilterSettingCount = pxs::core::filter::kSettingCount; // a, b, c, d (Remap: In Min, In Max, Out Min, Out Max)
// A Math filter's operation on the value x, with its value a
using MathOp = pxs::core::filter::MathOp;
inline constexpr int kMathOpCount = pxs::core::filter::kMathOpCount;
QString mathOpName(MathOp op); // "x + a", "x − a"…
bool mathOpUsesValue(MathOp op);
double applyMathOp(MathOp op, double x, double a);
using MidiMessageKind = pxs::core::interaction::MidiKind;
using Takeover = pxs::core::interaction::Takeover;
using InteractionMode = pxs::core::interaction::Mode;
// A test of the source's value: Equal (within a millionth), Not Equal, Greater, Greater or Equal, Less, Less or Equal,
// In Range [a, b], Out of Range
using ConditionOp = pxs::core::interaction::ConditionOp;
inline constexpr int kConditionOpCount = pxs::core::interaction::kConditionOpCount;
QString conditionOpName(ConditionOp op); // "=", "≠", ">", "≥", "<", "≤", "in range", "out of range"

using InteractionCondition = pxs::core::interaction::Condition;

// What an Action does: sets a value of the show (a layer's id, 0: the composition) — fires an action, sets a switch
// (0 / 1), a choice (its index) or a number. A number goes there over its time (seconds; 0: at once), from where it
// is, eased by its curve (Engine::easingKeys) and the way its ramp says (an angle: the shortest way round); an action,
// a switch, a choice are set at once.
using InteractionConsequence = pxs::core::interaction::Consequence; // holder, path, UTF-8 texts, the OSC arguments as JSON text

QString interactionSourceName(InteractionSource s); // "Keyboard", "MIDI", "OSC", "Internal"
QString interactionFilterName(InteractionFilter f); // "Average"…
QString midiMessageName(MidiMessageKind k);         // "CC", "Note", "Pitch Bend", "Program"
// A filter's two settings: their names (empty: not used), their ranges and defaults
struct FilterSetting {
    QString name, suffix;
    double min = 0, max = 1, def = 0;
};
FilterSetting interactionFilterSetting(InteractionFilter f, int which); // which: 0..3 (a, b, c, d)
QString interactionFilterKey(InteractionFilter f); // as saved: "average", "math"…
InteractionFilter interactionFilterFromKey(const QString &k, bool *ok = nullptr);

// One filter of an interaction's chain is pxs-core's own (pxs/core/interaction/interaction.h: Stage); what only the Qt side does with it:
// its label, the span of numbers it lets out, what is saved
QString interactionStageName(const pxs::core::interaction::Stage &stage); // its own name, else its filter's
std::pair<double, double> interactionStageSpan(const pxs::core::interaction::Stage &stage, std::pair<double, double> input);
QJsonObject interactionStageToJson(const pxs::core::interaction::Stage &stage);
pxs::core::interaction::Stage interactionStageFromJson(const QJsonObject &o);

// What came in from a source: pxs-core's own (address and port are UTF-8)
using InteractionEvent = pxs::core::interaction::Event;
QString describeEvent(const InteractionEvent &e); // "MIDI · ch 1 · CC 7", "Key Space", "OSC /fader/1"

// A folder of the interactions list, as the layers' groups: it holds interactions and other groups (`parent`, 0: the list's
// top level). Purely for putting the list in order: it changes nothing of how its interactions run.
using InteractionGroup = pxs::core::interaction::Group;
QJsonObject interactionGroupToJson(const InteractionGroup &g); // as saved
InteractionGroup interactionGroupFromJson(const QJsonObject &o);

// The interaction is pxs-core's own (pxs/core/interaction/interaction.h): holder and path address its target, sourceHolder and sourcePath its
// Internal source; the texts are UTF-8. What the Qt side adds is below: a label, the JSON in Qt's types, what a snapshot keeps.
using Interaction = pxs::core::interaction::Interaction;

QString interactionLabel(const Interaction &it); // its name, else its source ("Key Space", "MIDI ch 1 CC 7"…)
// What a snapshot keeps of it: on / off and its chain (not its source, not its target, not its name)
QJsonObject interactionStateJson(const Interaction &it);
void applyInteractionState(Interaction &it, const QJsonObject &state);
// As saved: pxs-core's format, in Qt's JSON types. A text that is not an interaction (or is past pxs-core's limits) reads as `fallback`
QJsonObject interactionToJson(const Interaction &it);
Interaction interactionFromJson(const QJsonObject &o, const Interaction &fallback = {});
std::vector<pxs::core::interaction::Stage> interactionFiltersFromJson(const QJsonObject &o); // its "filters"
QJsonArray interactionFiltersToJson(const std::vector<pxs::core::interaction::Stage> &filters);
QJsonObject mergedJson(QJsonObject base, const QJsonObject &over); // `base` with `over`'s keys
std::vector<pxs::core::timeline::Key> straightCurve(); // 0 → 0, 1 → 1

// The holders (devices, layers…) the interactions point at, by their id: their target, their Internal source, the targets of their actions,
// their XY inputs. 0, the application's own, is not one. A holder that is absent or deleted does not take its interactions with it: they
// stay, write nothing and are written again when it is back. This is what an application gives to Devices::setReferencedDevices() so that a
// device it uses stays listed while it is away.
std::set<std::uint64_t> referencedHolders(const std::vector<Interaction> &interactions);

// Live scalar values for UI telemetry; independent of curves and source definitions.
using InteractionTelemetry = pxs::core::interaction::Telemetry;

} // namespace pxs::interaction
