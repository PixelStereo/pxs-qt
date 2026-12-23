// The timecode and audio pages of the device manager (the manager itself is in devicemanager_test). Offscreen. No audio input is ever opened: a machine would ask for the microphone.
#include <pxs/devicemanager/StandardPages.h>
#include <pxs/devicemanager/Connections.h>
#include <pxs/devicemanager/MediaPages.h>
#include <pxs/devicemanager/PeakHold.h>

#include <QApplication>
#include <QTableView>
#include <QUdpSocket>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QPushButton>
#include <QSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <atomic>
#include <cstdio>
#include "TestLoop.h"

static int failures = 0;
#define CHECK(cond)                                                                                            \
    do {                                                                                                       \
        if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; }       \
    } while (0)

using namespace pxs::devicemanager;

static void pump(const std::function<bool()> &until, int ms = 8000)
{
    QElapsedTimer t;
    t.start();
    while (!until() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}
static void settle()
{
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}
static int portsOf(const dev::Devices &devices, Kind kind)
{
    int n = 0;
    for (const auto *e : devices.endpoints()) n += e->kind == kind;
    return n;
}
static bool everyPatchHasItsPort(const dev::Devices &devices)
{
    for (const auto *d : devices.all())
        for (const auto &p : d->patches)
            if (!devices.endpoint(p.endpoint)) return false;
    return true;
}
static std::vector<Patch> outs(const dev::Devices &devices, quint64 id, Direction direction = Direction::Out)
{
    std::vector<Patch> out;
    if (const auto *d = devices.find(id))
        for (const auto &p : d->patches)
            if (p.direction == direction) out.push_back(p);
    return out;
}

// Muting stops what is sent, not only what the screen says; and a removed clock leaves nothing for the next one
static void timecodes()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context context(devices, QStringLiteral("DmTest"));
    Timecodes clocks(context);
    TimecodePage page(context, clocks);
    page.show();
    page.add();
    const quint64 id = page.current();
    CHECK(id && clocks.online(id));
    auto settings = clocks.settings(id);
    settings.run = true;
    settings.start = QStringLiteral("10:00:00:00");
    context.history.edit(QStringLiteral("Edit"), [&] { clocks.setSettings(id, settings); });

    page.setOutput(id, ports::virtualMidi(QStringLiteral("DmTest Midi")), true);
    page.setOutput(id, ports::audio(QStringLiteral("No such output")), true, 2);
    CHECK(clocks.midiRoutes() == 1 && clocks.audioRoutes() == 1);
    // One line for each kind of timecode: the outputs it is sent to summed up on its button
    page.select(id);
    pump([] { return false; }, 120); // the lines follow what is connected on the page's beat
    settle(); // a page made again meanwhile (a port of the machine that comes or goes) leaves nothing to be found
    {
        auto *mtc = page.findChild<QPushButton *>(QStringLiteral("outputsMtc"));
        auto *ltc = page.findChild<QPushButton *>(QStringLiteral("outputsLtc"));
        CHECK(mtc && ltc);
        if (mtc && ltc) {
            CHECK(mtc->text().contains(QStringLiteral("DmTest Midi")) && ltc->text().contains(QStringLiteral("No such output")));
            // Opened, the outputs are switched on and off in place, and the popup stays while they are
            ltc->click();
            QPointer<QWidget> popup;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (w->objectName() == QStringLiteral("outputsPopup") && w->isVisible()) popup = w;
            CHECK(popup);
            if (popup) {
                QCheckBox *box = nullptr;
                for (QCheckBox *b : popup->findChildren<QCheckBox *>(QStringLiteral("outputBox")))
                    if (b->text().contains(QStringLiteral("No such output"))) box = b;
                CHECK(box && box->isChecked());
                if (!box) return;
                box->setChecked(false);
                // The line follows on the page's beat: waited for, as long as a loaded machine takes
                const auto off = [&] { return clocks.audioRoutes() == 0 && ltc->text().startsWith(QStringLiteral("Off")); };
                pump(off, 2000);
                CHECK(off() && popup->isVisible());
                box->setChecked(true);
                pump([&] { return clocks.audioRoutes() == 1; }, 2000);
                CHECK(clocks.audioRoutes() == 1 && popup->isVisible());
                // Its channel, changed then put back while the popup is open
                const auto names = popup->findChildren<QCheckBox *>(QStringLiteral("outputBox"));
                auto *channel = popup->findChildren<QSpinBox *>(QStringLiteral("outputChannel")).value(names.indexOf(box));
                CHECK(channel);
                for (const int to : {5, 2, 1, 2}) {
                    if (!channel) break;
                    channel->setValue(to);
                    emit channel->editingFinished();
                    int sent = 0;
                    for (const Patch &p : devices.find(id)->patches)
                        if (devices.endpoint(p.endpoint)->kind == Kind::Audio) sent = p.channel;
                    CHECK(sent == to);
                }
                // A port that comes while it is open waits for it to be closed
                const quint64 plugged = devices.addEndpoint(ports::virtualMidi(QStringLiteral("Plugged in")));
                page.refresh();
                settle();
                CHECK(popup && popup->isVisible());
                if (popup) popup->close();
                settle();
                page.refresh();
                settle();
                const auto offered = [&](const QString &name) {
                    const auto *source = page.findChild<QComboBox *>(QStringLiteral("source"));
                    return source && source->findText(name, Qt::MatchContains) >= 0;
                };
                CHECK(offered(QStringLiteral("Plugged in")));
                // And for what is being typed to be entered
                page.activateWindow();
                auto *start = page.findChild<QLineEdit *>(QStringLiteral("start"));
                CHECK(start);
                if (!start) return;
                pump([&] { return page.isActiveWindow(); }, 2000);
                start->setFocus();
                CHECK(start->hasFocus());
                start->selectAll();
                start->insert(QStringLiteral("10:00:0"));
                devices.removeEndpoint(plugged);
                page.refresh();
                settle();
                start = page.findChild<QLineEdit *>(QStringLiteral("start"));
                CHECK(start && start->text() == QStringLiteral("10:00:0"));
                if (!start) return;
                start->insert(QStringLiteral("0:00"));
                emit start->editingFinished();
                page.refresh();
                settle();
                CHECK(!offered(QStringLiteral("Plugged in")));
                CHECK(clocks.settings(id).start == QStringLiteral("10:00:00:00"));
            }
        }
    }
    context.router.setMuted(Kind::Midi, true);
    CHECK(clocks.midiRoutes() == 0 && clocks.audioRoutes() == 1);
    context.router.setMuted(Kind::Audio, true);
    CHECK(clocks.audioRoutes() == 0);
    context.router.setMuted(Kind::Midi, false);
    context.router.setMuted(Kind::Audio, false);
    CHECK(clocks.midiRoutes() == 1);
    context.router.setMuted(Kind::Timecode, true);
    CHECK(!clocks.online(id) && clocks.midiRoutes() == 0 && clocks.audioRoutes() == 0);
    context.router.setMuted(Kind::Timecode, false);

    // An input that is not there is not replaced by the default one
    page.setSource(id, ports::audio(QStringLiteral("No such input")));
    CHECK(!clocks.online(id));
    CHECK(clocks.listening(id).contains(QStringLiteral("not there")));
    page.setSource(id, std::nullopt);
    CHECK(clocks.online(id));
    CHECK(portsOf(devices, Kind::Audio) == 1); // trying an input leaves no row behind on the Audio page
    CHECK(everyPatchHasItsPort(devices));

    // Removed: undone, it comes back with its settings and ports; removed for good, nothing is kept, even through a save
    page.select(id);
    page.removeCurrent();
    CHECK(portsOf(devices, Kind::Midi) == 0 && portsOf(devices, Kind::Audio) == 0); // the audio port made for the clock goes with it
    CHECK(everyPatchHasItsPort(devices));
    CHECK(clocks.toJson().isEmpty());
    context.history.stack().undo();
    CHECK(clocks.settings(id).start == QStringLiteral("10:00:00:00") && outs(devices, id).size() == 2);
    context.history.stack().redo();
    page.add();
    const quint64 again = page.current();
    CHECK(clocks.settings(again).start == QStringLiteral("01:00:00:00") && !clocks.settings(again).run);

    // What is saved is found again by a new one, loaded before the devices
    auto kept = clocks.settings(again);
    kept.start = QStringLiteral("02:00:00:00");
    clocks.setSettings(again, kept);
    dev::Devices other(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context loadedContext(other, QStringLiteral("DmTest"));
    Timecodes loaded(loadedContext);
    loaded.fromJson(clocks.toJson());
    CHECK(other.fromJson(devices.toJson()));
    CHECK(loaded.settings(again).start == QStringLiteral("02:00:00:00") && loaded.text(again) == QStringLiteral("02:00:00:00"));
    loaded.fromJson({}); // another project, which says nothing of this clock
    CHECK(loaded.settings(again).start == QStringLiteral("01:00:00:00"));
}

// The audio page: what each device is, and another one chosen keeps what is connected
static void audio()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    devices.setAudioLister([](bool inputs) {
        return inputs ? QStringList{QStringLiteral("Mic"), QStringLiteral("Both")} : QStringList{QStringLiteral("Both"), QStringLiteral("Spk"), QStringLiteral("Spk 2")};
    });
    Context context(devices, QStringLiteral("DmTest"));
    Timecodes clocks(context);
    AudioPage page(context);
    page.show();
    const quint64 port = devices.addEndpoint(ports::audio(QStringLiteral("Spk")));
    page.refresh();
    page.select(port);
    settle();
    auto *combo = page.findChild<QComboBox *>(QStringLiteral("audioDevice"));
    CHECK(combo);
    if (!combo) return;
    QStringList labels;
    for (int i = 0; i < combo->count(); ++i) labels << combo->itemText(i);
    CHECK(labels.contains(QStringLiteral("Mic (in)")) && labels.contains(QStringLiteral("Spk (out)")) && labels.contains(QStringLiteral("Both (in/out)")));

    const quint64 clock = devices.add(Kind::Timecode);
    CHECK(ports::connect(devices, clock, *devices.endpoint(port), Direction::Out));
    settle(); // who uses it is shown: what was chosen from is built again
    combo = page.findChild<QComboBox *>(QStringLiteral("audioDevice"));
    CHECK(combo);
    if (!combo) return;
    combo->setCurrentIndex(combo->findData(QStringLiteral("Spk 2")));
    combo->activated(combo->currentIndex());
    settle();
    CHECK(outs(devices, clock).size() == 1);
    CHECK(everyPatchHasItsPort(devices));
    const auto *now = devices.endpoint(outs(devices, clock).front().endpoint);
    CHECK(now && qs(now->audioDevice) == QStringLiteral("Spk 2") && qs(now->name) == QStringLiteral("Spk 2"));
    CHECK(portsOf(devices, Kind::Audio) == 1);

    // In use: it says by whom and is not removed from under them; its device pulled out, it is named as not here
    const quint64 used = outs(devices, clock).front().endpoint;
    page.select(used);
    settle();
    CHECK(page.findChild<QWidget *>(QStringLiteral("usedBy")));
    page.removeCurrent();
    CHECK(devices.endpoint(used) && outs(devices, clock).size() == 1);
    devices.setAudioLister([](bool inputs) { return inputs ? QStringList{QStringLiteral("Mic")} : QStringList(); });
    CHECK(ports::missing(devices, *devices.endpoint(used)));
    CHECK(ports::describe(devices, *devices.endpoint(used)) == QStringLiteral("Spk 2 (not here)"));
}

