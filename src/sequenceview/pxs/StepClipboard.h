#pragma once

#include <pxs/core/sequence/document.h>
#include <span>

namespace pxs::sequenceview {

bool copySteps(std::span<const core::sequence::Step> steps);
std::vector<core::sequence::Step> readSteps();

} // namespace pxs::sequenceview
