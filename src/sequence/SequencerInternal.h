// What the files of the sequencer share and nobody else sees. Not an interface: the sequencer is pxs/Sequencer.h.
#pragma once

#include "pxs/Sequencer.h"

namespace pxs {

// A step's run, from its GO
inline Sequencer::Run runOf(const Sequencer::Step &st, int k, bool chain, quint64 owner, const BeatClock &clock, const Sequencer::Sequence &s)
{
    Sequencer::Run r;
    r.step = k;
    r.sequenceId = owner;
    r.target = st;
    r.snapshot = st.timeline ? 0 : st.snapshot;
    // In beats: at the tempo of now. A GO that follows a grid waits for its line first, then the pre-wait counts
    // (a sequence on a timecode clock has no grid: its steps go when the clock says)
    const double unit = s.beats ? clock.secondsPerBeat() : 1.0;
    const double grid = s.clockParam.isEmpty() ? clock.secondsToNext(st.quantize) : 0.0;
    r.preWait = chain ? std::max(0.0, st.preWait) * unit + grid : 0.0;
    r.postWait = std::max(0.0, st.postWait) * unit;
    r.next = chain ? st.next : Sequencer::StepContinue::Wait;
    for (Sequencer::Step &action : r.target.actions) { // in seconds from here on; an audition has no waits
        action.preWait = chain ? std::max(0.0, action.preWait) * unit : 0.0;
        action.postWait = chain ? std::max(0.0, action.postWait) * unit : 0.0;
    }
    return r;
}

} // namespace pxs
