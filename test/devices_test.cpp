// Devices and endpoints: an OSC device sends its addresses on its OSC endpoint (as their type says, again only when changed), an open one
// any address; a DMX fixture is written in the universes of its DMX outputs on 8 and 16 bits, and follows its patch; the outputs are the
// DMX endpoints under their own ids; what was made is read back with its ids; the panel lists the inputs, the outputs and the devices
#include <pxs/Devices.h>
#include <pxs/DeviceTargetMenu.h>
#include <pxs/DeviceManagerWindow.h>
#include <pxs/core/net/discovery.h>
#include <pxs/core/net/server.h>
#include <pxs/Midi.h>

#include "DmxBytes.h"
#include "OscHeard.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QUdpSocket>
#include <QUndoStack>
#include <QtTest/QTest>

#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include "TestLoop.h"

using namespace pxs;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

using namespace pxs::devices;

static void pump(const std::function<bool()> &until, int ms = 5000)
{
    QElapsedTimer t;
    t.start();
    while (!until() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

// The messages a socket received, decoded
static std::vector<Heard> received(QUdpSocket &socket, size_t count)
{
    std::vector<Heard> out;
    pump([&] {
        while (socket.hasPendingDatagrams()) {
            QByteArray packet(qsizetype(socket.pendingDatagramSize()), '\0');
            socket.readDatagram(packet.data(), packet.size());
            decodeHeard(packet, out);
        }
        return out.size() >= count;
    });
    return out;
}

// An OSC endpoint given as an IPv6 address: "Connected" means its messages arrive
static void oscOverIpv6()
{
    QUdpSocket receiver;
    if (!receiver.bind(QHostAddress::LocalHostIPv6, 0)) return; // a machine without IPv6
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.host = "::1";
    out.port = receiver.localPort();
    const quint64 endpoint = devices.addEndpoint(out);
    CHECK(devices.endpointOnline(endpoint));
    CHECK(devices.sendTo(endpoint, "/six", 'f', 6.0));
    const auto got = received(receiver, 1);
    CHECK(got.size() == 1 && got[0].address == "/six");
}

// An OSC input hears IPv4 and IPv6 on its port, and not what these devices send themselves. What hears it may close the port
static void oscInput()
{
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    quint16 port = 0;
    {
        QUdpSocket probe;
        if (!probe.bind(QHostAddress::AnyIPv4, 0)) return;
        port = probe.localPort();
    }
    pxs::core::device::Endpoint in = *pxs::core::device::defaultEndpoint(Kind::Osc);
    in.host = "127.0.0.1";
    in.port = port;
    const quint64 endpoint = devices.addEndpoint(in);
    Device desk;
    desk.kind = Kind::Osc;
    desk.name = "Desk";
    desk.patches = {pxs::core::device::Patch{endpoint, Direction::In}};
    const quint64 id = devices.add(desk);
    CHECK(id && devices.endpointOnline(endpoint, Direction::In));

    std::vector<double> heard;
    QObject::connect(&devices, &Devices::received, &devices, [&](quint64 device, const QString &path, double value) {
        if (device == id && path == "/in") heard.push_back(value);
        if (value == 9) devices.remove(id);
    });
    const auto packet = [](double value) {
        const auto data = pxs::core::osc::encode(pxs::core::device::oscMessage("/in", 'f', value));
        return QByteArray(reinterpret_cast<const char *>(data.data()), qsizetype(data.size()));
    };
    QUdpSocket v4, v6;
    CHECK(v4.bind(QHostAddress::LocalHost, 0));
    const bool ipv6 = v6.bind(QHostAddress::LocalHostIPv6, 0);
    CHECK(devices.sendTo(endpoint, "/in", 'f', 1)); // our own: not heard
    CHECK(v4.writeDatagram(packet(4), QHostAddress::LocalHost, port) > 0);
    pump([&] { return !heard.empty(); });
    if (ipv6) CHECK(v6.writeDatagram(packet(6), QHostAddress::LocalHostIPv6, port) > 0);
    pump([&] { return heard.size() >= (ipv6 ? 2U : 1U); });
    CHECK(heard == (ipv6 ? std::vector<double>{4, 6} : std::vector<double>{4}));
    v4.writeDatagram(packet(9), QHostAddress::LocalHost, port);
    v4.writeDatagram(packet(10), QHostAddress::LocalHost, port);
    pump([&] { return !devices.find(id); });
    pump([] { return false; }, 100);
    CHECK(heard.back() == 9 && !devices.endpointOnline(endpoint, Direction::In));
}

// A DMX output as the application makes it: its id is the endpoint's
static pxs::dmx::Output dmxOutput(quint64 id, const QString &name)
{
    pxs::dmx::Output o;
    o.id = id;
    o.name = name.toStdString();
    return o;
}

static void parameterMenu()
{
    Devices devices(pxs::testing::testLoop());
    devices.setDmxOutputs({dmxOutput(1, QStringLiteral("Art-Net"))});
    Device device;
    device.kind = Kind::Dmx;
    device.name = "Fixture";
    Address branch, leaf;
    branch.path = "/color";
    leaf.path = "/color/red";
    leaf.channel = 2;
    device.addresses = {branch, leaf};
    device.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(1), Direction::Out, 1, 10, 1}};
    const quint64 id = devices.add(device);
    QMenu menu;
    quint64 selected = 0;
    QString path;
    addDeviceTargets(&menu, devices, &menu, [&](quint64 deviceId, const ParamInfo &p) {
        selected = deviceId;
        path = QString::fromStdString(p.path);
    }, id, "/color/red");

    CHECK(menu.actions().size() == 1);
    if (menu.actions().size() != 1 || !menu.actions().front()->menu()) return;
    const auto branches = menu.actions().front()->menu()->actions();
    CHECK(branches.size() == 1 && branches.front()->text() == "color");
    if (branches.size() != 1 || !branches.front()->menu()) return;
    const auto actions = branches.front()->menu()->actions();
    CHECK(actions.size() == 2);
    if (actions.size() != 2) return;
    CHECK(actions.front()->text() == "/color" && !actions.front()->isChecked());
    CHECK(actions.back()->text() == "red" && actions.back()->isChecked());
    actions.back()->trigger();
    CHECK(selected == id && path == "/color/red");
}

