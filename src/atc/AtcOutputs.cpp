#include <pxs/devicemanager/AtcOutputs.h>

#include <pxs/av/ndi.h>
#include <pxs/av/omt.h>

#include <pxs/core/timecode/timecode.h>

#include <QFont>
#include <QImage>
#include <QPainter>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

namespace pxs::devicemanager {

namespace {

using pxs::core::timecode::TcRate;
using pxs::core::timecode::TcReading;
using pxs::core::timecode::TcSequence;
using pxs::core::timecode::Timecode;

using Create = std::unique_ptr<pxs::av::VideoSender> (*)(const pxs::av::SenderOptions &, std::string *);

// One source sending a clock's timecode, from a thread of its own, paced here at the frame rate
class AtcOutput final : public TimecodeOutput
{
public:
    AtcOutput(Create create, const char *transport, const pxs::av::LoadOptions &load, const QString &name, std::function<TcReading()> read)
        : m_read(std::move(read))
    {
        pxs::av::SenderOptions options;
        options.name = name.toStdString();
        options.load = load;
        std::string error;
        m_sender = create(options, &error);
        m_status = m_sender ? QStringLiteral("%1 source \"%2\"").arg(QLatin1String(transport), name) : QString::fromStdString(error);
        if (m_sender) m_thread = std::thread([this] { run(); });
    }
    ~AtcOutput() override
    {
        m_stop = true;
        if (m_thread.joinable()) m_thread.join();
    }
    QString status() const override { return m_status; }

private:
    void run()
    {
        QImage picture(640, 360, QImage::Format_ARGB32); // BGRA in memory
        QFont font;
        font.setFamilies({QStringLiteral("Menlo"), QStringLiteral("Consolas"), QStringLiteral("monospace")});
        font.setPixelSize(72);
        TcSequence sequence; // one frame after the other while the clock runs, whatever the jitter of its reading
        auto next = std::chrono::steady_clock::now();
        while (!m_stop) {
            const TcReading r = m_read();
            Timecode tc = Timecode::fromFrames(int64_t(std::floor(r.frames + 1e-6)), r.rate);
            if (r.running) tc = sequence.next(tc).value_or(tc);
            else sequence.reset();
            picture.fill(Qt::black);
            {
                QPainter p(&picture);
                p.setPen(Qt::white);
                p.setFont(font);
                p.drawText(picture.rect(), Qt::AlignCenter, QString::fromStdString(tc.toString()));
            }
            pxs::av::VideoFrame f;
            f.data = picture.constBits();
            f.width = picture.width();
            f.height = picture.height();
            f.stride = int(picture.bytesPerLine());
            f.format = pxs::av::PixelFormat::Bgra;
            f.fpsN = r.rate == TcRate::Fps2997Df ? 30000 : Timecode::nominalFps(r.rate);
            f.fpsD = r.rate == TcRate::Fps2997Df ? 1001 : 1;
            f.timecode = int64_t(std::llround(tc.toSeconds() * 1e7));
            m_sender->send(f);
            next += std::chrono::nanoseconds(int64_t(1e9 * f.fpsD / f.fpsN));
            const auto now = std::chrono::steady_clock::now();
            if (now - next > std::chrono::milliseconds(100)) next = now; // after a stall: no burst to catch up
            std::this_thread::sleep_until(next);
        }
    }

    std::function<TcReading()> m_read;
    std::unique_ptr<pxs::av::VideoSender> m_sender;
    QString m_status;
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};

TimecodeExtra extra(const char *transport, Create create, const pxs::av::LoadOptions &load)
{
    return {QStringLiteral("ATC · %1").arg(QLatin1String(transport)), [=](const QString &name, std::function<TcReading()> read) {
                return std::unique_ptr<TimecodeOutput>(new AtcOutput(create, transport, load, name, std::move(read)));
            }};
}

} // namespace

std::vector<TimecodeExtra> atcOutputs(const pxs::av::LoadOptions &load)
{
    return {extra("NDI", &pxs::av::ndi::createSender, load), extra("OMT", &pxs::av::omt::createSender, load)};
}

} // namespace pxs::devicemanager
