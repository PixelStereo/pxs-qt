// The bytes of a DMX packet or of a level as the tests hold them (QByteArray), and pxs-core's (std::vector<std::uint8_t>)
#pragma once

#include <pxs/Dmx.h>

#include <QByteArray>
#include <cstdint>
#include <vector>

inline std::vector<std::uint8_t> toBytes(const QByteArray &b)
{
    const auto *first = reinterpret_cast<const std::uint8_t *>(b.constData());
    return std::vector<std::uint8_t>(first, first + b.size());
}

inline QByteArray toQt(const std::vector<std::uint8_t> &b)
{
    return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size()));
}

inline QByteArray encodeFrame(const pxs::dmx::Frame &f)
{
    return toQt(pxs::dmx::encode(f));
}

inline bool decodeFrame(const QByteArray &packet, bool sacn, pxs::dmx::Frame &f)
{
    return pxs::dmx::decode(reinterpret_cast<const std::uint8_t *>(packet.constData()), std::size_t(packet.size()), sacn, f);
}