// A clock that reads Art-Net's timecode, on the port and the card of a DMX output
static void artNetTimecode()
{
    namespace tc = pxs::core::timecode;
    QUdpSocket probe;
    CHECK(probe.bind(QHostAddress::LocalHost, 0));
    auto output = pxs::dmx::Output::defaults(pxs::dmx::Protocol::ArtNet);
    output.id = 1;
    output.name = QStringLiteral("Console");
    output.port = probe.localPort();
    output.delivery = pxs::dmx::Delivery::Unicast;
    output.interfaceAddress = QStringLiteral("127.0.0.1");
    output.destinations = {QStringLiteral("127.0.0.1")};
    probe.close();
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context context(devices, QStringLiteral("DmTest"));
    Timecodes clocks(context);
    TimecodePage page(context, clocks);
    QStringList heard;
    clocks.heard = [&](const QString &protocol, const QString &from, const tc::Timecode &t) {
        heard << protocol + QLatin1Char(' ') + from + QLatin1Char(' ') + QString::fromStdString(t.toString());
    };
    page.show();
    page.add();
    const quint64 id = page.current();
    devices.setDmxOutputs({output});
    settle();
    auto *source = page.findChild<QComboBox *>(QStringLiteral("source"));
    CHECK(source && source->findText(QStringLiteral("Art-Net · Console")) > 0);
    if (!source) return;
    source->setCurrentIndex(source->findText(QStringLiteral("Art-Net · Console")));
    emit source->activated(source->currentIndex());
    settle();
    CHECK(clocks.online(id) && clocks.listening(id) == QStringLiteral("Console") && clocks.text(id) == QStringLiteral("--:--:--:--"));

    QUdpSocket console;
    const auto packet = tc::artnet::encode({{10, 20, 30, 12, tc::TcRate::Fps25}, 0});
    const QByteArray bytes(reinterpret_cast<const char *>(packet.data()), qsizetype(packet.size()));
    CHECK(console.writeDatagram(bytes, QHostAddress::LocalHost, quint16(output.port)) == bytes.size());
    pump([&] { return !heard.isEmpty(); });
    CHECK(heard == QStringList{QStringLiteral("Art-Net Console 10:20:30:12")} && clocks.text(id).startsWith(QStringLiteral("10:20:30:")));

    // sACN carries none; an output that goes leaves the clock without a source, never made here instead
    auto sacn = output;
    sacn.protocol = pxs::dmx::Protocol::Sacn;
    devices.setDmxOutputs({sacn});
    CHECK(!clocks.online(id) && clocks.listening(id).contains(QStringLiteral("sACN")));
    auto settings = clocks.settings(id);
    settings.run = true;
    clocks.setSettings(id, settings);
    devices.setDmxOutputs({});
    settle();
    CHECK(!clocks.online(id) && !clocks.text(id).startsWith(QStringLiteral("01:")));
    source = page.findChild<QComboBox *>(QStringLiteral("source"));
    CHECK(source && source->currentText() == clocks.listening(id));
    devices.setDmxOutputs({output}); // back: read again
    CHECK(clocks.online(id));
    page.setSource(id, std::nullopt);
    CHECK(clocks.online(id) && clocks.text(id).startsWith(QStringLiteral("01:00:0")));
}

