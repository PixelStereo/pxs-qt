#pragma once
// What Devices has sent, so that only what changes goes out: the values (kept by the registry) and the MIDI messages. Forgotten
// here and nowhere else: for a device, or for every device patched on an endpoint (its destination moved, came back, or lost
// what it had been told)
#include "DevicesInternal.h"

namespace pxs::devices {

struct SendState
{
    std::map<std::pair<quint64, std::string>, pxs::core::midi::Bytes> midi; // by device and path

    void forget(pxs::core::device::Registry &registry, quint64 id)
    {
        registry.forgetSent(id);
        for (auto it = midi.begin(); it != midi.end();) it = it->first.first == id ? midi.erase(it) : std::next(it);
    }
    void forgetEndpoint(pxs::core::device::Registry &registry, quint64 endpoint)
    {
        for (const Device *d : registry.devices())
            if (patchedOn(*d, endpoint)) forget(registry, d->id);
    }
};

} // namespace pxs::devices
