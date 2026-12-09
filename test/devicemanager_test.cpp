// The device manager on its own, driven as a person does: connections, several outputs, what removing and muting really do, and the
// controls of an OSCQuery server. Offscreen. No audio input is ever opened: a machine would ask for the microphone.
#include <pxs/devicemanager/Connections.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/OscQueryView.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/RailIcons.h>

#include <ColorPicker.h>
#include <QScrollBar>
#include <QTreeWidget>
#include <QWheelEvent>
#include <Fields.h>
#include <OscCodec.h>
#include <pxs/OscService.h>
#include <pxs/core/tree/oscquery.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QToolButton>
#include <QUdpSocket>
#include <cstdio>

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
static int countOf(const dev::Devices &devices, Kind kind)
{
    int n = 0;
    for (const auto *d : devices.all()) n += d->kind == kind;
    return n;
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

// Two devices made by + never share a port, and removing one leaves what another uses
static void oscPorts()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscPage page(context);
    page.show();
    page.add();
    const quint64 a = page.current();
    page.add();
    const quint64 b = page.current();
    CHECK(a && b && a != b);
    CHECK(outs(devices, a).size() == 1 && outs(devices, b).size() == 1);
    CHECK(outs(devices, a).front().endpoint != outs(devices, b).front().endpoint);

    // Shared on purpose, then one removed: the port stays for the other
    const quint64 shared = outs(devices, a).front().endpoint;
    Connections lines(context, b, Direction::Out);
    CHECK(lines.reconnect(outs(devices, b).front(), *devices.endpoint(shared)));
    CHECK(outs(devices, b).front().endpoint == shared);
    CHECK(portsOf(devices, Kind::Osc) == 1); // the port b left was b's alone: gone
    page.select(a);
    page.removeCurrent();
    CHECK(countOf(devices, Kind::Osc) == 1);
    CHECK(devices.endpoint(shared) != nullptr);
    CHECK(outs(devices, b).size() == 1 && everyPatchHasItsPort(devices));
    context.history.stack().undo();
    CHECK(countOf(devices, Kind::Osc) == 2 && outs(devices, a).size() == 1 && everyPatchHasItsPort(devices));
}

// Reconnecting moves this device only; the others are taken along when asked, and the port left empty goes
static void relink()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscPage page(context);
    page.add();
    const quint64 a = page.current();
    page.add();
    const quint64 b = page.current();
    const quint64 old = outs(devices, a).front().endpoint;
    Connections second(context, b, Direction::Out);
    second.reconnect(outs(devices, b).front(), *devices.endpoint(old));

    Connections first(context, a, Direction::Out);
    CHECK(!first.offering());
    CHECK(first.reconnect(outs(devices, a).front(), ports::osc(QStringLiteral("10.0.0.9"), 9100)));
    CHECK(outs(devices, b).front().endpoint == old); // not moved
    CHECK(first.offering());
    const int steps = context.history.stack().index();
    first.moveOthers();
    CHECK(!first.offering());
    CHECK(context.history.stack().index() == steps + 1);
    CHECK(outs(devices, b).front().endpoint == outs(devices, a).front().endpoint);
    CHECK(devices.endpoint(old) == nullptr && everyPatchHasItsPort(devices));

    // A MIDI device is in and out on one port: changing its output offers nothing about its own input
    MidiPage midi(context);
    midi.add();
    const quint64 m = midi.current();
    Connections midiOut(context, m, Direction::Out);
    CHECK(!outs(devices, m).empty() && midiOut.reconnect(outs(devices, m).front(), ports::virtualMidi(QStringLiteral("DeviceManagerTest Other"))));
    CHECK(!midiOut.offering());
}

// A note that is sounding when MIDI is muted is released first
static void heldNotes()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    std::vector<std::vector<uint8_t>> sent;
    context.router.sentMidi = [&](const QString &, const std::vector<uint8_t> &m) { sent.push_back(m); };
    const auto r = context.router.sendMidiTo(ports::virtualMidi(QStringLiteral("DeviceManagerTest Notes")), {{0x92, 60, 100}, {0x92, 61, 100}, {0x82, 61, 0}});
    if (!r.sent) return; // no MIDI system here (a CI container)
    context.router.setMuted(Kind::Midi, true);
    CHECK(sent.size() == 4 && sent.back() == (std::vector<uint8_t>{0x82, 60, 0}));
}

