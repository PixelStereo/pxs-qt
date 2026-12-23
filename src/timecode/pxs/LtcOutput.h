// The sound card as TimecodeRouter wants it for LTC: an output of the system, opened by pxs-core::audio (48 kHz float, with the
// device's own channels). Header only: what includes it links pxs-core::audio
#pragma once
#include <pxs/TimecodeOutputs.h>
#include <pxs/core/audio/audio.h>

namespace pxs {

class LtcOutput : public ::TimecodeRouter::AudioDevice
{
public:
    static constexpr int kRate = 48000;
    static std::unique_ptr<::TimecodeRouter::AudioDevice> make() { return std::make_unique<LtcOutput>(); } // the router's factory
    bool openPlayback(const QString &name, Playback cb, QString *error) override // "@default": the system's
    {
        core::audio::StreamOptions options;
        options.sampleRate = kRate;
        options.channels = 0;
        if (name != QLatin1String("@default")) options.device = name.toStdString();
        std::string reason;
        m_stream = core::audio::openOutput(options, std::move(cb), &reason);
        if (!m_stream && error) *error = QString::fromStdString(reason);
        return bool(m_stream);
    }
    QString name() const override { return m_stream ? QString::fromStdString(m_stream->deviceName()) : QString(); }
    int channels() const override { return m_stream ? m_stream->channels() : 0; }
    bool connected() override { return !m_stream || m_stream->connected(); }

private:
    std::unique_ptr<core::audio::Stream> m_stream;
};

} // namespace pxs
