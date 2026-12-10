// ATC as outputs of the timecode clocks (TimecodeExtra): a small picture with the timecode burned in, sent over NDI and over OMT, each
// frame carrying it as its timecode. The transports are pxs-av's: their runtimes are loaded when an output is first switched on.
#pragma once
#include <pxs/devicemanager/Timecodes.h>

#include <pxs/av/video.h>

#include <vector>

namespace pxs::devicemanager {

// "ATC · NDI" and "ATC · OMT". `load` says where their libraries are looked for.
std::vector<TimecodeExtra> atcOutputs(const pxs::av::LoadOptions &load = {});

} // namespace pxs::devicemanager
