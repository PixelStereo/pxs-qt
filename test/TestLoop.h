#pragma once
// The network loop the tests give to a Devices or a Client. A LoopPump runs it from the Qt event loop, as pxs::App does, so
// what a test connects to is actually driven. Built on first use (after the QApplication exists); it outlives every test.
#include <memory>
#include <pxs/LoopPump.h>
#include <pxs/core/net/loop.h>

namespace pxs::testing {
inline pxs::core::net::Loop &testLoop()
{
    struct Holder {
        pxs::core::net::Loop loop;
        std::unique_ptr<pxs::LoopPump> pump;
    };
    static Holder holder;
    if (!holder.pump) holder.pump = std::make_unique<pxs::LoopPump>(holder.loop);
    return holder.loop;
}
} // namespace pxs::testing
