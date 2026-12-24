#pragma once
// The rules of a show as pxs-core has them. Not installed.
#include <pxs/Scenario.h>

#include <vector>

namespace pxs::scenario {

inline core::scenario::Address coreAddress(const Address &address) { return {address.device, address.path.toStdString()}; }

inline std::vector<core::scenario::Rule> coreRules(const QList<Trigger> &triggers)
{
    std::vector<core::scenario::Rule> rules;
    rules.reserve(size_t(triggers.size()));
    for (const auto &t : triggers)
        rules.push_back({coreAddress(t.source), coreAddress(t.target), t.timeline, t.other, t.onlyWhile, t.completed, t.threshold, t.debounce,
                         t.mode, t.retrigger, t.edge});
    return rules;
}

inline bool hasFeedback(const QList<Trigger> &triggers) { return core::scenario::hasFeedback(coreRules(triggers)); }

} // namespace pxs::scenario