// The standard pages: badges that follow the devices, and what is saved comes back in another manager
static void standardPages()
{
    QJsonObject kept;
    for (int run = 0; run < 2; ++run) {
        pxs::dmx::Sender sender;
        dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
        Context context(devices, QStringLiteral("DmTest"));
        Timecodes clocks(context);
        Manager manager(context);
        const Manager::Page dmx = pages::dmx(context, sender), osc = pages::osc(context);
        auto &dmxPage = *static_cast<DmxPage *>(dmx.widget);
        for (const Manager::Page &page : {osc, pages::oscQuery(context), pages::midi(context), dmx, pages::fixtures(context),
                                          pages::timecode(context, clocks), pages::audio(context), pages::ports(context),
                                          pages::log(context, dmxPage, clocks)})
            manager.addPage(page);
        CHECK(manager.pageCount() == 9 && osc.count() == 0);
        if (run == 0) {
            devices.add(Kind::Osc);
            devices.add(Kind::Timecode);
            kept = save(context, dmxPage, clocks);
        } else {
            load(kept, context, dmxPage, clocks);
        }
        CHECK(osc.count() == 1 && pages::count(context, Kind::Timecode)() == 1);
        CHECK(save(context, dmxPage, clocks)["devices"] == kept["devices"]);
        // The log: a line for each value a device receives, and none for what is filtered out
        auto *log = static_cast<LogPage *>(manager.page(8));
        auto *view = log->findChild<QTableView *>();
        const auto *first = devices.all().front();
        const quint64 heard = first->id;
        const QString name = QString::fromStdString(first->name);
        log->log().clear();
        for (int i = 0; i < 2; ++i) emit devices.received(heard, QStringLiteral("/heard"), 0.5); // never merged
        log->refresh();
        CHECK(view && view->model()->rowCount() == 2);
        CHECK(view->model()->index(1, 2).data().toString() == name + QStringLiteral(" · /heard = 0.5"));
        for (int c = 0; c < EventLog::ChannelCount; ++c) log->log().setSourceWanted(c, name, false);
        emit devices.received(heard, QStringLiteral("/heard"), 0.7);
        log->refresh();
        CHECK(view->model()->rowCount() == 2);
        for (int c = 0; c < EventLog::ChannelCount; ++c) log->log().setSourceWanted(c, name, true);
    }
}