// An address is declared where it is chosen: the menu of a device made by hand ends with "New address…" (OSC) or "New message…" (MIDI),
// and the device takes it (a path twice, or one that does not hold, is refused with its reason)
static void declareAddress()
{
    Devices devices(pxs::testing::testLoop());
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.host = "127.0.0.1";
    out.port = 9001;
    const quint64 endpoint = devices.addEndpoint(out);
    Device osc;
    osc.kind = Kind::Osc;
    osc.name = "Console";
    osc.patches = {pxs::core::device::Patch{endpoint, Direction::Out, 1, 1, 1}};
    const quint64 oscId = devices.add(osc);
    Device midi = *pxs::core::device::defaultDevice(Kind::Midi);
    midi.name = "Keys";
    const quint64 midiId = devices.add(midi);

    Address fader;
    fader.path = "/fader";
    fader.max = 10;
    QString why;
    CHECK(devices.addAddress(oscId, fader, &why) && why.isEmpty());
    CHECK(devices.find(oscId)->addresses.size() == 1);
    CHECK(!devices.addAddress(oscId, fader, &why) && !why.isEmpty()); // a path twice
    Address noSlash;
    noSlash.path = "fader2";
    CHECK(!devices.addAddress(oscId, noSlash, &why) && !why.isEmpty()); // the path starts with '/'
    CHECK(devices.find(oscId)->addresses.size() == 1);
    const auto params = devices.params(oscId);
    CHECK(params.size() == 1 && params.front().path == "/fader" && params.front().hi == 10);

    Address cc;
    cc.path = "/ch2/cc7";
    cc.midiChannel = 2;
    cc.number = 7;
    CHECK(devices.addAddress(midiId, cc));
    Address tooHigh = cc;
    tooHigh.path = "/ch2/cc200";
    tooHigh.number = 200;
    CHECK(!devices.addAddress(midiId, tooHigh, &why) && !why.isEmpty());
    CHECK(!devices.addAddress(999999, fader)); // none
    const quint64 timecode = devices.add(*pxs::core::device::defaultDevice(Kind::Timecode));
    CHECK(!devices.addAddress(timecode, fader)); // no addresses are kept for it

    // The menu offers the entry only when the host can declare, and only on an OSC or a MIDI device
    QMenu plain;
    addDeviceTargets(&plain, devices, &plain, [](quint64, const ParamInfo &) {});
    for (const QAction *device : plain.actions())
        if (device->menu())
            for (const QAction *entry : device->menu()->actions()) CHECK(entry->objectName() != "newAddress");

    QMenu menu;
    int declared = 0;
    addDeviceTargets(&menu, devices, &menu, [](quint64, const ParamInfo &) {}, 0, {},
                     [&](quint64 id, const Address &a) { ++declared; return devices.addAddress(id, a); });
    int entries = 0;
    QStringList titles;
    for (const QAction *device : menu.actions()) {
        if (!device->menu()) continue;
        for (const QAction *entry : device->menu()->actions())
            if (entry->objectName() == "newAddress") {
                ++entries;
                titles << entry->text();
            }
    }
    CHECK(entries == 2); // the OSC device and the MIDI one; the timecode has none
    CHECK(titles.contains("New address…") && titles.contains("New message…"));
    CHECK(declared == 0); // asking opens a dialog: nothing is declared by listing

    // The usual callback: one undo step, back to the device as it was and forward again
    QUndoStack undo;
    const auto declare = declareOnDevices(&devices, &undo);
    Address mute;
    mute.path = "/mute";
    mute.type = 'T';
    CHECK(declare(oscId, mute) && devices.find(oscId)->addresses.size() == 2 && undo.count() == 1);
    undo.undo();
    CHECK(devices.find(oscId)->addresses.size() == 1);
    undo.redo();
    CHECK(devices.find(oscId)->addresses.size() == 2);
    CHECK(!declare(oscId, mute) && undo.count() == 1); // refused: no step
}

static void oscDevices()
{
    QUdpSocket receiver;
    CHECK(receiver.bind(QHostAddress::LocalHost, 0));
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.host = "127.0.0.1";
    out.port = receiver.localPort();
    const quint64 endpoint = devices.addEndpoint(out);
    CHECK(endpoint != 0 && devices.endpointOnline(endpoint));
    CHECK(devices.addEndpoint(out) == endpoint); // the same point of the transport: the same endpoint

    Device d;
    d.kind = Kind::Osc;
    d.name = "Mixer";
    Address fader;
    fader.path = "/fader";
    Address mute;
    mute.path = "/mute";
    mute.type = 'T';
    Address scene;
    scene.path = "/scene";
    scene.type = 'i';
    scene.max = 10;
    d.addresses = {fader, mute, scene};
    d.patches = {pxs::core::device::Patch{endpoint, Direction::Out, 1, 1, 1}};
    const quint64 id = devices.add(d);
    CHECK(id != 0 && devices.online(id));
    CHECK(devices.nameOf(0) == QStringLiteral("Test") && devices.nameOf(id) == QStringLiteral("Mixer"));
    CHECK(devices.params(id).size() == 3);

    CHECK(devices.send(id, "/fader", 0.5));
    CHECK(devices.send(id, "/fader", 0.5)); // the same: not sent again
    CHECK(devices.send(id, "/mute", 1));
    CHECK(devices.send(id, "/scene", 3.4));
    CHECK(!devices.send(id, "/nothing", 1));
    const auto got = received(receiver, 3);
    CHECK(got.size() == 3);
    if (got.size() == 3) {
        CHECK(got[0].address == "/fader" && got[0].types == "f" && std::abs(got[0].args[0].toDouble() - 0.5) < 1e-6);
        CHECK(got[1].address == "/mute" && got[1].types == "T");
        CHECK(got[2].address == "/scene" && got[2].types == "i" && got[2].args[0].toInt() == 3);
    }
    CHECK(devices.sent() == 3);
    double v = 0;
    CHECK(devices.value(id, "/fader", &v) && v == 0.5);

    // An endpoint with no device patched: the device is not online; an open endpoint sends any path
    Device lonely = d;
    lonely.name = "Lonely";
    lonely.patches.clear();
    const quint64 offline = devices.add(lonely);
    CHECK(!devices.online(offline) && devices.status(offline) == QStringLiteral("Not patched on an output"));
    CHECK(devices.sendTo(endpoint, "/face/smile", 'f', 0.25) && devices.sendTo(endpoint, "/face/smile", 'f', 0.25));
    CHECK(devices.sendTo(endpoint, "/hands/count", 'i', 2));
    const auto stream = received(receiver, 3);
    CHECK(stream.size() == 3 && stream[2].types == "i");
    CHECK(!devices.sendTo(12345, "/x", 'f', 1));
}

static void dmxDevices()
{
    Devices devices(pxs::testing::testLoop());
    devices.setDmxOutputs({dmxOutput(7, QStringLiteral("Art-Net"))});
    int told = 0;
    QObject::connect(&devices, &Devices::dmxChanged, [&] { ++told; });
    Device spot;
    spot.kind = Kind::Dmx;
    spot.name = "Spot";
    Address dimmer;
    dimmer.path = "/dimmer";
    Address pan;
    pan.path = "/pan";
    pan.channel = 2;
    pan.fine = true;
    spot.addresses = {dimmer, pan};
    spot.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(7), Direction::Out, 2, 101, 1}};
    const quint64 id = devices.add(spot);
    CHECK(devices.online(id));
    CHECK(devices.status(id) == QStringLiteral("Universe 2, channels 101–103"));
    CHECK(devices.dmxLevel(id, "/dimmer") == 0); // its universe is sent at zero until it has a value
    CHECK(devices.send(id, "/dimmer", 255) && devices.send(id, "/pan", 32768));
    CHECK(devices.dmxLevel(id, "/dimmer") == 255 && devices.dmxLevel(id, "/pan") == 32768);
    const auto universes = devices.dmxUniverses();
    CHECK(universes.count({7, 2}) && universes.at({7, 2}).size() == 512);
    if (universes.count({7, 2})) {
        const auto &u = universes.at({7, 2});
        CHECK(quint8(u[100]) == 255 && quint8(u[101]) == 128 && quint8(u[102]) == 0 && quint8(u[99]) == 0);
    }
    QCoreApplication::processEvents(); // what was sent is said on the next turn
    CHECK(told >= 2);
    CHECK(devices.send(id, "/dimmer", 1) && devices.dmxLevel(id, "/dimmer") == 1);

    // The values sent in one turn of the event loop are one signal, and are read before it goes
    QCoreApplication::processEvents();
    told = 0;
    CHECK(devices.send(id, "/dimmer", 10) && devices.send(id, "/pan", 100) && devices.send(id, "/dimmer", 11));
    CHECK(told == 0 && devices.dmxLevel(id, "/dimmer") == 11 && devices.dmxLevel(id, "/pan") == 100);
    QCoreApplication::processEvents();
    CHECK(told == 1);
    CHECK(devices.send(id, "/dimmer", 1) && devices.send(id, "/pan", 32768));

    {
        const auto original = devices.state();
        Device shorter = *devices.find(id);
        shorter.addresses.pop_back();
        told = 0;
        CHECK(devices.set(shorter));
        double stale = 0;
        CHECK(!devices.value(id, "/pan", &stale));
        CHECK(told == 1);
        devices.restore(original);
        CHECK(devices.dmxLevel(id, "/pan") == 0);
        CHECK(devices.send(id, "/pan", 32768));
    }
    // Moved to another start address: what it took is let go, and taken where it is now
    Device moved = *devices.find(id);
    moved.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(7), Direction::Out, 2, 1, 1}};
    CHECK(devices.set(moved));
    CHECK(quint8(devices.dmxUniverses().at({7, 2})[100]) == 0 && quint8(devices.dmxUniverses().at({7, 2})[0]) == 1); // the dimmer at 1 now

    // Patched on a second output too: its universe takes the level as well
    devices.setDmxOutputs({dmxOutput(7, QStringLiteral("Art-Net")), dmxOutput(8, QStringLiteral("sACN"))});
    moved.patches.push_back(pxs::core::device::Patch{Devices::dmxEndpointOf(8), Direction::Out, 1, 40, 1});
    CHECK(devices.set(moved) && devices.send(id, "/dimmer", 200));
    CHECK(quint8(devices.dmxUniverses().at({8, 1})[39]) == 200);

    // An output that goes: its universes go with it, and the fixture is offline until it is back
    devices.setDmxOutputs({dmxOutput(8, QStringLiteral("sACN"))});
    CHECK(!devices.dmxUniverses().count({7, 2}) && devices.dmxUniverses().count({8, 1}));
    CHECK(!devices.online(id) && devices.find(id)->patches.size() == 2); // the output is gone: offline, its patches kept
    devices.remove(id);
    CHECK(!devices.find(id));

    // Renamed, then a new one under the old name: two devices
    Device fixture;
    fixture.kind = Kind::Dmx;
    fixture.name = "Fixture";
    fixture.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(8), Direction::Out, 1, 1, 1}};
    const quint64 first = devices.add(fixture);
    Device renamed = *devices.find(first);
    renamed.name = "Wash";
    CHECK(devices.set(renamed));
    const quint64 second = devices.add(fixture);
    CHECK(second != first && devices.find(first) && devices.find(first)->name == "Wash" && devices.nameOf(second) == QStringLiteral("Fixture"));
}

