#pragma once
#include "Interactions.h"

#include <pxs/core/interaction/graph.h>

#include <QJsonObject>
#include <QString>

namespace pxs::interaction {

// Edited off the render path. Stable node IDs identify state independently of layout and fan-out. Only explicit combiners may have more
// than one input. pxs-core's own graph (pxs/core/interaction/graph.h): compile(), connect() are its; the JSON is its, in Qt's types.
using InteractionGraph = pxs::core::interaction::Graph;

QJsonObject interactionGraphToJson(const InteractionGraph &graph);
// False (and `error` says why) when the document is not a graph or does not compile; `result` is then untouched
bool interactionGraphFromJson(const QJsonObject &json, InteractionGraph *result, QString *error = nullptr);

// The same for a graph: the holders its nodes read and write
std::set<std::uint64_t> referencedHolders(const InteractionGraph &graph);

} // namespace pxs::interaction
