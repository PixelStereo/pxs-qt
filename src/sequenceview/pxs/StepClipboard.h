#pragma once

#include <pxs/core/sequence/document.h>
#include <span>

namespace pxs::sequenceview {

inline constexpr auto stepsMime = "application/x-pxs-sequence-steps";

bool copySteps(std::span<const core::sequence::Step> steps);
std::vector<core::sequence::Step> readSteps();

} // namespace pxs::sequenceview