static void saved()
{
    Devices one(pxs::testing::testLoop());
    one.setDmxOutputs({dmxOutput(3, QStringLiteral("Stage"))});
    Device midi;
    midi.kind = Kind::Midi;
    midi.name = "Synth";
    Address note;
    note.path = "/kick";
    note.message = pxs::core::midi::Kind::Note;
    note.number = 36;
    note.midiChannel = 3;
    midi.addresses = {note};
    pxs::core::device::Endpoint port = *pxs::core::device::defaultEndpoint(Kind::Midi);
    port.midiPort = "";
    const quint64 midiPort = one.addEndpoint(port);
    midi.patches = {pxs::core::device::Patch{midiPort, Direction::Out, 1, 1, 1}};
    Device osc;
    osc.kind = Kind::Osc;
    osc.name = "Video";
    const quint64 b = one.add(midi);
    const quint64 a = one.add(osc);
    CHECK(a != 0 && b != 0);
    pxs::dmx::Output stage;
    stage.id = 3;
    stage.name = "Stage";
    one.setDmxOutputs({stage});
    const QJsonObject json = one.toJson();

    Devices two(pxs::testing::testLoop());
    CHECK(two.fromJson(json));
    CHECK(two.dmxOutputs().size() == 1 && two.dmxOutputs()[0].id == 3 && two.dmxOutputs()[0].name == "Stage"); // saved with the devices
    CHECK(two.find(b) && two.find(b)->name == "Synth" && two.find(b)->addresses.size() == 1);
    CHECK(two.find(b) && two.find(b)->addresses[0].number == 36 && two.find(b)->addresses[0].midiChannel == 3);
    CHECK(two.endpoint(midiPort) && two.endpoint(midiPort)->kind == Kind::Midi);
    if (!two.find(b)) return;
    Device moved = *two.find(b);
    moved.addresses[0].midiChannel = 5;
    CHECK(two.set(moved));
    Devices repatched(pxs::testing::testLoop());
    CHECK(repatched.fromJson(two.toJson()));
    const auto *reopened = repatched.find(b);
    CHECK(reopened && reopened->addresses[0].midiChannel == 5 && reopened->patches == moved.patches);
}

// A MIDI device called as its port, as one does: a device and an endpoint, each with its id, and a show that opens again
static void aDeviceCalledAsItsPort()
{
    Devices devices(pxs::testing::testLoop());
    Endpoint port;
    port.kind = Kind::Midi;
    port.name = "Launchpad";
    port.midiPort = "Launchpad"; // not plugged in here
    const quint64 endpoint = devices.addEndpoint(port);
    auto device = *pxs::core::device::defaultDevice(Kind::Midi);
    device.name = "Launchpad";
    device.patches = {Patch{endpoint, Direction::Out}};
    const quint64 id = devices.add(device);
    CHECK(id && id != endpoint);
    Devices reopened(pxs::testing::testLoop());
    CHECK(reopened.fromJson(devices.toJson()));
    CHECK(reopened.find(id) && reopened.endpoint(endpoint));
    devices.remove(id);
    CHECK(!devices.find(id) && devices.endpoint(endpoint));
}

// A server added by its address: its device goes with its connection, which nothing else shows, and may be added again
static void aServerAddedByHandIsRemoved()
{
    Devices devices(pxs::testing::testLoop());
    const quint64 id = devices.addOscQuery("127.0.0.1", 9); // nobody answers there
    CHECK(id && devices.find(id) && devices.endpoints().size() == 1);
    Devices reopened(pxs::testing::testLoop());
    CHECK(reopened.fromJson(devices.toJson()) && reopened.find(id) && reopened.endpoints().size() == 1);
    CHECK(devices.addOscQuery("127.0.0.1", 9) == id);
    devices.remove(id);
    CHECK(!devices.find(id) && devices.endpoints().empty());
    CHECK(devices.addOscQuery("127.0.0.1", 9) == id && devices.find(id) && devices.endpoints().size() == 1);
}

static void discoveryLifecycle()
{
    Devices devices(pxs::testing::testLoop());
    devices.startDiscovery();
    pxs::core::net::Discovery *discovery = devices.discovery();
    CHECK(discovery);
    if (!discovery) return;
    discovery->stop(); // what is found comes only from the calls below (the announcements themselves are pxs-core's mdns tests)
    pxs::core::mdns::Device peer;
    peer.name = "PXS discovery lifecycle";
    peer.host = "lifecycle-test.local";
    peer.address = 0x7F000001; // 127.0.0.1, host order
    peer.port = 12345;
    discovery->found(peer);
    CHECK(devices.all().size() == 1 && devices.endpoints().size() == 1);
    const auto visible = devices.all();
    if (visible.empty()) return;
    const auto id = visible.front()->id;
    CHECK(devices.find(id)->manual == false);
    CHECK(devices.endpoints().front()->id != id); // the server and its device have the same name: two things, two ids
    devices.remove(id); // found on the network: not removed by hand
    CHECK(devices.find(id));

    discovery->lost(peer);
    CHECK(devices.all().empty());
    discovery->found(peer);
    CHECK(devices.all().size() == 1 && devices.all().front()->id == id);
    devices.setReferencedDevices({id});
    discovery->lost(peer);
    CHECK(devices.all().size() == 1 && !devices.online(id) && devices.status(id) == QStringLiteral("Gone from the network"));

    Devices reopened(pxs::testing::testLoop());
    CHECK(reopened.fromJson(devices.toJson()));
    reopened.setReferencedDevices({id});
    CHECK(reopened.all().size() == 1 && reopened.nameOf(id) == QStringLiteral("PXS discovery lifecycle") && !reopened.online(id));
    // The server's id in the file is another thing's here: its device follows it
    QJsonObject show = devices.toJson();
    QJsonObject ids = show[QStringLiteral("ids")].toObject();
    for (const QString &key : ids.keys())
        if (ids[key].toInteger() != qint64(id)) ids.remove(key);
    show[QStringLiteral("ids")] = ids;
    Devices renumbered(pxs::testing::testLoop());
    auto first = *pxs::core::device::defaultDevice(Kind::Osc);
    QJsonArray others{QJsonDocument::fromJson(QByteArray::fromStdString(pxs::core::device::toJson(first))).object()};
    QJsonObject other = others.first().toObject();
    other[QStringLiteral("id")] = qint64(devices.endpoints().front()->id);
    show[QStringLiteral("devices")] = QJsonArray{other};
    CHECK(renumbered.fromJson(show));
    renumbered.setReferencedDevices({id});
    const auto *followed = renumbered.find(id);
    CHECK(followed && followed->patches.size() == 1 && renumbered.endpoint(followed->patches.front().endpoint));
    devices.setReferencedDevices({});
    CHECK(devices.all().empty());

    discovery->found(peer);
    CHECK(devices.all().size() == 1);
    discovery->lost(peer); // an announcement that expires says the same
    CHECK(devices.all().empty());

    // The application itself is not a server to send to, whatever name it was left with; the same application on another machine is
    Devices twin(pxs::testing::testLoop(), QStringLiteral("Show"));
    twin.startDiscovery();
    twin.discovery()->stop();
    peer.name = "Show (backup)";
    peer.own = true;
    twin.discovery()->found(peer);
    CHECK(twin.all().empty());
    peer.name = "Show";
    peer.own = false;
    twin.discovery()->found(peer);
    CHECK(twin.all().size() == 1);
}

