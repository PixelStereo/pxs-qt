#pragma once
// The network loop the tests give to a Devices: nothing runs it (no test needs what arrives through it), and it outlives them all.
#include <pxs/core/net/loop.h>

namespace pxs::testing {
inline pxs::core::net::Loop &testLoop()
{
    static pxs::core::net::Loop loop;
    return loop;
}
} // namespace pxs::testing
