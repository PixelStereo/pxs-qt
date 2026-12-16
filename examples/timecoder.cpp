// A timecode generator: MIDI timecode (MTC) on a virtual port named "Timecoder Out", and the time, the transport, the rate and
// the start over OSC and OSCQuery. No LTC: that needs an audio output
#include <pxs/App.h>
#include <pxs/Bind.h>
#include <pxs/Theme.h>
#include <pxs/TimecodeOutputs.h>
#include <pxs/core/timecode/clock.h>

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

using pxs::core::timecode::TcClock;
using pxs::core::timecode::TcRate;
using pxs::core::timecode::Timecode;

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    pxs::apply(qt, pxs::graphite());
    pxs::App app("Timecoder");
    TcClock clock; // pxs-core's: read by the MIDI thread, driven from here

    QWidget window;
    window.setWindowTitle("Timecoder — pxs example");
    auto *column = new QVBoxLayout(&window);
    auto *time = new QLabel;
    time->setAlignment(Qt::AlignCenter);
    time->setStyleSheet(QStringLiteral("font-size: 48px; font-family: Menlo, Consolas, monospace;"));
    auto *rate = new QComboBox;
    rate->addItems({"24", "25", "29.97df", "30"}); // in the order of TcRate
    rate->setCurrentIndex(1);
    auto *start = new QLineEdit("01:00:00:00");
    auto *run = new QPushButton("Run");
    run->setCheckable(true);
    auto *rewind = new QPushButton("Rewind");
    auto *status = new QLabel;
    status->setObjectName("caption");
    for (QWidget *w : {static_cast<QWidget *>(time), static_cast<QWidget *>(rate), static_cast<QWidget *>(start),
                       static_cast<QWidget *>(run), static_cast<QWidget *>(rewind), static_cast<QWidget *>(status)})
        column->addWidget(w);

    const auto tcRate = [&] { return TcRate(rate->currentIndex()); };
    const auto from = [&] { return Timecode::parse(start->text().toStdString(), tcRate()).value_or(Timecode{0, 0, 0, 0, tcRate()}); };
    const auto locate = [&] { clock.generate(tcRate(), from(), run->isChecked()); };
    QObject::connect(run, &QPushButton::toggled, run, [&](bool on) { clock.generate(tcRate(), clock.shown().timecode(), on); });
    QObject::connect(rewind, &QPushButton::clicked, rewind, locate);
    QObject::connect(rate, &QComboBox::currentIndexChanged, rate, locate);
    QObject::connect(start, &QLineEdit::editingFinished, start, locate);
    locate();

    TimecodeRouter router({}, 48000); // no audio device: MTC only
    router.configure({{1, [&clock] { return clock.sent(); }, {}, {tcroute::midi(1)}}},
                     {{1, "Timecoder", MidiOutput::kVirtualPort}}, {});

    pxs::bindToggle(app.tree(), "/timecode/run", run);
    pxs::bindAction(app.tree(), "/timecode/rewind", rewind);
    pxs::bindChoice(app.tree(), "/timecode/rate", rate);
    pxs::bindText(app.tree(), "/timecode/start", start);
    auto &now = app.core().text("/timecode/time", "");
    app.serve();

    QTimer frame;
    QObject::connect(&frame, &QTimer::timeout, time, [&] {
        const std::string tc = clock.shown().timecode().toString();
        if (tc != now.value()) now = tc;
        time->setText(QString::fromStdString(tc));
        status->setText(QStringLiteral("%1 · OSC UDP %2").arg(router.midiStatus(1)).arg(app.oscPort()));
    });
    frame.start(15);
    window.show();
    return qt.exec();
}