// A device patched on an input and on an output: the values go out on the output, whatever the order of the patches; a patch that does
// not fit its endpoint is refused. The direction is the patch's: one endpoint may be an input for one device and an output for another
static void directions()
{
    Devices devices(pxs::testing::testLoop());
    QUdpSocket sender;
    QUdpSocket probe;
    CHECK(probe.bind(QHostAddress::LocalHost, 0));
    auto in = *pxs::core::device::defaultEndpoint(Kind::Osc);
    in.port = probe.localPort();
    probe.close();
    const quint64 input = devices.addEndpoint(in);
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.port = 9100;
    const quint64 output = devices.addEndpoint(out);
    CHECK(input && output && input != output);

    Device d;
    d.kind = Kind::Osc;
    d.name = "Both";
    Address fader;
    fader.path = "/fader";
    d.addresses = {fader};
    d.patches = {Patch{input, Direction::In, 1, 1, 1}, Patch{output, Direction::Out, 1, 1, 1}}; // the input comes first
    const quint64 id = devices.add(d);
    CHECK(id != 0 && devices.patchProblem(*devices.find(id)).isEmpty());
    CHECK(devices.online(id) && devices.endpointOnline(input, Direction::In));

    // A DMX fixture cannot be patched on an OSC endpoint, a MIDI device not on an OSC one
    Device fixture;
    fixture.kind = Kind::Dmx;
    fixture.name = "Fixture";
    fixture.addresses = {fader};
    fixture.patches = {Patch{input, Direction::Out, 1, 1, 1}};
    CHECK(!devices.patchProblem(fixture).isEmpty());
    CHECK(devices.add(fixture) == 0);
    Device midi;
    midi.kind = Kind::Midi;
    midi.name = "Pad";
    midi.patches = {Patch{output, Direction::Out, 1, 1, 1}};
    CHECK(!devices.patchProblem(midi).isEmpty());
    Device refused = *devices.find(id);
    refused.patches = {Patch{output, Direction::Out, 1, 1, 1}, Patch{devices.addEndpoint(*pxs::core::device::defaultEndpoint(Kind::Midi)), Direction::Out, 1, 1, 1}};
    CHECK(!devices.set(refused)); // an OSC device on a MIDI port
    CHECK(devices.find(id)->patches.size() == 2);

    // Both patches receive the same incoming address. An IN-only device cannot send.
    Device listening = d;
    listening.name = "Listener";
    listening.patches = {Patch{input, Direction::In, 1, 1, 1}};
    const quint64 only = devices.add(listening);
    CHECK(only && devices.online(only) && devices.status(only) == QStringLiteral("Receiving"));
    CHECK(!devices.send(only, "/fader", .5));
    int updates = 0;
    QObject::connect(&devices, &Devices::received, &devices, [&](quint64 device, const QString &path, double value) {
        CHECK((device == only || device == id) && path == "/fader" && value == .75);
        ++updates;
    });
    const auto packet = encodeHeard(QStringLiteral("/fader"), QStringLiteral("f"), {0.75f});
    CHECK(sender.writeDatagram(packet, QHostAddress::LocalHost, in.port) == packet.size());
    pump([&] { return updates >= 2; });
    double value = 0;
    CHECK(updates == 2 && devices.value(only, "/fader", &value) && value == .75);
    devices.setOwnOscPort(in.port);
    CHECK(!devices.patchProblem(listening).isEmpty() && !devices.endpointOnline(input, Direction::In));
    CHECK(!devices.online(only));
    CHECK(probe.bind(QHostAddress::LocalHost, in.port));

    // A timecode is LTC on an audio endpoint, or MTC on a MIDI one; an audio device is not opened until the timecode sends on it
    const quint64 audio = devices.addEndpoint(*pxs::core::device::defaultEndpoint(Kind::Audio));
    CHECK(audio && !devices.endpointOnline(audio));
    Device clock;
    clock.kind = Kind::Timecode;
    clock.name = "Show clock";
    clock.patches = {Patch{audio, Direction::Out, 1, 1, 2}};
    CHECK(devices.patchProblem(clock).isEmpty());
    const quint64 clockId = devices.add(clock);
    CHECK(clockId && !devices.online(clockId));
    Device bad = clock;
    bad.patches = {Patch{input, Direction::Out, 1, 1, 1}}; // a timecode is not an OSC device
    CHECK(!devices.patchProblem(bad).isEmpty());
}

static void midiReceive()
{
#ifdef Q_OS_LINUX
    if (!QFile::exists(QStringLiteral("/dev/snd/seq"))) return;
#endif
    if (!pxs::midi::available() || !pxs::midi::virtualPorts()) return;
    Devices devices(pxs::testing::testLoop());
    const QString name = QStringLiteral("pxs-receive %1").arg(QCoreApplication::applicationPid());
    auto endpoint = *pxs::core::device::defaultEndpoint(Kind::Midi);
    endpoint.name = name.toStdString();
    endpoint.midiPort = pxs::core::device::kVirtualMidiPort;
    const quint64 port = devices.addEndpoint(endpoint);
    Device d;
    d.kind = Kind::Midi;
    d.name = "Controller";
    Address cc;
    cc.path = "/fader";
    cc.midiChannel = 2;
    cc.number = 21;
    Address fine = cc;
    fine.path = "/fine";
    fine.fine = true;
    d.addresses = {cc, fine};
    d.patches = {{port, Direction::In}};
    const auto id = devices.add(d);
    CHECK(id && devices.endpointOnline(port, Direction::In));
    int updates = 0;
    double fineValue = -1;
    QObject::connect(&devices, &Devices::received, &devices, [&](quint64 device, const QString &path, double value) {
        CHECK(device == id);
        if (path == "/fine") fineValue = value;
        else {
            CHECK(path == "/fader" && value == 64);
            ++updates;
        }
    });
    pxs::midi::Output other;
    std::string error;
    const bool opened = other.open((name + QStringLiteral(" In")).toStdString(), &error);
    CHECK(opened);
    if (!opened) return;
    other.send(pxs::midi::controlChange(1, 21, .5));
    other.send(pxs::midi::controlChange(2, 20, .5));
    other.send(pxs::midi::controlChange(2, 21, 64.0 / 127));
    other.send(pxs::midi::controlChange(2, 53, 17.0 / 127));
    pump([&] { return updates > 0 && fineValue == 8209; });
    double value = 0;
    CHECK(updates == 1 && devices.value(id, "/fader", &value) && value == 64);
    CHECK(fineValue == 8209 && devices.value(id, "/fine", &value) && value == 8209);
    d.id = id;
    d.patches.clear();
    CHECK(devices.set(d) && !devices.endpointOnline(port, Direction::In));
}

