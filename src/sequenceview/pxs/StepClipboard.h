#pragma once

#include <pxs/core/sequence/document.h>
#include <span>
#include <QString>

namespace pxs::sequenceview {

inline constexpr auto stepsMime = "application/x-pxs-sequence-steps";

bool copySteps(std::span<const core::sequence::Step> steps, const QString &origin = {});
std::vector<core::sequence::Step> readSteps(const QString &origin = {}, bool *foreign = nullptr);

} // namespace pxs::sequenceview