// A sound card unplugged then plugged in again: the router hears it through the Qt device, lets it go and opens another
static void soundCardReplugged()
{
    struct Plug { std::atomic<bool> in{true}; std::atomic<int> opened{0}; } plug;
    struct Card : ::TimecodeRouter::AudioDevice {
        explicit Card(Plug &p) : plug(p) {}
        bool openPlayback(const QString &, Playback, QString *error) override
        {
            if (!plug.in) *error = QStringLiteral("no card");
            else ++plug.opened;
            return plug.in;
        }
        QString name() const override { return QStringLiteral("card"); }
        int channels() const override { return 2; }
        bool connected() override { return plug.in; }
        Plug &plug;
    };
    ::TimecodeRouter router([&plug] { return std::make_unique<Card>(plug); }, 48000);
    ::TimecodeRouter::Stream stream;
    stream.output = 1;
    stream.read = [] { return pxs::core::timecode::TcReading{}; };
    stream.routes = {tcroute::audio(2)};
    router.configure({stream}, {}, {AudioChannelOutput{2, QStringLiteral("Ltc"), QStringLiteral("card"), 0}});
    pump([&] { return plug.opened == 1; });
    CHECK(plug.opened == 1);
    plug.in = false;
    pump([&] { return router.audioStatus(2) == QStringLiteral("no card"); });
    CHECK(router.audioStatus(2) == QStringLiteral("no card"));
    plug.in = true;
    pump([&] { return plug.opened == 2; });
    CHECK(plug.opened == 2);
}

// The mark of a clip goes a second after the last one, and the peak with it
static void peakHeld()
{
    PeakHold peak;
    peak.hear(0.5, 0);
    peak.hear(1.0, 100);
    CHECK(peak.clipped && peak.top == 1.0);
    peak.hear(0.2, 900);
    CHECK(peak.clipped && peak.top == 1.0);
    for (int ms = 1000; ms <= 1200; ms += 10) peak.hear(0.2, ms); // a block every 10 ms, as a sound card gives them
    CHECK(!peak.clipped && peak.top == 0.2);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DmTest"));
    peakHeld();
    timecodes();
    artNetTimecode();
    soundCardReplugged();
    audio();
    standardPages();
    std::printf(failures ? "%d failure(s)\n" : "devicemanager: ok\n", failures);
    return failures ? 1 : 0;
}
