#pragma once

#include "Anim.h"
#include <pxs/core/tree/model.h>
#include <functional>
#include <set>

namespace pxs::timeline {

// Named, collision-free address segments for a tree of timelines and their tracks.
std::string claimSegment(std::string_view label, std::set<std::string> &used);

void nameTracks(pxs::core::animation::Animation &animation, const std::set<std::string> &reserved = {});

// Declares the track parameters of a timeline. The callbacks read and replace the owning tracks.
std::vector<std::string> declareTrackTree(pxs::core::tree::Tree &tree, const std::string &path,
    const pxs::core::animation::Animation &layout, const std::function<const pxs::core::animation::Animation *()> &read,
    const std::function<void(size_t, pxs::core::animation::Track)> &write,
    const std::function<double(size_t)> &output);

bool sameTrackTree(const pxs::core::animation::Animation &left, const pxs::core::animation::Animation &right);
}