// One send, every output: two receivers get it over UDP; muted, nothing leaves
static void fanOut()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    QUdpSocket first, second;
    CHECK(first.bind(QHostAddress::LocalHost, 0) && second.bind(QHostAddress::LocalHost, 0));
    OscPage page(context);
    page.add();
    const quint64 id = page.current();
    Connections lines(context, id, Direction::Out);
    CHECK(lines.reconnect(outs(devices, id).front(), ports::osc(QStringLiteral("127.0.0.1"), first.localPort())));
    CHECK(ports::connect(devices, id, ports::osc(QStringLiteral("127.0.0.1"), second.localPort()), Direction::Out));
    CHECK(outs(devices, id).size() == 2);

    Router::Result result;
    pump([&] { result = context.router.sendOsc(id, QStringLiteral("/fan"), 0.5); return result.sent == 2; });
    CHECK(result.sent == 2 && result.problem.isEmpty());
    for (QUdpSocket *s : {&first, &second}) {
        pump([s] { return s->hasPendingDatagrams(); });
        CHECK(s->hasPendingDatagrams());
        std::vector<osc::Message> messages;
        CHECK(osc::decode(s->receiveDatagram().data(), messages) && !messages.empty() && messages.front().address == QStringLiteral("/fan"));
        while (s->hasPendingDatagrams()) s->receiveDatagram();
    }
    context.router.setMuted(Kind::Osc, true);
    CHECK(context.router.sendOsc(id, QStringLiteral("/fan"), 1).sent == 0);
    pump([&] { return first.hasPendingDatagrams(); }, 200);
    CHECK(!first.hasPendingDatagrams());
}

// A MIDI device with no connection left can be connected again, and removing it leaves no port behind
static void midiConnections()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    MidiPage page(context);
    page.add();
    const quint64 id = page.current();
    CHECK(id);
    Connections out(context, id, Direction::Out), in(context, id, Direction::In);
    for (Connections *c : {&out, &in}) {
        const Direction direction = c == &out ? Direction::Out : Direction::In;
        for (const Patch &p : outs(devices, id, direction)) CHECK(c->remove(p));
    }
    CHECK(devices.find(id)->patches.empty());
    CHECK(portsOf(devices, Kind::Midi) == 0);
    CHECK(in.add());
    CHECK(everyPatchHasItsPort(devices) && outs(devices, id, Direction::In).size() == 1);
    page.select(id);
    page.removeCurrent();
    CHECK(countOf(devices, Kind::Midi) == 0 && portsOf(devices, Kind::Midi) == 0);
}


// What a line asks of the application while the lines are made (CoreMIDI lets the events run when the ports are asked for): the lines made
// by the refresh that came inside must not be shown beside those of the one it came in
static void midiNestedRefresh()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    devices.setApplicationMidi(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    MidiPage page(context);
    page.resize(900, 600);
    page.show();
    page.add();
    const quint64 id = page.current();
    pump([] { return false; }, 300);
    struct Spin : QObject {
        QWidget *page;
        bool armed = false;
        bool eventFilter(QObject *, QEvent *e) override
        {
            if (!armed || e->type() != QEvent::ChildAdded || !qobject_cast<QComboBox *>(static_cast<QChildEvent *>(e)->child())) return false;
            armed = false;
            for (Connections *c : page->findChildren<Connections *>()) c->refresh();
            return false;
        }
    } spin;
    spin.page = &page;
    qApp->installEventFilter(&spin);
    for (const char *which : {"outputs", "inputs", "outputs"}) {
        auto *connections = page.findChild<Connections *>(which);
        spin.armed = true;
        connections->findChild<QPushButton *>("addConnection")->click();
        pump([] { return false; }, 400);
        CHECK(connections->findChildren<QWidget *>("connection").size() == int(outs(devices, id, std::string(which) == "outputs" ? Direction::Out : Direction::In).size()));
    }
    qApp->removeEventFilter(&spin);
}

