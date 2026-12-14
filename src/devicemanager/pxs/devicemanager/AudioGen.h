// A test signal for an audio output: white or pink noise, a tone, a beep. Played by a sink of the system on the device
// of the endpoint, on the channels asked; it starts low (-30 dB) so that a loudspeaker is not hurt by a first click.
#pragma once
#include <pxs/core/signal/test_signal.h>

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace pxs::devicemanager::audiogen {
using Signal = pxs::core::signal::Kind; // White, Pink, Tone, Beep
enum class Channels { Both, Left, Right };

// The samples, one mono stream: the sink spreads it over the channels (pxs-core generates them)
using Source = pxs::core::signal::TestSignal;

// What the sink reads: interleaved 16-bit samples (every system takes them), the mono stream on the channels chosen
class Stream : public QIODevice
{
public:
    Source source;
    Channels channels = Channels::Both;
    Stream(int rate, int channelCount, QObject *parent = nullptr) : QIODevice(parent), source(rate), m_channels(std::max(1, channelCount)) { open(ReadOnly); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 1 << 20; }
    qint64 writeData(const char *, qint64) override { return -1; }
    qint64 readData(char *data, qint64 max) override
    {
        auto *out = reinterpret_cast<int16_t *>(data);
        const qint64 frames = max / qint64(2 * m_channels);
        for (qint64 f = 0; f < frames; ++f) {
            const float s = std::clamp(source.next(), -1.f, 1.f);
            const int16_t v = int16_t(std::lrintf(s * 32767.f));
            for (int c = 0; c < m_channels; ++c) {
                const bool on = channels == Channels::Both || m_channels == 1 || (channels == Channels::Left ? c == 0 : c == 1);
                out[f * m_channels + c] = on ? v : 0;
            }
        }
        return frames * 2 * m_channels;
    }

private:
    int m_channels;
};

// The device of the system named so (its description), "@default" for the system's. One that is not there is none: a test signal meant for
// an output that was pulled out is not played on the speakers instead
inline QAudioDevice output(const QString &name)
{
    if (name.isEmpty() || name == QLatin1String("@default")) return QMediaDevices::defaultAudioOutput();
    for (const auto &d : QMediaDevices::audioOutputs())
        if (d.description() == name) return d;
    return {};
}

class Player : public QObject
{
public:
    explicit Player(QObject *parent = nullptr) : QObject(parent) {}
    ~Player() override { stop(); }
    bool playing() const { return m_sink != nullptr; }
    // Plays on the device; false if it cannot be opened (the reason is in `error`)
    bool start(const QString &deviceName, Signal signal, double frequency, double gainDb, Channels channels)
    {
        stop();
        const QAudioDevice dev = output(deviceName);
        if (dev.isNull()) { error = QObject::tr("\"%1\" is not there").arg(deviceName); return false; }
        QAudioFormat f = dev.preferredFormat();
        f.setSampleFormat(QAudioFormat::Int16);
        if (!dev.isFormatSupported(f)) { error = QObject::tr("%1: no 16-bit format").arg(dev.description()); return false; }
        m_stream = new Stream(f.sampleRate(), f.channelCount(), this);
        configure(signal, frequency, gainDb, channels);
        m_sink = new QAudioSink(dev, f, this);
        m_sink->start(m_stream);
        if (m_sink->error() != QAudio::NoError) { error = QObject::tr("%1: the output did not open").arg(dev.description()); stop(); return false; }
        error.clear();
        return true;
    }
    void configure(Signal signal, double frequency, double gainDb, Channels channels)
    {
        if (!m_stream) return;
        m_stream->source.kind = signal;
        m_stream->source.frequency = std::clamp(frequency, 20.0, 20000.0);
        m_stream->source.gain = std::pow(10.0, std::min(gainDb, 0.0) / 20.0); // never above full scale
        m_stream->channels = channels;
    }
    void stop()
    {
        if (m_sink) { m_sink->stop(); delete m_sink; m_sink = nullptr; }
        delete m_stream;
        m_stream = nullptr;
    }
    QString error;

private:
    QAudioSink *m_sink = nullptr;
    Stream *m_stream = nullptr;
};
} // namespace pxs::devicemanager::audiogen
