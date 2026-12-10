#pragma once
// SMPTE timecode, LTC and MTC as the Qt applications use them: pxs-core's (pxs/core/timecode/timecode.h, no Qt, where the
// logic is) with QString at the edge. The types here are the core's with that face added: either goes where the other does.

#include <pxs/core/timecode/timecode.h>

#include <QString>
#include <optional>

using TcRate = pxs::core::timecode::TcRate; // the MTC rate codes

struct Timecode : pxs::core::timecode::Timecode {
    using Core = pxs::core::timecode::Timecode;
    Timecode() = default;
    Timecode(int hours, int minutes, int seconds, int frames, TcRate r = TcRate::Fps25) : Core{hours, minutes, seconds, frames, r} {}
    Timecode(const Core &c) : Core(c) {}

    static QString rateName(TcRate r) { return QString::fromStdString(Core::rateName(r)); }
    static Timecode fromFrames(int64_t n, TcRate r) { return Core::fromFrames(n, r); }
    static Timecode fromSeconds(double s, TcRate r) { return Core::fromSeconds(s, r); }
    QString toString() const { return QString::fromStdString(Core::toString()); }
    static std::optional<Timecode> parse(const QString &s, TcRate r)
    {
        const auto read = Core::parse(s.toStdString(), r);
        return read ? std::optional<Timecode>(*read) : std::nullopt;
    }
};

struct TcReading : pxs::core::timecode::TcReading {
    using Core = pxs::core::timecode::TcReading;
    TcReading() = default;
    TcReading(double at, TcRate r, bool isRunning = false, bool isForward = true) : Core{at, r, isRunning, isForward} {}
    TcReading(const Core &c) : Core(c) {}
    Timecode timecode() const { return Core::timecode(); }
};

class TcSequence : public pxs::core::timecode::TcSequence {
public:
    std::optional<Timecode> next(const std::optional<Timecode> &clock, int step = 1)
    {
        const auto n = pxs::core::timecode::TcSequence::next(
            clock ? std::optional<Timecode::Core>(*clock) : std::nullopt, step);
        return n ? std::optional<Timecode>(*n) : std::nullopt;
    }
};

namespace ltc {

using pxs::core::timecode::ltc::encodeFrame;
using pxs::core::timecode::ltc::Encoder;
using pxs::core::timecode::ltc::Generator;

inline std::optional<Timecode> decodeFrame(const std::array<uint8_t, 80> &bits, TcRate nonDropRate)
{
    const auto t = pxs::core::timecode::ltc::decodeFrame(bits, nonDropRate);
    return t ? std::optional<Timecode>(*t) : std::nullopt;
}

class Decoder : public pxs::core::timecode::ltc::Decoder {
public:
    using pxs::core::timecode::ltc::Decoder::Decoder;
    std::optional<Timecode> take()
    {
        const auto t = pxs::core::timecode::ltc::Decoder::take();
        return t ? std::optional<Timecode>(*t) : std::nullopt;
    }
};

} // namespace ltc

namespace mtc {

using pxs::core::timecode::mtc::fullFrame;
using pxs::core::timecode::mtc::quarterFrame;

class Decoder : public pxs::core::timecode::mtc::Decoder {
public:
    std::optional<Timecode> current() const
    {
        const auto t = pxs::core::timecode::mtc::Decoder::current();
        return t ? std::optional<Timecode>(*t) : std::nullopt;
    }
};

} // namespace mtc