// Muting stops what is sent, not only what the screen says; and a removed clock leaves nothing for the next one
static void oscQuery()
{
    pxs::core::tree::Tree tree;
    double level = 0.25;
    auto parameter = std::make_unique<pxs::core::tree::Parameter>("level", "Level", pxs::core::tree::Parameter::Type::Float);
    parameter->range(0, 1).bind([&] { return pxs::core::Value(level); }, [&](const pxs::core::Value &v) { level = v.number().value_or(0.0); });
    tree.add("/mix/level", std::move(parameter));
    double rgb[3] = {1, 0, 0};
    for (int k = 0; k < 3; ++k) {
        const std::string channel(1, "rgb"[k]);
        auto part = std::make_unique<pxs::core::tree::Parameter>(channel, channel, pxs::core::tree::Parameter::Type::Float);
        part->range(0, 1).extendedType("color.rgb." + channel).bind([&rgb, k] { return pxs::core::Value(rgb[k]); },
                                                                     [&rgb, k](const pxs::core::Value &v) { rgb[k] = v.number().value_or(0.0); });
        tree.add("/mix/color/" + channel, std::move(part));
    }
    pxs::OscService service(&tree, "Fake");
    CHECK(service.start(0, 0, false));

    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    QStringList wrote;
    context.remoteWrote = [&](const QString &, const QString &path, const QJsonArray &) { wrote << path; };
    OscQueryPage page(context);
    page.resize(900, 600);
    page.show();
    const quint64 id = page.addServer(QStringLiteral("127.0.0.1:%1").arg(service.httpPort()));
    CHECK(id);
    page.refresh();
    page.select(id);
    settle();
    auto *view = page.findChild<OscQueryView *>();
    CHECK(view);
    if (!view) return;
    pump([&] { return view->loaded(); });
    CHECK(view->loaded());
    // In the rows, without anything being selected
    pump([&] { return view->editorAt(QStringLiteral("/mix/level")) && view->editorAt(QStringLiteral("/mix/color")); });
    auto *row = view->editorAt(QStringLiteral("/mix/level"));
    auto *slider = row ? row->findChild<SliderField *>() : nullptr;
    CHECK(slider);
    if (!slider) return;
    slider->valueEdited(1.0);
    pump([&] { return level > 0.99; });
    CHECK(level > 0.99);
    CHECK(wrote.contains(QStringLiteral("/mix/level")));
    // A colour published one node per channel is one colour, in the row above them
    CHECK(!view->editorAt(QStringLiteral("/mix/color/g")));
    auto *above = view->editorAt(QStringLiteral("/mix/color"));
    auto *picker = above ? above->findChild<ColorPicker *>() : nullptr;
    CHECK(picker);
    if (picker) picker->colorEdited(QColor(0, 0, 255));
    pump([&] { return rgb[2] > 0.99 && rgb[0] < 0.01; });
    CHECK(rgb[2] > 0.99 && rgb[0] < 0.01 && wrote.contains(QStringLiteral("/mix/color/b")));
    // The wheel over a row's widget scrolls the tree and leaves the value alone
    {
        auto *tree_ = view->findChild<QTreeWidget *>();
        page.resize(900, 330);
        settle();
        QScrollBar *bar = tree_->verticalScrollBar();
        bar->setValue(0);
        const double value = slider->value();
        QWheelEvent wheel(QPointF(3, 3), slider->mapToGlobal(QPointF(3, 3)), QPoint(0, -40), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(slider, &wheel);
        CHECK(bar->maximum() > 0 && bar->value() > 0 && slider->value() == value);
    }
    // Muted: the view and its connection go
    context.router.setMuted(Kind::OscQuery, true);
    settle();
    CHECK(!page.findChild<OscQueryView *>());
}

// The rail: Alt-click mutes a kind and again unmutes it, and the page says so
static void manager()
{
    dev::Devices devices(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    Manager window(context);
    window.addPage({QStringLiteral("OSC"), QString(), railicons::osc, new OscPage(context), Kind::Osc, QStringLiteral("Nothing is sent."), {}, {}});
    window.resize(900, 600);
    window.show();
    settle();
    IconRail &rail = window.rail();
    const QPoint at(rail.width() / 2, 8 + 31);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), rail.mapToGlobal(QPointF(at)), Qt::LeftButton, Qt::LeftButton, Qt::AltModifier);
    QApplication::sendEvent(&rail, &press);
    CHECK(context.router.muted(Kind::Osc) && rail.off(0));
    auto *muted = window.findChild<QWidget *>(QStringLiteral("mutedPage"));
    CHECK(muted && muted->isVisible());
    QApplication::sendEvent(&rail, &press);
    CHECK(!context.router.muted(Kind::Osc) && !rail.off(0) && muted && !muted->isVisible());
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DeviceManagerTest"));
    oscPorts();
    relink();
    fanOut();
    midiConnections();
    midiNestedRefresh();
    heldNotes();
    oscQuery();
    manager();
    std::printf(failures ? "%d failure(s)\n" : "devicemanager: ok\n", failures);
    return failures ? 1 : 0;
}
