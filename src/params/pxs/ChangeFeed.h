#pragma once
// The application's one change feed: who is told what was written, for the OSC feedback (pxs-core's ChangeFeed, one implementation for
// every application). The parameters declared here tell it (Parameter.h); an application observes it with pxs::core::ChangeFeed::Observer.

#include <pxs/core/feed/change_feed.h>

namespace pxs {

inline pxs::core::ChangeFeed &changeFeed()
{
    static pxs::core::ChangeFeed feed;
    return feed;
}

} // namespace pxs
