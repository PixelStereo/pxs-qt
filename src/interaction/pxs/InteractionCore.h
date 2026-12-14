#pragma once
// What stays of the conversions between this layer's Qt types and pxs-core's: the declaration of what is at an address (ParamInfo, Qt strings) and the
// audio flux. The interaction, the graph, the event, the condition, the consequence, the group and the telemetry are pxs-core's own types
// (Interactions.h names them for this layer; the texts are UTF-8).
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

core::OnsetFlux toCore(const OnsetFlux &f);

// What is at an address, as the runner needs it
core::Info toCore(const ParamInfo &info);
// A value the runner writes: a number (double), a switch (bool), a choice's key (QString); an action: an invalid QVariant
QVariant toVariant(const pxs::core::Value &v);

} // namespace pxs::interaction
