#pragma once
// The automatic links of a show may not loop. Not installed.
#include <pxs/Scenario.h>

#include <map>
#include <vector>

namespace pxs::scenario {

// Only automatic links participate. A gate or debounce cannot guarantee termination.
template<class Key>
bool cyclic(const std::multimap<Key, Key> &links)
{
    std::map<Key, std::size_t> incoming;
    for (const auto &[from, to] : links) {
        incoming.try_emplace(from, 0);
        ++incoming[to];
    }
    std::vector<Key> ready;
    for (const auto &[node, count] : incoming)
        if (!count) ready.push_back(node);
    auto remaining = links.size();
    while (!ready.empty()) {
        const auto [first, last] = links.equal_range(ready.back());
        ready.pop_back();
        for (auto it = first; it != last; ++it) {
            --remaining;
            if (--incoming.at(it->second) == 0) ready.push_back(it->second);
        }
    }
    return remaining != 0;
}

inline bool hasFeedback(const QList<Trigger> &rules)
{
    using Key = std::pair<quint64, QString>;
    std::multimap<Key, Key> relays;
    std::multimap<quint64, quint64> completions;
    for (const auto &rule : rules) {
        if (rule.completed) completions.emplace(rule.completed, rule.timeline);
        else if (!rule.timeline) relays.emplace(Key{rule.source.device, rule.source.path},
                                               Key{rule.target.device, rule.target.path});
    }
    return cyclic(relays) || cyclic(completions);
}

} // namespace pxs::scenario