static void dmxReceive(pxs::dmx::Protocol protocol)
{
    using namespace pxs::dmx;
    const bool sacn = protocol == Protocol::Sacn;
    QUdpSocket probe;
    CHECK(probe.bind(QHostAddress::LocalHost, 0));
    Output output;
    output.protocol = protocol;
    output.id = 1;
    output.port = probe.localPort();
    output.delivery = Delivery::Unicast;
    output.interfaceAddress = "127.0.0.1";
    output.destinations = {"127.0.0.1"};
    probe.close();
    Sender own;
    Devices devices(pxs::testing::testLoop());
    devices.setDmxSender(&own);
    devices.setDmxOutputs({output});
    Device d;
    d.kind = Kind::Dmx;
    d.name = "Fixture";
    Address a;
    a.path = "/position";
    a.channel = 2;
    a.fine = true;
    d.addresses = {a};
    d.patches = {{Devices::dmxEndpointOf(output.id), Direction::In, 3, 10}};
    const auto id = devices.add(d);
    CHECK(id && devices.online(id) && devices.patchOnline(d.patches.front()));
    int updates = 0;
    QObject::connect(&devices, &Devices::received, &devices, [&](quint64 device, const QString &path, double value) {
        CHECK(device == id && path == "/position" && value == 0x1234);
        ++updates;
    });
    const int universe = output.wireUniverse(3).value();
    own.setOutputs({output});
    own.submit({{{output.id, 3}, pxs::core::dmx::Bytes(size_t(channelCount), 255)}});
    pump([&] { return own.state(output.id).packets > 0; }, 2500);
    CHECK(own.state(output.id).packets > 0);
    Frame frame;
    frame.sacn = sacn;
    frame.universe = universe;
    frame.cid = toBytes(QUuid::createUuid().toRfc4122());
    frame.name = "External";
    frame.sequence = 1;
    frame.values.assign(size_t(channelCount), 0);
    frame.values[10] = 0x12;
    frame.values[11] = 0x34;
    QUdpSocket external;
    const auto packet = encodeFrame(frame);
    CHECK(!packet.isEmpty() && external.writeDatagram(packet, QHostAddress::LocalHost, quint16(output.port)) == packet.size());
    pump([&] { return updates > 0; });
    double value = 0;
    CHECK(updates == 1 && devices.value(id, "/position", &value) && value == 0x1234);
}

// The Device Manager window: one instance, the content is its own, showing it raises it
static void managerWindow()
{
    QWidget owner;
    auto *content = new QWidget(&owner);
    DeviceManagerWindow window(&owner, content);
    CHECK(window.objectName() == QStringLiteral("deviceManagerWindow"));
    CHECK(window.windowTitle() == QStringLiteral("Device Manager"));
    CHECK(content->parentWidget() == &window);
    CHECK(!window.isVisible());
    window.openWindow();
    CHECK(window.isVisible());
    window.hide();
    CHECK(!window.isVisible());
}

// The application's own MIDI: a virtual endpoint and a device patched IN and OUT on it, made once for a show; a show keeps them as it left
// them, and one that never had them gets them
static void applicationMidi()
{
    const QString app = QStringLiteral("pxs-test %1").arg(QCoreApplication::applicationPid());
    Devices one(pxs::testing::testLoop());
    const quint64 id = one.setApplicationMidi(app);
    const Device *device = one.find(id);
    CHECK(device && device->kind == Kind::Midi && device->name == app.toStdString() && device->patches.size() == 2);
    if (!device || device->patches.size() != 2) return;
    const quint64 port = device->patches[0].endpoint;
    CHECK(device->patches[1].endpoint == port && device->patches[0].direction == Direction::In && device->patches[1].direction == Direction::Out);
    const auto *endpoint = one.endpoint(port);
    CHECK(endpoint && endpoint->isVirtual() && endpoint->name == (app + QStringLiteral(" Midi")).toStdString());
    CHECK(one.setApplicationMidi(app) == id && one.all().size() == 1 && one.endpoints().size() == 1); // once
    if (one.endpointOnline(port))
        CHECK(one.endpointStatus(port).contains(app + QStringLiteral(" Midi In")) && one.endpointStatus(port).contains(app + QStringLiteral(" Midi Out")));

    // Its IN unpatched: read back without it
    Device outOnly = *device;
    outOnly.patches.erase(outOnly.patches.begin());
    CHECK(one.set(outOnly));
    Devices two(pxs::testing::testLoop());
    two.setApplicationMidi(app);
    CHECK(two.fromJson(one.toJson()));
    CHECK(two.find(id) && two.find(id)->patches.size() == 1 && two.find(id)->patches[0].direction == Direction::Out);
    CHECK(two.all().size() == 1);
    // Removed: not made again
    two.remove(id);
    Devices three(pxs::testing::testLoop());
    three.setApplicationMidi(app);
    CHECK(three.fromJson(two.toJson()) && three.all().empty() && three.applicationMidiDevice() == 0);
    // A show that never had them gets them
    Devices four(pxs::testing::testLoop());
    four.setApplicationMidi(app);
    CHECK(four.fromJson(QJsonObject{}) && four.applicationMidiDevice() != 0 && four.all().size() == 1);
    // Its endpoint removed: the device loses its patches, the endpoint is gone
    four.removeEndpoint(four.find(four.applicationMidiDevice())->patches[0].endpoint);
    CHECK(four.endpoints().empty() && four.find(four.applicationMidiDevice())->patches.empty());
    // No application name: nothing made
    Devices none(pxs::testing::testLoop());
    CHECK(none.fromJson(QJsonObject{}) && none.all().empty() && none.applicationMidiDevice() == 0);
}

// What an undo step keeps and puts back: a device removed comes back with its id and its patches; a port removed takes its patches with it,
// and comes back with them, its ports open again
static void undoAndRestore()
{
    const QString app = QStringLiteral("pxs-undo %1").arg(QCoreApplication::applicationPid());
    Devices devices(pxs::testing::testLoop());
    const quint64 device = devices.setApplicationMidi(app);
    const quint64 port = devices.find(device)->patches[0].endpoint;
    const bool wasOnline = devices.endpointOnline(port);
    auto patches = [&] { return devices.find(device) ? devices.find(device)->patches : std::vector<pxs::core::device::Patch>{}; };
    CHECK(patches().size() == 2);

    // One patch less, then back
    const auto whole = devices.state();
    auto without = *devices.find(device);
    without.patches.erase(without.patches.begin());
    CHECK(devices.set(without) && patches().size() == 1);
    devices.restore(whole);
    CHECK(patches().size() == 2 && patches()[0].direction == Direction::In);

    // Removed, then back with its id and its patches
    devices.remove(device);
    CHECK(!devices.find(device));
    devices.restore(whole);
    CHECK(devices.find(device) && patches().size() == 2);

    // Its port removed: the device loses its patches; restored, the port is back with its id, the patches with it, its ports open again
    devices.removeEndpoint(port);
    CHECK(!devices.endpoint(port) && patches().empty());
    devices.restore(whole);
    CHECK(devices.endpoint(port) && devices.endpoint(port)->isVirtual() && patches().size() == 2);
    CHECK(devices.endpointOnline(port) == wasOnline);

    // Back to the state it is in: nothing changes
    const auto now = devices.state();
    devices.restore(now);
    CHECK(devices.state() == now && devices.all().size() == 1);
}

