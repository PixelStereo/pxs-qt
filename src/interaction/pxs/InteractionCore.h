#pragma once
// The interactions of this layer (Interactions.h, InteractionGraph.h: Qt types) and pxs-core's (pxs/core/interaction: no Qt), field by
// field. pxs-core runs them (InteractionRunner); this layer keeps the Qt face the applications and the editors are written on. Nothing is
// read through JSON on the way: what the application holds is taken as it is, never refused by a file's limits.
//
// This header names pxs-core's types: an application includes it only where it speaks to pxs-core itself.
#include "InteractionGraph.h"
#include "Interactions.h"
#include "OnsetAnalysis.h"

#include <pxs/Parameter.h>
#include <pxs/core/interaction/graph.h>
#include <pxs/core/interaction/interaction.h>
#include <pxs/core/interaction/runner.h>

#include <QVariant>

namespace pxs::interaction {

namespace core = pxs::core::interaction;

core::Interaction toCore(const Interaction &it);
Interaction fromCore(const core::Interaction &it);
core::Stage toCore(const InteractionStage &s);
InteractionStage fromCore(const core::Stage &s);
core::Consequence toCore(const InteractionConsequence &c);
InteractionConsequence fromCore(const core::Consequence &c);
core::Condition toCore(const InteractionCondition &c);
InteractionCondition fromCore(const core::Condition &c);
core::Event toCore(const InteractionEvent &e);
InteractionEvent fromCore(const core::Event &e);
core::Group toCore(const InteractionGroup &g);
InteractionGroup fromCore(const core::Group &g);
core::Graph toCore(const InteractionGraph &g);
InteractionGraph fromCore(const core::Graph &g);
InteractionTelemetry fromCore(const core::Telemetry &t);
core::OnsetFlux toCore(const OnsetFlux &f);

// What is at an address, as the runner needs it
core::Info toCore(const ParamInfo &info);
// A value the runner writes: a number (double), a switch (bool), a choice's key (QString); an action: an invalid QVariant
QVariant toVariant(const pxs::core::Value &v);

} // namespace pxs::interaction
