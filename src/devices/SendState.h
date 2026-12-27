#pragma once
// What Devices has sent, so that only what changes goes out: the values (kept by the registry) and the MIDI messages. Forgotten
// here and nowhere else: for a device, or for every device patched on an endpoint (its destination moved, came back, or lost
// what it had been told)
#include "DevicesInternal.h"

#include <chrono>

namespace pxs::devices {

struct SendState
{
    std::map<std::pair<quint64, std::string>, pxs::core::midi::Bytes> midi; // by device and path
    // OSCQuery: when a value was last asked for, sent or not. Within kStream of the one before, the same value is a stream that rests
    std::map<std::pair<quint64, std::string>, std::chrono::steady_clock::time_point> asked;
    static constexpr std::chrono::milliseconds kStream{500};

    bool streams(quint64 id, const std::string &path)
    {
        const auto now = std::chrono::steady_clock::now();
        auto &last = asked[{id, path}];
        const bool rests = now - last < kStream;
        last = now;
        return rests;
    }

    void forget(pxs::core::device::Registry &registry, quint64 id)
    {
        registry.forgetSent(id);
        std::erase_if(midi, [id](const auto &m) { return m.first.first == id; });
        std::erase_if(asked, [id](const auto &a) { return a.first.first == id; });
    }
    void forgetEndpoint(pxs::core::device::Registry &registry, quint64 endpoint)
    {
        for (const Device *d : registry.devices())
            if (patchedOn(*d, endpoint)) forget(registry, d->id);
    }
};

} // namespace pxs::devices
