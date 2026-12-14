#pragma once
// DMX over the network: the frames of Art-Net and sACN are pxs-core's (pxs::core::dmx: levels as bytes, UTF-8 names, encoded
// and decoded there). Qt has no face of them; what stays here are the names an application already uses for the constants and
// the multicast address of an sACN universe as a Qt value.
#include <pxs/core/dmx/frame.h>

#include <QString>

namespace pxs::dmx {

using Frame = pxs::core::dmx::Frame;
using pxs::core::dmx::decode;
using pxs::core::dmx::encode;

constexpr int channelCount = pxs::core::dmx::kChannelCount;
constexpr quint16 artNetPort = pxs::core::dmx::kArtNetPort;
constexpr quint16 sacnPort = pxs::core::dmx::kSacnPort;

// Where an sACN universe is sent: the multicast group 239.255.<high>.<low>
inline QString sacnGroup(int universe)
{
    return QString::fromStdString(pxs::core::dmx::sacnGroup(universe));
}

} // namespace pxs::dmx