// A value is told again to a destination that was not told it: the endpoint moved to another port, and the same value arrives there
static void oscResendAfterEndpointMove()
{
    QUdpSocket first, second;
    if (!first.bind(QHostAddress::LocalHost, 0) || !second.bind(QHostAddress::LocalHost, 0)) return;
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.host = "127.0.0.1";
    out.port = first.localPort();
    const quint64 endpoint = devices.addEndpoint(out);
    Device osc;
    osc.kind = Kind::Osc;
    osc.name = "Console";
    Address x;
    x.path = "/x";
    osc.addresses = {x};
    osc.patches = {pxs::core::device::Patch{endpoint, Direction::Out, 1, 1, 1}};
    const quint64 id = devices.add(osc);
    CHECK(devices.send(id, "/x", 0.5));
    CHECK(received(first, 1).size() == 1);
    CHECK(devices.send(id, "/x", 0.5)); // the same, to the same: not again
    out.id = endpoint;
    out.port = second.localPort();
    CHECK(devices.setEndpoint(out));
    CHECK(devices.send(id, "/x", 0.5));
    const auto got = received(second, 1);
    CHECK(got.size() == 1 && got[0].address == "/x");
}

// The id of a DMX output that was deleted is not given to a new one while a fixture is still patched on it
static void deletedOutputIdIsNotReused()
{
    Devices devices(pxs::testing::testLoop());
    devices.setDmxOutputs({dmxOutput(1, QStringLiteral("A")), dmxOutput(2, QStringLiteral("B"))});
    Device fixture;
    fixture.kind = Kind::Dmx;
    fixture.name = "Fixture";
    Address dimmer;
    dimmer.path = "/dimmer";
    fixture.addresses = {dimmer};
    fixture.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(2), Direction::Out, 1, 1, 1}};
    devices.add(fixture);
    devices.setDmxOutputs({dmxOutput(1, QStringLiteral("A"))});
    CHECK(devices.nextDmxOutputId() == 3);
    devices.setDmxOutputs({});
    CHECK(devices.nextDmxOutputId() == 3);
}

// Two fixtures on one channel: the one written last holds it, whichever id it has
static void dmxOverlapLastWins()
{
    Devices devices(pxs::testing::testLoop());
    devices.setDmxOutputs({dmxOutput(1, QStringLiteral("A"))});
    Address dimmer;
    dimmer.path = "/dimmer";
    Device fixture;
    fixture.kind = Kind::Dmx;
    fixture.addresses = {dimmer};
    fixture.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(1), Direction::Out, 1, 1, 1}};
    fixture.name = "A";
    const quint64 low = devices.add(fixture);
    fixture.name = "B";
    const quint64 high = devices.add(fixture);
    CHECK(low < high);
    CHECK(devices.send(high, "/dimmer", 255) && devices.send(low, "/dimmer", 0));
    CHECK(quint8(devices.dmxUniverses().at({1, 1})[0]) == 0); // the lower id, written last
    CHECK(devices.send(low, "/dimmer", 255) && devices.send(high, "/dimmer", 10));
    CHECK(quint8(devices.dmxUniverses().at({1, 1})[0]) == 10);
}

// A device with an OSC address /x patched on the given endpoints
static quint64 oscDevice(Devices &devices, const std::vector<quint64> &endpoints)
{
    Device osc;
    osc.kind = Kind::Osc;
    osc.name = "Console";
    Address x;
    x.path = "/x";
    osc.addresses = {x};
    for (const quint64 endpoint : endpoints) osc.patches.push_back(pxs::core::device::Patch{endpoint, Direction::Out, 1, 1, 1});
    return devices.add(osc);
}

static quint64 oscEndpoint(Devices &devices, const QUdpSocket &socket, const char *name)
{
    pxs::core::device::Endpoint out = *pxs::core::device::defaultEndpoint(Kind::Osc);
    out.name = name;
    out.host = "127.0.0.1";
    out.port = socket.localPort();
    return devices.addEndpoint(out);
}

// A muted device says so, also for a value it sent before; unmuted, the value it already sent is not sent again
static void unchangedValueOnMutedDevice()
{
    QUdpSocket receiver;
    if (!receiver.bind(QHostAddress::LocalHost, 0)) return;
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    const quint64 id = oscDevice(devices, {oscEndpoint(devices, receiver, "A")});
    CHECK(devices.send(id, "/x", 0.5) && received(receiver, 1).size() == 1);
    devices.setMuted(Kind::Osc, true);
    CHECK(!devices.send(id, "/x", 0.5)); // not "unchanged": nothing can be sent
    devices.setMuted(Kind::Osc, false);
    CHECK(devices.send(id, "/x", 0.5));
}

// The server is read again (the endpoint refreshed): it has been told nothing, the value goes again
static void oscResendAfterRefresh()
{
    QUdpSocket receiver;
    if (!receiver.bind(QHostAddress::LocalHost, 0)) return;
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    const quint64 endpoint = oscEndpoint(devices, receiver, "A");
    const quint64 id = oscDevice(devices, {endpoint});
    CHECK(devices.send(id, "/x", 0.5) && received(receiver, 1).size() == 1);
    devices.refreshEndpoint(endpoint);
    CHECK(devices.send(id, "/x", 0.5));
    CHECK(received(receiver, 1).size() == 1);
}

// Two destinations, one of them moves: it is told the value, whatever the other was told
static void multitargetPartialReconnection()
{
    QUdpSocket a, b, c;
    if (!a.bind(QHostAddress::LocalHost, 0) || !b.bind(QHostAddress::LocalHost, 0) || !c.bind(QHostAddress::LocalHost, 0)) return;
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    const quint64 first = oscEndpoint(devices, a, "A");
    const quint64 second = oscEndpoint(devices, b, "B");
    const quint64 id = oscDevice(devices, {first, second});
    CHECK(devices.send(id, "/x", 0.5));
    CHECK(received(a, 1).size() == 1 && received(b, 1).size() == 1);
    pxs::core::device::Endpoint moved = *devices.endpoint(second);
    moved.port = c.localPort();
    CHECK(devices.setEndpoint(moved));
    CHECK(devices.send(id, "/x", 0.5));
    const auto got = received(c, 1);
    CHECK(got.size() == 1 && got[0].address == "/x");
}

// Undone to the endpoint it had: that one has been told nothing since
static void undoRestoreResendsOutput()
{
    QUdpSocket a, b;
    if (!a.bind(QHostAddress::LocalHost, 0) || !b.bind(QHostAddress::LocalHost, 0)) return;
    Devices devices(pxs::testing::testLoop(), QStringLiteral("Test"));
    const quint64 endpoint = oscEndpoint(devices, a, "A");
    const quint64 id = oscDevice(devices, {endpoint});
    const auto before = devices.state();
    CHECK(devices.send(id, "/x", 0.5) && received(a, 1).size() == 1);
    pxs::core::device::Endpoint moved = *devices.endpoint(endpoint);
    moved.port = b.localPort();
    CHECK(devices.setEndpoint(moved));
    CHECK(devices.send(id, "/x", 0.5) && received(b, 1).size() == 1);
    devices.restore(before); // back on A
    CHECK(devices.send(id, "/x", 0.5));
    CHECK(received(a, 1).size() == 1);
}

// A MIDI message is sent again on the port the device was moved to
static void midiResendAfterRepatch()
{
    Devices devices(pxs::testing::testLoop());
    const auto make = [&](const char *name) {
        pxs::core::device::Endpoint port = *pxs::core::device::defaultEndpoint(Kind::Midi);
        port.name = name;
        port.midiPort = pxs::core::device::kVirtualMidiPort;
        return devices.addEndpoint(port);
    };
    const quint64 first = make("Show A"), second = make("Show B");
    if (!devices.endpointOnline(first, Direction::Out) || !devices.endpointOnline(second, Direction::Out)) return; // built without MIDI
    Device midi;
    midi.kind = Kind::Midi;
    midi.name = "Synth";
    Address note;
    note.path = "/note";
    note.message = pxs::core::midi::Kind::Note;
    note.number = 60;
    note.midiChannel = 1;
    midi.addresses = {note};
    midi.patches = {pxs::core::device::Patch{first, Direction::Out, 1, 1, 1}};
    const quint64 id = devices.add(midi);
    CHECK(devices.send(id, "/note", 1.0) && !devices.midiOutput(id, "/note").empty());
    Device moved = *devices.find(id);
    moved.patches = {pxs::core::device::Patch{second, Direction::Out, 1, 1, 1}};
    CHECK(devices.set(moved));
    CHECK(devices.midiOutput(id, "/note").empty()); // what was sent is forgotten with the patch
    CHECK(devices.send(id, "/note", 1.0) && !devices.midiOutput(id, "/note").empty());
}

