// A timecode generator: MIDI timecode (MTC) on a virtual port named "Timecoder Out", LTC (audio) on the output chosen, if any,
// and the time, the transport, the rate and the start over OSC and OSCQuery
#include <pxs/App.h>
#include <pxs/Bind.h>
#include <pxs/LtcOutput.h>
#include <pxs/Theme.h>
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
    time->setStyleSheet(pxs::resolve("font-size:@display; font-family:Menlo,Consolas,monospace;", pxs::current()));
    auto *rate = new QComboBox;
    rate->addItems({"24", "25", "29.97df", "30"}); // in the order of TcRate
    rate->setCurrentIndex(1);
    auto *start = new QLineEdit("01:00:00:00");
    auto *run = new QPushButton("Run");
    run->setCheckable(true);
    auto *rewind = new QPushButton("Rewind");
    auto *ltc = new QComboBox; // none at first: LTC is loud on speakers
    ltc->addItem("No LTC", QString());
    ltc->addItem("LTC: system output", QStringLiteral("@default"));
    for (const auto &d : pxs::core::audio::devices(pxs::core::audio::Direction::Output))
        if (!d.isDefault) ltc->addItem("LTC: " + QString::fromStdString(d.name), QString::fromStdString(d.name));
    auto *status = new QLabel;
    status->setObjectName("caption");
    for (QWidget *w : {static_cast<QWidget *>(time), static_cast<QWidget *>(rate), static_cast<QWidget *>(start),
                       static_cast<QWidget *>(ltc), static_cast<QWidget *>(run), static_cast<QWidget *>(rewind), static_cast<QWidget *>(status)})
        column->addWidget(w);

    const auto tcRate = [&] { return TcRate(rate->currentIndex()); };
    const auto from = [&] { return Timecode::parse(start->text().toStdString(), tcRate()).value_or(Timecode{0, 0, 0, 0, tcRate()}); };
    const auto locate = [&] { clock.generate(tcRate(), from(), run->isChecked()); };
    QObject::connect(run, &QPushButton::toggled, run, [&](bool on) { clock.generate(tcRate(), clock.shown().timecode(), on); });
    QObject::connect(rewind, &QPushButton::clicked, rewind, locate);
    QObject::connect(rate, &QComboBox::currentIndexChanged, rate, locate);
    QObject::connect(start, &QLineEdit::editingFinished, start, locate);
    locate();

    TimecodeRouter router(pxs::LtcOutput::make, pxs::LtcOutput::kRate);
    const auto patch = [&] { // MTC always, LTC on the first channel of the output chosen
        const QString device = ltc->currentData().toString();
        QStringList routes{tcroute::midi(1)};
        std::vector<AudioChannelOutput> audio;
        if (!device.isEmpty()) { routes << tcroute::audio(1); audio.push_back({1, "LTC", device, 0}); }
        router.configure({{1, [&clock] { return clock.sent(); }, {}, routes}}, {{1, "Timecoder", MidiOutput::kVirtualPort}}, audio);
    };
    QObject::connect(ltc, &QComboBox::currentIndexChanged, ltc, patch);
    patch();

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
        QStringList lines{router.midiStatus(1), router.audioStatus(1), QStringLiteral("OSC UDP %1").arg(app.oscPort())};
        lines.removeAll(QString());
        status->setText(lines.join(QStringLiteral(" · ")));
    });
    frame.start(15);
    window.show();
    return qt.exec();
}