// A server that is not there yet, or that restarts, is read without anybody asking again; nothing is said while it stays away
static void serverComesBack()
{
    auto &loop = pxs::testing::testLoop();
    pxs::core::tree::Tree tree;
    double level = 0;
    auto &node = tree.add("/level");
    node.type = "f";
    node.access = 3;
    node.get = [&] { return pxs::core::ValueList{pxs::core::Value(float(level))}; };
    node.set = [&](const pxs::core::ValueList &v) { level = v.empty() ? 0 : v[0].number().value_or(0); return true; };
    pxs::core::net::OscService server(loop, tree, "Mixer");
    pxs::core::net::ServiceOptions options;
    options.localOnly = true;
    CHECK(server.start(options));
    options.httpPort = server.httpPort();
    server.stop();

    Devices devices(loop);
    int said = 0;
    const quint64 id = devices.addOscQuery("127.0.0.1", options.httpPort);
    QObject::connect(&devices, &Devices::changed, &devices, [&] { ++said; });
    pump([] { return false; }, 2500);
    CHECK(!devices.online(id) && said <= 1);
    CHECK(server.start(options) && server.httpPort() == options.httpPort);
    pump([&] { return devices.online(id); }, 6000);
    CHECK(devices.online(id) && devices.send(id, "/level", 0.5));
    pump([&] { return level == 0.5; });
    CHECK(level == 0.5);
}

// A console that its own operator moves too
struct Console
{
    pxs::core::tree::Tree tree;
    std::map<std::string, double> levels;
    int writes = 0;
    pxs::core::net::OscService server;
    explicit Console(int count = 1) : server(pxs::testing::testLoop(), tree, "Mixer")
    {
        for (int i = 0; i < count; ++i) {
            const std::string path = "/level" + std::to_string(i);
            auto &node = tree.add(path);
            node.type = "f";
            node.access = 3;
            node.get = [this, path] { return pxs::core::ValueList{pxs::core::Value(float(levels[path]))}; };
            node.set = [this, path](const pxs::core::ValueList &v) { ++writes; levels[path] = v.empty() ? 0 : v[0].number().value_or(0); return true; };
        }
        pxs::core::net::ServiceOptions options;
        options.localOnly = true;
        CHECK(server.start(options));
    }
    void moved(const std::string &path, double to) // by its own hands
    {
        levels[path] = to;
        tree.changed(path);
    }
};

// A cue sets the console, its operator moves it, the cue is played again: the value goes again. One that is repeated without a pause (a
// timeline that rests on it) does not
static void aConsoleMovedByItsOperatorIsSetAgain()
{
    Console console;
    Devices devices(pxs::testing::testLoop());
    const quint64 id = devices.addOscQuery("127.0.0.1", console.server.httpPort());
    pump([&] { return devices.online(id); });
    CHECK(devices.send(id, "/level0", 0.5));
    pump([&] { return console.writes == 1; });
    for (int i = 0; i < 40; ++i) {
        CHECK(devices.send(id, "/level0", 0.5));
        pump([] { return false; }, 20);
    }
    CHECK(console.writes == 1);
    console.moved("/level0", 0.8);
    pump([] { return false; }, 700);
    CHECK(devices.send(id, "/level0", 0.5));
    pump([&] { return console.writes == 2; });
    CHECK(console.writes == 2 && console.levels["/level0"] == 0.5);
}

// Nobody follows the values: they are asked for, however many there are, and those that are not there are said
static void valuesAreReadWhenTheyAreWanted()
{
    constexpr int kCount = 300; // more than an OSCQuery client follows
    Console console(kCount);
    Devices devices(pxs::testing::testLoop());
    const quint64 id = devices.addOscQuery("127.0.0.1", console.server.httpPort());
    pump([&] { return devices.online(id); });
    std::vector<Devices::Parameter> wanted;
    for (int i = 0; i < kCount; ++i) {
        console.moved("/level" + std::to_string(i), 0.75);
        wanted.emplace_back(id, QStringLiteral("/level%1").arg(i));
    }
    int answers = 0;
    std::set<Devices::Parameter> missing;
    const auto read = [&](std::vector<Devices::Parameter> what) {
        const int before = answers;
        devices.readValues(what, [&](const std::set<Devices::Parameter> &none) { ++answers; missing = none; });
        pump([&] { return answers > before; });
    };
    read(wanted);
    CHECK(answers == 1 && missing.empty());
    for (const auto &[device, path] : wanted) {
        double v = 0;
        CHECK(devices.value(device, path, &v) && std::abs(v - 0.75) < 1e-6);
    }
    read({{id, "/nothing"}, {id, "/level0"}});
    CHECK(answers == 2 && missing.size() == 1 && missing.begin()->second == "/nothing");
    read({}); // at once
    CHECK(answers == 3 && missing.empty());
    const quint64 gone = devices.addOscQuery("localhost", console.server.httpPort());
    pump([&] { return devices.online(gone); });
    devices.readValues({{gone, "/level0"}}, [&](const std::set<Devices::Parameter> &none) { ++answers; missing = none; });
    devices.remove(gone); // while it is asked
    pump([&] { return answers == 4; }, 5000);
    CHECK(answers == 4 && missing.size() == 1);
    console.server.stop();
    pump([&] { return !devices.online(id); }, 9000);
    read({{id, "/level0"}});
    CHECK(answers == 5 && missing.size() == 1);
}

// The output changes its protocol under a fixture: said, and the fixture is still edited
static void aUniverseOfTheOtherProtocol()
{
    Devices devices(pxs::testing::testLoop());
    pxs::dmx::Output output;
    output.id = 1;
    devices.setDmxOutputs({output});
    Device spot;
    spot.kind = Kind::Dmx;
    spot.name = "Spot";
    spot.addresses.emplace_back().path = "/dimmer";
    spot.patches = {pxs::core::device::Patch{Devices::dmxEndpointOf(1), Direction::Out, 0, 1, 1}};
    const quint64 id = devices.add(spot);
    CHECK(id && devices.online(id));
    output.protocol = pxs::dmx::Protocol::Sacn;
    devices.setDmxOutputs({output});
    CHECK(!devices.online(id) && devices.status(id).contains("sACN"));
    CHECK(!devices.add(spot));
    Device edited = *devices.find(id);
    edited.name = "Wash";
    CHECK(devices.set(edited) && devices.nameOf(id) == "Wash");
    edited.patches[0].universe = 64000;
    CHECK(!devices.set(edited));
    edited.patches[0].universe = 1;
    CHECK(devices.set(edited) && devices.online(id));
}

// The ports of another application (this program again): it says what it hears, and moves a fader, until its input is closed
static int midiApplication(const char *name)
{
    std::string error;
    pxs::midi::Output out;
    pxs::midi::Input in;
    if (!out.openVirtual(name, &error)
        || !in.openVirtual(name, [](const std::uint8_t *, std::size_t) { std::puts("heard"); std::fflush(stdout); }, &error)) return 1;
    std::puts("open");
    std::fflush(stdout);
    std::thread([] { while (std::getchar() != EOF) {} std::_Exit(0); }).detach();
    for (;;) {
        out.send(pxs::midi::controlChange(1, 21, 64.0 / 127));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// A controller plugged in after the show was opened, unplugged, plugged in again: heard and sent to each time
static void controllerComesBack()
{
#ifdef Q_OS_LINUX
    if (!QFile::exists(QStringLiteral("/dev/snd/seq"))) return;
#endif
    if (!pxs::midi::available() || !pxs::midi::virtualPorts()) return;
    const QString name = QStringLiteral("pxs-controller %1").arg(QCoreApplication::applicationPid());
    Devices devices(pxs::testing::testLoop());
    auto endpoint = *pxs::core::device::defaultEndpoint(Kind::Midi);
    endpoint.midiPort = name.toStdString();
    const quint64 port = devices.addEndpoint(endpoint);
    Device d;
    d.kind = Kind::Midi;
    Address cc;
    cc.path = "/fader";
    cc.number = 21;
    d.addresses = {cc};
    d.patches = {{port, Direction::In}, {port, Direction::Out}};
    const quint64 id = devices.add(d);
    int moves = 0;
    QObject::connect(&devices, &Devices::received, &devices, [&] { ++moves; });
    CHECK(id && !devices.endpointOnline(port));
    for (int plugged = 0; plugged < 2; ++plugged) {
        QProcess controller;
        controller.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--midi"), name});
        QByteArray told;
        const auto read = [&] { told += controller.readAllStandardOutput(); return told; };
        pump([&] { return devices.endpointOnline(port, Direction::In) && devices.endpointOnline(port, Direction::Out); }, 8000);
        CHECK(read().startsWith("open") && devices.endpointOnline(port, Direction::In) && devices.endpointOnline(port, Direction::Out));
        moves = 0;
        pump([&] { return moves > 0; });
        CHECK(moves > 0);
        CHECK(devices.send(id, "/fader", 10 + plugged));
        pump([&] { return read().contains("heard"); });
        CHECK(told.contains("heard"));
        controller.closeWriteChannel();
        controller.waitForFinished();
        pump([&] { return !devices.endpointOnline(port); }, 8000);
        CHECK(!devices.endpointOnline(port) && !devices.send(id, "/fader", 20));
    }
}

// Who hears that an endpoint was opened again edits the device meanwhile
static void aDeviceEditedWhileItIsRefreshed()
{
    Devices devices(pxs::testing::testLoop());
    Device d;
    d.kind = Kind::Osc;
    Address level;
    level.path = "/level";
    d.addresses = {level};
    for (int i = 0; i < 3; ++i) {
        auto out = *pxs::core::device::defaultEndpoint(Kind::Osc);
        out.name = "Out " + std::to_string(i);
        out.host = "127.0.0.1";
        out.port = std::uint16_t(9000 + i);
        d.patches.push_back({devices.addEndpoint(out), Direction::Out});
    }
    const quint64 id = devices.add(d);
    CHECK(id);
    int told = 0;
    QObject::connect(&devices, &Devices::changed, &devices, [&] {
        if (++told != 1) return;
        auto edited = *devices.find(id);
        edited.patches.resize(1);
        CHECK(devices.set(edited));
    });
    devices.refresh(id);
    CHECK(told >= 3 && devices.find(id)->patches.size() == 1);
}

// In a long device the parameter is searched: Return right after the last letter takes what is typed; a view gone meanwhile hears nothing
static void aParameterSearched()
{
    auto &loop = pxs::testing::testLoop();
    pxs::core::tree::Tree tree;
    for (int i = 0; i < 200; ++i) {
        auto &node = tree.add("/fader/" + std::to_string(i));
        node.type = "f";
        node.access = 3;
        node.get = [] { return pxs::core::ValueList{pxs::core::Value(0.f)}; };
        node.set = [](const pxs::core::ValueList &) { return true; };
    }
    pxs::core::net::OscService server(loop, tree, "Many");
    pxs::core::net::ServiceOptions options;
    options.localOnly = true;
    CHECK(server.start(options));
    Devices devices(loop);
    const quint64 id = devices.addOscQuery("127.0.0.1", server.httpPort());
    pump([&] { return devices.online(id) && devices.params(id).size() == 200; }, 6000);
    CHECK(devices.params(id).size() == 200);
    const auto choose = [&](QObject *context, const std::function<void(QLineEdit *)> &during) {
        QString chosen;
        QMenu menu;
        addDeviceTargets(&menu, devices, context, [&](quint64, const ParamInfo &p) { chosen = QString::fromStdString(p.path); });
        QAction *search = nullptr;
        for (const QAction *device : menu.actions())
            if (device->menu())
                for (QAction *entry : device->menu()->actions())
                    if (entry->text() == QStringLiteral("Search parameters…")) search = entry;
        CHECK(search);
        if (!search) return chosen;
        QTimer::singleShot(30, &menu, [&] {
            QWidget *dialog = QApplication::activeModalWidget();
            CHECK(dialog);
            if (dialog) during(dialog->findChild<QLineEdit *>());
        });
        search->trigger();
        return chosen;
    };
    QObject here;
    CHECK(choose(&here, [](QLineEdit *field) {
              QTest::keyClicks(field, QStringLiteral("/fader/150"));
              QTest::keyClick(field, Qt::Key_Return);
          }) == QStringLiteral("/fader/150"));
    auto *view = new QObject;
    CHECK(choose(view, [view](QLineEdit *field) {
              delete view;
              QTest::keyClicks(field, QStringLiteral("/fader/7"));
              QTest::qWait(200);
              QTest::keyClick(field, Qt::Key_Return);
          }).isEmpty());
}

// What is told of a message may take its device away, and with it the socket the message came on (a cue on OSC that opens another show)
static void aMessageEndsItsDevice()
{
    Devices devices(pxs::testing::testLoop());
    QUdpSocket probe, sender;
    CHECK(probe.bind(QHostAddress::LocalHost, 0));
    auto in = *pxs::core::device::defaultEndpoint(Kind::Osc);
    in.port = probe.localPort();
    probe.close();
    Device d;
    d.kind = Kind::Osc;
    d.name = "Remote";
    Address go;
    go.path = "/go";
    d.addresses = {go};
    d.patches = {Patch{devices.addEndpoint(in), Direction::In, 1, 1, 1}};
    const quint64 id = devices.add(d);
    CHECK(id && devices.online(id));
    int heard = 0;
    QObject::connect(&devices, &Devices::received, &devices, [&](quint64, const QString &, double) {
        ++heard;
        devices.remove(id);
        CHECK(probe.bind(QHostAddress::LocalHost, in.port)); // the port is free at once
    });
    const auto packet = encodeHeard(QStringLiteral("/go"), QStringLiteral("f"), {1.f});
    for (int i = 0; i < 3; ++i) sender.writeDatagram(packet, QHostAddress::LocalHost, in.port);
    pump([&] { return heard > 0; });
    CHECK(heard == 1 && !devices.find(id));
}

int main(int argc, char **argv)
{
    if (argc == 3 && std::string(argv[1]) == "--midi") return midiApplication(argv[2]);
    QApplication app(argc, argv);
    parameterMenu();
    declareAddress();
    oscDevices();
    oscOverIpv6();
    oscInput();
    dmxDevices();
    oscResendAfterEndpointMove();
    deletedOutputIdIsNotReused();
    dmxOverlapLastWins();
    unchangedValueOnMutedDevice();
    oscResendAfterRefresh();
    multitargetPartialReconnection();
    undoRestoreResendsOutput();
    midiResendAfterRepatch();
    saved();
    applicationMidi();
    undoAndRestore();
    directions();
    aMessageEndsItsDevice();
    aDeviceEditedWhileItIsRefreshed();
    aParameterSearched();
    midiReceive();
    dmxReceive(pxs::dmx::Protocol::ArtNet);
    dmxReceive(pxs::dmx::Protocol::Sacn);
    managerWindow();
    discoveryLifecycle();
    aDeviceCalledAsItsPort();
    aServerAddedByHandIsRemoved();
    serverComesBack();
    aConsoleMovedByItsOperatorIsSetAgain();
    valuesAreReadWhenTheyAreWanted();
    aUniverseOfTheOtherProtocol();
    controllerComesBack();
    if (failures) std::fprintf(stderr, "devices: %d check(s) failed\n", failures);
    else std::printf("devices: ok\n");
    return failures ? 1 : 0;
}
