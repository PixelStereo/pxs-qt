// The device manager on its own, driven as a person does: connections, several outputs, what removing and muting really do, and the
// controls of an OSCQuery server. Offscreen. No audio input is ever opened: a machine would ask for the microphone.
#include <pxs/devicemanager/Addresses.h>
#include <pxs/devicemanager/Connections.h>
#include <pxs/devicemanager/DmxOutputs.h>
#include <pxs/devicemanager/DmxPage.h>
#include <pxs/devicemanager/TimecodeOutputsPage.h>
#include <pxs/devicemanager/Fixtures.h>
#include <pxs/devicemanager/PortsPage.h>
#include <pxs/devicemanager/Manager.h>
#include <pxs/devicemanager/OscQueryView.h>
#include <pxs/devicemanager/Pages.h>
#include <pxs/devicemanager/RailIcons.h>

#include <ColorPicker.h>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QTreeWidget>
#include <QWheelEvent>
#include <Fields.h>
#include <pxs/ValueFields.h>
#include "OscHeard.h"
#include <pxs/App.h>
#include <pxs/core/oscquery/description.h>

#include <pxs/devicemanager/LogPage.h>
#include <pxs/Midi.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QNetworkDatagram>
#include <QPushButton>
#include <QToolButton>
#include <QCheckBox>
#include <QListWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QUndoStack>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>
#include <QTableView>
#include <QTableWidget>
#include <cstdio>
#include "TestLoop.h"

using namespace pxs;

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
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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

// "host:port", with an IPv6 address too: typed in the field of an output, and shown as it is typed
static void hostAndPort()
{
    const auto parse = [](const char *typed) {
        const auto to = dev::parseHostPort(QString::fromUtf8(typed));
        return to ? to->host + QLatin1Char('|') + QString::number(to->port) : QStringLiteral("no");
    };
    CHECK(parse("10.0.0.1:9000") == "10.0.0.1|9000" && parse(" desk.local ") == "desk.local|0" && parse("9000") == "|9000");
    CHECK(parse("[::1]:9000") == "::1|9000" && parse("[fe80::1%en0]") == "fe80::1%en0|0" && parse("fe80::1") == "fe80::1|0");
    CHECK(parse("::1:9000") == "::1:9000|0"); // an address: the port of one needs its brackets
    for (const char *wrong : {"host:", "host:x", "host:0", "host:65536", "[::1", "[::1]9000", "70000"}) CHECK(parse(wrong) == "no");
    CHECK(dev::hostPort("::1", 9000) == "[::1]:9000" && dev::hostPort("desk", 9000) == "desk:9000");

    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscPage page(context);
    page.add();
    const quint64 id = page.current();
    Connections lines(context, id, Direction::Out);
    const auto type = [&](const QString &typed) {
        auto *field = lines.findChild<QLineEdit *>(QStringLiteral("oscAddress"));
        CHECK(field);
        if (!field) return QString();
        field->setText(typed);
        emit field->editingFinished();
        settle();
        const auto *to = devices.endpoint(outs(devices, id).front().endpoint);
        field = lines.findChild<QLineEdit *>(QStringLiteral("oscAddress"));
        return to && field ? qs(to->host) + QLatin1Char('|') + QString::number(to->port) + QLatin1Char('|') + field->text() : QString();
    };
    CHECK(type(QStringLiteral("[::1]:9100")) == "::1|9100|[::1]:9100");
    CHECK(type(QStringLiteral("9200")) == "::1|9200|[::1]:9200");
    CHECK(type(QStringLiteral("fe80::1")) == "fe80::1|9200|[fe80::1]:9200");
    CHECK(type(QStringLiteral("host:x")) == "fe80::1|9200|[fe80::1]:9200"); // refused: as it was

    OscQueryPage servers(context);
    CHECK(!servers.addServer(QStringLiteral("::1")) && !servers.addServer(QStringLiteral("9000")));
    const auto *server = devices.find(servers.addServer(QStringLiteral("[::1]:9300")));
    CHECK(server && server->name == "[::1]:9300" && devices.endpoint(server->patches.front().endpoint)->host == "::1");
}

// The addresses of an OSC device, a MIDI device and a DMX fixture are edited in a table, applied as one step, and refused with a reason
static void addresses()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscPage page(context);
    page.show();
    page.add();
    const quint64 id = page.current();
    Addresses table(context, id);
    CHECK(table.table()->rowCount() == 1 && table.table()->item(0, 0)->text() == QStringLiteral("/value"));
    CHECK(table.table()->columnCount() == 4);

    table.addRow();
    CHECK(table.table()->rowCount() == 2);
    table.table()->item(1, 0)->setText(QStringLiteral("/fader/1"));
    table.table()->item(1, 1)->setText(QStringLiteral("i"));
    table.table()->item(1, 2)->setText(QStringLiteral("0"));
    table.table()->item(1, 3)->setText(QStringLiteral("127"));
    const int steps = context.history.stack().index();
    CHECK(table.apply());
    CHECK(context.history.stack().index() == steps + 1);
    const auto *d = devices.find(id);
    CHECK(d && d->addresses.size() == 2 && d->addresses[1].path == "/fader/1" && d->addresses[1].type == 'i' && d->addresses[1].max == 127);

    // A path that does not start with / is refused, and nothing changed
    table.table()->item(1, 0)->setText(QStringLiteral("fader"));
    CHECK(!table.apply() && !table.problem().isEmpty());
    CHECK(devices.find(id)->addresses[1].path == "/fader/1" && context.history.stack().index() == steps + 1);
    table.table()->item(1, 0)->setText(QStringLiteral("/value")); // twice the same
    CHECK(!table.apply());

    table.table()->setCurrentCell(1, 0);
    table.removeSelected();
    CHECK(table.table()->rowCount() == 1);
    CHECK(table.apply() && devices.find(id)->addresses.size() == 1);
    context.history.stack().undo();
    CHECK(devices.find(id)->addresses.size() == 2);

    // A row added after another was removed takes a name of its own
    Addresses again(context, id);
    again.addRow();
    CHECK(again.table()->item(2, 0)->text() == QStringLiteral("/value/3"));
    again.table()->setCurrentCell(1, 0);
    again.removeSelected();
    again.addRow();
    CHECK(again.table()->rowCount() == 3 && again.table()->item(2, 0)->text() == QStringLiteral("/value/4") && again.apply());
    context.history.stack().undo();
    CHECK(devices.find(id)->addresses.size() == 2);

    // A MIDI device: a channel, a kind of message and a number
    MidiPage midi(context);
    midi.show();
    midi.add();
    const quint64 keys = midi.current();
    Addresses messages(context, keys);
    CHECK(messages.table()->columnCount() == 4);
    messages.addRow();
    messages.table()->item(1, 1)->setText(QStringLiteral("3"));
    messages.table()->item(1, 2)->setText(QStringLiteral("Note"));
    messages.table()->item(1, 3)->setText(QStringLiteral("60"));
    CHECK(messages.apply());
    const auto &note = devices.find(keys)->addresses[1];
    CHECK(note.midiChannel == 3 && note.message == pxs::core::midi::Kind::Note && note.number == 60);
    // A range is kept to the last digit, takes a decimal comma, and refuses what is no number
    page.select(id);
    CHECK(id != keys);
    auto wide = *devices.find(id);
    wide.addresses.front().max = 16777217;
    CHECK(devices.set(wide));
    Addresses ranges(context, id);
    CHECK(ranges.apply() && devices.find(id)->addresses.front().max == 16777217);
    ranges.table()->item(0, 2)->setText(QStringLiteral("0,5"));
    CHECK(ranges.apply() && devices.find(id)->addresses.front().min == 0.5);
    ranges.table()->item(0, 2)->setText(QStringLiteral("low"));
    CHECK(!ranges.apply() && !ranges.problem().isEmpty() && devices.find(id)->addresses.front().min == 0.5);
    messages.table()->item(1, 1)->setText(QStringLiteral("17")); // channels are 1 to 16
    CHECK(!messages.apply());
}

// A DMX fixture: its circuits, its patches on a DMX output, the universe it takes
static void fixtures()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    pxs::dmx::Output output;
    output.name = "Art-Net 1";
    devices.setDmxOutputs({output});
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    FixturePage page(context);
    page.show();
    CHECK(countOf(devices, Kind::Dmx) == 0);
    page.add();
    const quint64 id = page.current();
    CHECK(id && countOf(devices, Kind::Dmx) == 1);
    const auto *fixture = devices.find(id);
    CHECK(fixture && fixture->patches.size() == 1 && fixture->patches[0].endpoint == dev::Devices::dmxEndpointOf(devices.dmxOutputs().front().id));

    // Two circuits of the fixture, patched at 20 of universe 2
    Addresses circuits(context, id);
    circuits.addRow();
    circuits.table()->item(1, 1)->setText(QStringLiteral("2"));
    circuits.table()->item(1, 2)->setText(QStringLiteral("16"));
    CHECK(circuits.apply());
    CHECK(devices.find(id)->addresses.size() == 2 && devices.find(id)->addresses[1].fine && devices.find(id)->footprint() == 3);
    circuits.table()->item(1, 1)->setText(QStringLiteral("512")); // 16 bits on 512 and 513: it does not fit
    CHECK(!circuits.apply());

    // On its page, one Apply takes both tables: the page is made again after it, and what was typed in the other would be lost
    page.refresh();
    settle(); // the page of before is gone
    const auto table = [&page](const char *name) { return page.findChild<QTableWidget *>(QLatin1String(name)); };
    const auto press = [&page](const char *name) { page.findChild<QPushButton *>(QLatin1String(name))->click(); };
    const auto start = [&] { return qobject_cast<QSpinBox *>(table("patches")->cellWidget(0, 3)); };
    table("addresses")->item(0, 0)->setText(QStringLiteral("/white"));
    start()->setValue(101);
    press("applyPatches");
    CHECK(devices.find(id)->addresses[0].path == "/white" && devices.find(id)->patches[0].start == 101);
    settle();
    CHECK(table("addresses")->item(0, 0)->text() == QStringLiteral("/white") && start()->value() == 101);
    table("addresses")->item(0, 0)->setText(QStringLiteral("/red"));
    start()->setValue(201);
    press("applyAddresses");
    CHECK(devices.find(id)->addresses[0].path == "/red" && devices.find(id)->patches[0].start == 201);
    context.history.stack().undo();
    CHECK(devices.find(id)->addresses[0].path == "/white" && devices.find(id)->patches[0].start == 101);

    // Its output was removed: Apply keeps the patch as it was, and does not take the fixture to another output
    pxs::dmx::Output other;
    other.name = "Art-Net 2";
    const auto outputs = devices.dmxOutputs();
    const auto patches = devices.find(id)->patches;
    devices.setDmxOutputs({other});
    page.refresh();
    settle();
    table("addresses")->item(0, 0)->setText(QStringLiteral("/blue"));
    press("applyAddresses");
    CHECK(devices.find(id)->addresses[0].path == "/blue" && devices.find(id)->patches == patches);
    devices.setDmxOutputs({});
    page.refresh();
    settle();
    table("addresses")->item(0, 0)->setText(QStringLiteral("/white"));
    press("applyAddresses");
    CHECK(devices.find(id)->addresses[0].path == "/white" && devices.find(id)->patches == patches);
    devices.setDmxOutputs(outputs);
    page.refresh();
    settle();

    // A second fixture on the same channels is a clash the map shows; an undo takes the first one back
    page.add();
    CHECK(countOf(devices, Kind::Dmx) == 2);
    context.history.stack().undo();
    CHECK(countOf(devices, Kind::Dmx) == 1);
    page.select(id);
    page.removeCurrent();
    CHECK(countOf(devices, Kind::Dmx) == 0);
    context.history.stack().undo();
    CHECK(countOf(devices, Kind::Dmx) == 1);
}

// The ports: what is on each, one device unpatched, all of them moved, one removed
static void portsPage()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscPage osc(context);
    osc.show();
    osc.add();
    const quint64 a = osc.current();
    osc.add();
    const quint64 b = osc.current();
    PortsPage page(context);
    page.show();
    page.refresh();
    CHECK(portsOf(devices, Kind::Osc) == 2);
    const quint64 pa = outs(devices, a).front().endpoint;
    const quint64 pb = outs(devices, b).front().endpoint;
    page.select(pa);
    CHECK(page.current() == pa);

    page.moveAllTo(pa, pb);
    CHECK(portsOf(devices, Kind::Osc) == 1 && outs(devices, a).front().endpoint == pb);
    context.history.stack().undo();
    CHECK(portsOf(devices, Kind::Osc) == 2 && outs(devices, a).front().endpoint == pa);

    // Unpatch from the port: the device is no longer on it, and a port nothing is on goes
    CHECK(page.unpatch(pa, a, outs(devices, a).front()));
    CHECK(outs(devices, a).empty() && !devices.endpoint(pa));
    context.history.stack().undo();
    CHECK(outs(devices, a).size() == 1 && devices.endpoint(pa));
    CHECK(!page.unpatch(pb, a, outs(devices, a).front())); // not on that port

    // The page's own button
    page.select(pb);
    settle(); // the pages of before are gone
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    auto *table = page.findChild<QTableWidget *>(QStringLiteral("patched"));
    auto *unpatch = page.findChild<QPushButton *>(QStringLiteral("unpatch"));
    CHECK(table && unpatch && table->rowCount() == 1);
    table->setCurrentCell(0, 0);
    unpatch->click();
    CHECK(outs(devices, b).empty());
}

// The application's own stack can outlive the manager: its steps then do nothing
static void stackOutlivesTheHistory()
{
    QUndoStack stack;
    {
        dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
        Context context(devices, QStringLiteral("DeviceManagerTest"));
        context.history.setStack(&stack);
        OscPage page(context);
        page.add();
        DmxPage dmx(context);
        dmx.findChild<QPushButton *>(QStringLiteral("add"))->click();
        CHECK(stack.count() == 2);
    }
    while (stack.canUndo()) stack.undo();
    stack.redo();
}

// One undo for the application: the steps go on its stack, and the manager no longer answers the keys itself
static void applicationUndo()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    QUndoStack application;
    CHECK(context.history.ownsStack());
    context.history.setStack(&application);
    CHECK(!context.history.ownsStack() && &context.history.stack() == &application);
    OscPage page(context);
    page.show();
    page.add();
    CHECK(application.count() == 1 && countOf(devices, Kind::Osc) == 1);
    application.undo();
    CHECK(countOf(devices, Kind::Osc) == 0);
    application.redo();
    CHECK(countOf(devices, Kind::Osc) == 1);
    context.history.setStack(nullptr);
    CHECK(context.history.ownsStack());
}

// A refresh that comes while a page is made (making it asks for the ports, and a system may let the events run) leaves one page, not two
static void nestedPage()
{
    struct Page : ListPage {
        int signatureNow = 0, made = 0;
        bool nest = false;
        explicit Page(Context &c) : ListPage(c, std::nullopt, QString()) {}
        std::vector<Row> list() const override { return {Row{1, QStringLiteral("One"), {}, false, false}, Row{2, QStringLiteral("Two"), {}, false, false}}; }
        quint64 create() override { return 0; }
        void destroy(quint64) override {}
        QString signature(quint64) const override { return QString::number(signatureNow); }
        QWidget *inspect(quint64) override
        {
            ++made;
            if (nest) { nest = false; ++signatureNow; refresh(); } // what is asked changed under it, and the refresh comes inside
            return new QLabel(QStringLiteral("page"));
        }
    };
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    Page page(context);
    page.resize(600, 400);
    page.show();
    page.refresh();
    page.select(1);
    settle();
    page.nest = true;
    page.select(2);
    pump([] { return false; }, 100);
    settle();
    int shown = 0;
    for (auto *scroll : page.findChildren<QScrollArea *>()) shown += scroll->isVisible();
    CHECK(shown == 1 && page.made >= 3);
}

// The timecode outputs without a clock (a host with its own): the Timecode devices are listed, what drives one is said and keeps it from being
// removed, and an output is one step to undo
static void timecodeOutputsPage()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    const quint64 id = devices.add(Kind::Timecode);
    TimecodeOutputsPage page(context);
    page.drivenBy = [id](quint64 d) { return d == id ? QStringLiteral("Layer Clock") : QString(); };
    page.resize(900, 500);
    page.show();
    page.refresh();
    auto *list = page.findChild<QListWidget *>();
    CHECK(list && list->count() == 1);
    list->setCurrentRow(0);
    CHECK(page.findChild<QLabel *>(QStringLiteral("drivenBy")) && page.findChild<QLabel *>(QStringLiteral("drivenBy"))->text() == "Layer Clock");
    const Endpoint port = ports::virtualMidi(QStringLiteral("TcOutTest Midi"));
    page.setOutput(id, port, true);
    const Device *d = devices.find(id);
    int out = 0;
    for (const Patch &p : d->patches) out += p.direction == Direction::Out;
    CHECK(out == 1 && context.history.stack().count() == 1);
    context.history.stack().undo();
    d = devices.find(id);
    out = 0;
    for (const Patch &p : d->patches) out += p.direction == Direction::Out;
    CHECK(out == 0);
    auto *remove = page.findChild<QPushButton *>(QStringLiteral("remove"));
    CHECK(remove && !remove->isEnabled()); // driven: not removed from here
}

// The DMX page of a host that sends its own DMX (no sender): the outputs are the devices', an edit goes to them, one step undoes it, what
// changes them is shown, and the two network inputs are there and tell a host when they change
static void dmxPageWithoutSender()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    DmxPage page(context);
    page.resize(1000, 700);
    page.show();
    auto *list = page.findChild<QListWidget *>(QStringLiteral("dmxOutputs"));
    auto *add = page.findChild<QPushButton *>(QStringLiteral("add"));
    auto *rate = page.findChild<QSpinBox *>(QStringLiteral("dmxOutputRate"));
    CHECK(list && add && rate);
    if (!(list && add && rate)) return;
    CHECK(list->count() == 0);

    add->click();
    CHECK(devices.dmxOutputs().size() == 1 && list->count() == 1 && !devices.dmxOutputs()[0].enabled);
    CHECK(devices.dmxOutputs()[0].sourceName == "DeviceManagerTest" && context.history.stack().count() == 1);
    CHECK(devices.dmxOutputs()[0].name == "DMX 1"); // no protocol in the name: the output can change it
    rate->setValue(30);
    CHECK(devices.dmxOutputs()[0].rate == 30);

    // One step each: the rate goes back, then the output
    context.history.stack().undo();
    CHECK(devices.dmxOutputs().size() == 1 && devices.dmxOutputs()[0].rate != 30 && list->count() == 1);
    context.history.stack().undo();
    CHECK(devices.dmxOutputs().empty() && list->count() == 0);
    context.history.stack().redo();
    CHECK(devices.dmxOutputs().size() == 1 && list->count() == 1);

    // Whoever changes them (a project loaded): the list follows, and it is not a step
    const int steps = context.history.stack().count();
    devices.setDmxOutputs({});
    CHECK(list->count() == 0 && context.history.stack().count() == steps);
    pxs::dmx::Output loaded;
    loaded.protocol = pxs::dmx::Protocol::Sacn;
    loaded.id = 7;
    loaded.name = "Loaded";
    devices.setDmxOutputs({loaded});
    CHECK(list->count() == 1 && list->item(0)->text() == "Loaded");
    page.selectOutput(7);
    CHECK(list->currentRow() == 0);
    // A name still being typed is its own output's, not the one added meanwhile (a button need not take the keyboard)
    auto *name = page.findChild<QLineEdit *>(QStringLiteral("name"));
    page.activateWindow();
    QApplication::processEvents();
    page.selectOutput(7); // the window active, its first list took the selection
    name->setFocus();
    CHECK(name->hasFocus() && list->currentRow() == 0);
    name->selectAll();
    QTest::keyClicks(name, QStringLiteral("Front"));
    add->click();
    name->clearFocus();
    CHECK(devices.dmxOutputs().size() == 2 && devices.dmxOutputs()[0].name == "Front" && devices.dmxOutputs()[1].name == "DMX 1");
    // A name chosen is kept, whatever it says
    loaded.name = "Art-Net 1";
    page.setOutputs({loaded});
    CHECK(devices.dmxOutputs()[0].name == "Art-Net 1");
    // The inputs: Art-Net and sACN, off until they are switched on
    auto *inputs = page.findChild<QListWidget *>(QStringLiteral("dmxInputs"));
    CHECK(inputs && inputs->count() == 2 && page.inputs().size() == 2);
    QSignalSpy edited(&page, &DmxPage::inputsEdited);
    auto set = page.inputs();
    set[0].enabled = false;
    page.setInputs(set);
    CHECK(edited.size() == 1 && !page.inputs()[0].enabled);

    // The view follows the selection; Output shows what the host says it sends, on the protocol's own universe (Art-Net's from 0)
    pxs::dmx::Output sending;
    sending.id = 7;
    sending.name = "Node";
    page.setOutputs({sending});
    page.sent = [](quint64 output, int universe) {
        QByteArray levels(512, 0);
        levels[0] = levels[1] = char(200);
        return output == 7 && universe == 0 ? levels : QByteArray();
    };
    page.selectOutput(7);
    auto *grid = page.findChild<pxs::dmx::ChannelGrid *>();
    auto *asOutput = page.findChild<QPushButton *>(QStringLiteral("dmxViewOutput"));
    auto *asInput = page.findChild<QPushButton *>(QStringLiteral("dmxViewInput"));
    auto *asBoth = page.findChild<QPushButton *>(QStringLiteral("dmxViewBoth"));
    CHECK(grid && asOutput && asInput && asBoth);
    if (!(grid && asOutput && asInput && asBoth)) return;
    pump([&] { return grid->activeCount() == 2; }, 1000);
    CHECK(asOutput->isChecked() && grid->activeCount() == 2);
    asInput->click();
    CHECK(grid->activeCount() == 0);
    asBoth->click();
    CHECK(grid->activeCount() == 2); // the inputs are off: nothing held adds to it
}

// The DMX outputs: a list and the settings of the selected one; each edit is told with what it did, and a run of edits of one setting merges
static void dmxOutputs()
{
    using namespace pxs::dmx;
    DmxOutputs outputs;
    outputs.setDefaultSourceName(QStringLiteral("Test console"));
    QWidget side, form;
    outputs.side()->setParent(&side);
    outputs.form()->setParent(&form);
    form.resize(500, 600);
    form.show();
    const auto in = [&](auto *type, const char *name) { return (outputs.side()->findChild<std::remove_pointer_t<decltype(type)> *>(name)
                                                              ? outputs.side()->findChild<std::remove_pointer_t<decltype(type)> *>(name)
                                                              : outputs.form()->findChild<std::remove_pointer_t<decltype(type)> *>(name)); };
    auto *list = in((QListWidget *)nullptr, "dmxOutputs");
    auto *add = in((QPushButton *)nullptr, "add");
    auto *remove = in((QPushButton *)nullptr, "remove");
    auto *off = in((QPushButton *)nullptr, "stopDmxOutputs");
    auto *protocol = in((QComboBox *)nullptr, "dmxOutputProtocol");
    auto *mode = in((QComboBox *)nullptr, "dmxOutputMode");
    auto *addresses = in((QLineEdit *)nullptr, "dmxOutputAddresses");
    auto *port = in((QSpinBox *)nullptr, "dmxOutputPort");
    auto *rate = in((QSpinBox *)nullptr, "dmxOutputRate");
    auto *priority = in((QSpinBox *)nullptr, "dmxOutputPriority");
    auto *sourceName = in((QLineEdit *)nullptr, "dmxOutputSourceName");
    auto *transmission = in((QComboBox *)nullptr, "dmxOutputTransmission");
    auto *problem = in((QLabel *)nullptr, "dmxOutputProblem");
    auto *on = in((QCheckBox *)nullptr, "dmxOutputOn");
    auto *name = in((QLineEdit *)nullptr, "name");
    CHECK(list && add && remove && off && protocol && mode && addresses && port && rate && priority && sourceName && transmission && problem && on && name);
    if (!(list && add && remove && off && protocol && mode && addresses && port && rate && priority && sourceName && transmission && problem && on && name))
        return;
    QSignalSpy changed(&outputs, &DmxOutputs::outputsChanged);

    // Nothing to edit yet
    CHECK(list->count() == 0 && !protocol->isVisibleTo(&form));

    // A new output: off, Art-Net, its own id and the application's source name, told to the application
    add->click();
    CHECK(changed.size() == 1 && list->count() == 1);
    QList<Output> latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest.size() == 1 && !latest[0].enabled && latest[0].protocol == Protocol::ArtNet && latest[0].id == 1 && latest[0].sourceName == "Test console");
    CHECK(changed.last().at(1).toString() == "New DMX Output");
    CHECK(protocol->isVisibleTo(&form) && !addresses->isVisibleTo(&form) && !priority->isVisibleTo(&form) && !sourceName->isVisibleTo(&form));

    // Unicast shows its addresses, and says it needs one
    mode->setCurrentIndex(1);
    emit mode->activated(1);
    CHECK(addresses->isVisibleTo(&form) && problem->isVisibleTo(&form) && problem->text().contains("Unicast"));
    addresses->setText("2.0.0.10, 2.0.0.11 ; 2.0.0.12");
    emit addresses->editingFinished();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].delivery == Delivery::Unicast && latest[0].destinations == std::vector<std::string>({"2.0.0.10", "2.0.0.11", "2.0.0.12"}));
    CHECK(!problem->isVisibleTo(&form));
    addresses->setText("not an address");
    emit addresses->editingFinished();
    CHECK(problem->isVisibleTo(&form) && problem->text().contains("IPv4"));

    // sACN: its own settings, the rate limit of the protocol
    protocol->setCurrentIndex(1);
    emit protocol->activated(1);
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].protocol == Protocol::Sacn);
    CHECK(priority->isVisibleTo(&form) && sourceName->isVisibleTo(&form) && rate->maximum() == 120);
    priority->setValue(150);
    rate->setValue(100);
    port->setValue(5570);
    transmission->setCurrentIndex(1);
    emit transmission->activated(1);
    sourceName->setText("Theatre A");
    emit sourceName->editingFinished();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].priority == 150 && latest[0].rate == 100 && latest[0].port == 5570 && latest[0].transmission == Transmission::Partial &&
          latest[0].sourceName == "Theatre A");
    // Back to Art-Net: the rate is held to its limit
    protocol->setCurrentIndex(0);
    emit protocol->activated(0);
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].protocol == Protocol::ArtNet && latest[0].rate == 44 && rate->maximum() == 44);

    // On, and a name; a run of edits of one setting carries its field (an undo step merges them)
    on->setChecked(true);
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].enabled);
    name->setText("Stage nodes");
    emit name->editingFinished();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest[0].name == "Stage nodes");
    rate->setValue(30);
    CHECK(changed.last().at(2).toString() == "rate");

    // What the output is doing, as the application's sender says it
    quint64 packets = 0;
    outputs.setStateSource([&](quint64) {
        OutputState s;
        s.level = OutputState::Level::Ok;
        s.packets = packets;
        return s;
    });
    packets = 42;
    outputs.setOutputs(latest); // the application hands them back
    CHECK(list->item(0)->data(Qt::UserRole + 2).toString().contains("Sending · 42 packets"));
    outputs.setStateSource([](quint64) {
        OutputState s;
        s.level = OutputState::Level::Error;
        s.error = "Cannot send from 10.0.0.9";
        return s;
    });
    outputs.setOutputs(latest);
    CHECK(list->item(0)->data(Qt::UserRole + 2).toString().contains("Error: Cannot send"));

    // Several outputs; all off; delete
    add->click();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest.size() == 2 && latest[1].id == 2 && !latest[1].enabled);
    off->click();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(!latest[0].enabled && changed.last().at(1).toString() == "DMX Outputs Off");
    remove->click();
    latest = qvariant_cast<QList<Output>>(changed.last().at(0));
    CHECK(latest.size() == 1 && latest[0].id == 1 && changed.last().at(1).toString() == "Delete DMX Output");

    // setOutputs does not tell the application back
    const int told = int(changed.size());
    outputs.setOutputs({});
    CHECK(changed.size() == told && list->count() == 0);
}

// Reconnecting moves this device only; the others are taken along when asked, and the port left empty goes
static void relink()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    std::vector<std::vector<uint8_t>> sent;
    context.router.sentMidi = [&](const QString &, const std::vector<uint8_t> &m) { sent.push_back(m); };
    Device device;
    device.kind = Kind::Midi;
    device.name = "Notes";
    device.patches = {Patch{devices.addEndpoint(ports::virtualMidi(QStringLiteral("DeviceManagerTest Notes"))), Direction::Out, 1, 1, 1}};
    const quint64 id = devices.add(device);
    const auto r = context.router.sendMidi(id, {{0x92, 60, 100}, {0x92, 61, 100}, {0x82, 61, 0}});
    if (!r.sent) { // no MIDI system here (a CI container): it is said
        CHECK(!r.problem.isEmpty() && sent.empty());
        return;
    }
    context.router.setMuted(Kind::Midi, true);
    CHECK(sent.size() == 4 && sent.back() == (std::vector<uint8_t>{0x82, 60, 0}));
}

// One send, every output: two receivers get it over UDP; muted, nothing leaves
static void fanOut()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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
        std::vector<Heard> messages;
        CHECK(decodeHeard(s->receiveDatagram().data(), messages) && !messages.empty() &&
              messages.front().address == QStringLiteral("/fan"));
        while (s->hasPendingDatagrams()) s->receiveDatagram();
    }
    context.router.setMuted(Kind::Osc, true);
    CHECK(context.router.sendOsc(id, QStringLiteral("/fan"), 1).sent == 0);
    pump([&] { return first.hasPendingDatagrams(); }, 200);
    CHECK(!first.hasPendingDatagrams());

    // The devices' own send takes the same way: every output, and nothing while the kind is muted
    CHECK(!devices.send(id, QStringLiteral("/value"), 0.25));
    context.router.setMuted(Kind::Osc, false);
    pump([&] { return devices.send(id, QStringLiteral("/value"), 0.75); });
    for (QUdpSocket *s : {&first, &second}) {
        pump([s] { return s->hasPendingDatagrams(); });
        CHECK(s->hasPendingDatagrams());
        while (s->hasPendingDatagrams()) s->receiveDatagram();
    }
    devices.setMuted(Kind::Osc, true);
    CHECK(context.router.muted(Kind::Osc) && !devices.send(id, QStringLiteral("/value"), 0.1, true));
    devices.setMuted(Kind::Osc, false);
}

// A MIDI device with no connection left can be connected again, and removing it leaves no port behind
static void midiConnections()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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
            if (!armed || e->type() != QEvent::ChildAdded || !qobject_cast<QLabel *>(static_cast<QChildEvent *>(e)->child())) return false;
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
        connections->add(); // nothing more to add without a MIDI system
        pump([] { return false; }, 400);
        CHECK(connections->findChildren<QWidget *>("connection").size() == int(outs(devices, id, std::string(which) == "outputs" ? Direction::Out : Direction::In).size()));
    }
    qApp->removeEventFilter(&spin);
}

// The MIDI ports as boxes: each switches its port on or off, and the popup stays while the lines are made again
static void midiPortBoxes()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    devices.setApplicationMidi(QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    MidiPage page(context);
    page.resize(900, 600);
    page.show();
    page.add();
    const quint64 id = page.current();
    for (const Patch &p : outs(devices, id)) CHECK(ports::disconnect(devices, id, p));
    pump([] { return false; }, 300);
    auto *out = page.findChild<Connections *>("outputs");
    auto *button = out->findChild<QPushButton *>("midiPorts");
    CHECK(button && button->text().startsWith(QStringLiteral("Off")));
    CHECK(out->findChild<QPushButton *>("addConnection")->isHidden());
    button->click();
    auto *popup = button->findChild<QFrame *>("portsPopup");
    const QList<QCheckBox *> boxes = popup->findChildren<QCheckBox *>("portBox");
    CHECK(!boxes.empty());
    const int steps = context.history.stack().index();
    boxes.last()->setChecked(true); // a virtual port: there on any machine
    pump([] { return false; }, 300);
    CHECK(boxes.last()->isChecked() && outs(devices, id).size() == 1);
    CHECK(context.history.stack().index() == steps + 1);
    CHECK(popup->isVisible() && out->findChildren<QWidget *>("connection").size() == 1);
    CHECK(!button->text().startsWith(QStringLiteral("Off")));
    boxes.last()->setChecked(false);
    pump([] { return false; }, 300);
    CHECK(outs(devices, id).empty() && everyPatchHasItsPort(devices));
    CHECK(button->text().startsWith(QStringLiteral("Off")));
    popup->close();
}

// Muting stops what is sent, not only what the screen says; and a removed clock leaves nothing for the next one
static void oscQuery()
{
    pxs::core::app::Options appOptions;
    appOptions.announce = false;
    pxs::App host("Fake", appOptions);
    pxs::core::tree::Tree &tree = host.tree();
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
    // A value that holds other nodes is still a value (pxs-core's tree.h): a text with a switch under it, a colour in one message
    // above its channels
    std::string mask = "none";
    auto words = std::make_unique<pxs::core::tree::Parameter>("mask", "Mask", pxs::core::tree::Parameter::Type::Text);
    words->bind([&] { return pxs::core::Value(mask); }, [&](const pxs::core::Value &v) { mask = v.text(); });
    tree.add("/mix/mask", std::move(words));
    bool inverted = false;
    auto invert = std::make_unique<pxs::core::tree::Parameter>("invert", "Invert", pxs::core::tree::Parameter::Type::Bool);
    invert->bind([&] { return pxs::core::Value(inverted); }, [&](const pxs::core::Value &v) { inverted = v.number().value_or(0.0) != 0.0; });
    tree.add("/mix/mask/invert", std::move(invert));
    double tint[3] = {1, 0, 0};
    auto &whole = tree.add("/mix/tint");
    whole.type = "fff";
    whole.access = 3;
    whole.extendedType = {"color.rgb.r", "color.rgb.g", "color.rgb.b"};
    const pxs::core::tree::ArgRange unit{pxs::core::Value(0.0), pxs::core::Value(1.0), {}, {}};
    whole.range.assign(3, unit); // copied: GCC 12 takes a moved one for uninitialized
    whole.get = [&] { return pxs::core::ValueList{pxs::core::Value(tint[0]), pxs::core::Value(tint[1]), pxs::core::Value(tint[2])}; };
    whole.set = [&](const pxs::core::ValueList &v) {
        for (std::size_t k = 0; k < 3 && k < v.size(); ++k) tint[k] = v[k].number().value_or(0.0);
        return true;
    };
    for (int k = 0; k < 3; ++k) {
        const std::string channel(1, "rgb"[k]);
        auto part = std::make_unique<pxs::core::tree::Parameter>(channel, channel, pxs::core::tree::Parameter::Type::Float);
        part->range(0, 1).extendedType("color.rgb." + channel).bind([&tint, k] { return pxs::core::Value(tint[k]); },
                                                                     [&tint, k](const pxs::core::Value &v) { tint[k] = v.number().value_or(0.0); });
        tree.add("/mix/tint/" + channel, std::move(part));
    }
    // After the others in the tree's order: more rows than the page is high, with any font, so that the tree can scroll
    std::vector<double> others(60, 0.0);
    for (std::size_t k = 0; k < others.size(); ++k) {
        auto other = std::make_unique<pxs::core::tree::Parameter>("n" + std::to_string(k), "n", pxs::core::tree::Parameter::Type::Float);
        other->range(0, 1).bind([&others, k] { return pxs::core::Value(others[k]); },
                                [&others, k](const pxs::core::Value &v) { others[k] = v.number().value_or(0.0); });
        tree.add("/other/n" + std::to_string(k), std::move(other));
    }
    CHECK(host.serve());

    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    QStringList wrote;
    context.remoteWrote = [&](const QString &, const QString &path, const QJsonArray &) { wrote << path; };
    OscQueryPage page(context);
    page.resize(900, 600);
    page.show();
    const quint64 id = page.addServer(QStringLiteral("127.0.0.1:%1").arg(host.httpPort()));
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
    // A text and a colour that hold other nodes are edited in their own rows
    pump([&] { return view->editorAt(QStringLiteral("/mix/mask")) && view->editorAt(QStringLiteral("/mix/tint")); });
    auto *maskRow = view->editorAt(QStringLiteral("/mix/mask"));
    auto *field = maskRow ? maskRow->findChild<pxs::widgets::TextField *>() : nullptr;
    CHECK(field);
    if (field) emit field->committed(QStringLiteral("circle"));
    pump([&] { return mask == "circle"; });
    CHECK(mask == "circle");
    auto *tintRow = view->editorAt(QStringLiteral("/mix/tint"));
    auto *tintPicker = tintRow ? tintRow->findChild<ColorPicker *>() : nullptr;
    CHECK(tintPicker);
    CHECK(tintRow && !tintRow->findChild<SliderField *>(QString(), Qt::FindDirectChildrenOnly));
    if (tintPicker) emit tintPicker->colorEdited(QColor(0, 255, 0));
    pump([&] { return tint[1] > 0.99 && tint[0] < 0.01; });
    CHECK(tint[1] > 0.99 && tint[0] < 0.01);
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

// What the rest of the application writes to a server shows on its page, though a server that is polled tells nothing of it
static void writtenElsewhere()
{
    double level = 0;
    int asked = 0; // how many times the value alone was
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &level, &asked] {
            if (!socket->peek(8192).contains("\r\n\r\n")) return;
            const auto request = socket->readAll();
            const QByteArray value = "[" + QByteArray::number(level) + "]";
            asked += request.contains("?VALUE");
            const QByteArray body =
                request.contains("HOST_INFO") ? QByteArray(R"({"NAME":"Polled","OSC_PORT":9,"EXTENSIONS":{}})")
                : request.contains("VALUE")
                    ? "{\"VALUE\":" + value + "}"
                    : R"({"FULL_PATH":"/","CONTENTS":{"level":{"FULL_PATH":"/level","ACCESS":3,"TYPE":"f","RANGE":[{"MIN":0,"MAX":1}],"VALUE":)" +
                          value + "}}}";
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
    Context context(devices, QStringLiteral("DeviceManagerTest"));
    OscQueryPage page(context);
    page.resize(900, 600);
    page.show();
    const quint64 id = page.addServer(QStringLiteral("127.0.0.1:%1").arg(server.serverPort()));
    page.refresh();
    page.select(id);
    settle();
    auto *view = page.findChild<OscQueryView *>();
    CHECK(view);
    if (!view) return;
    pump([&] { return view->editorAt(QStringLiteral("/level")) != nullptr; });
    auto *row = view->editorAt(QStringLiteral("/level"));
    auto *slider = row ? row->findChild<SliderField *>() : nullptr;
    CHECK(slider);
    if (!slider) return;
    const auto client = devices.queryClient(devices.find(id)->patches.front().endpoint);
    const auto write = [&](double value) { // between two polls: none under way tells it
        const int before = asked;
        pump([&] { return asked >= before + 2; });
        pump([] { return false; }, 100); // its answer has come, the next is not asked yet
        level = value;                   // what the server has once it is written
        CHECK(client && client->write(QStringLiteral("/level"), {pxs::core::Value(value)}));
    };
    write(0.75);
    pump([&] { return slider->value() > 0.7; }, 1500);
    CHECK(slider->value() > 0.7);
    // Nor while the page is hidden
    client->listen(QStringLiteral("/level")); // a rule reads it too
    view->hide();
    write(0.25);
    view->show();
    pump([&] { return slider->value() < 0.3; }, 1500);
    CHECK(slider->value() < 0.3);
}

// The rail: Alt-click mutes a kind and again unmutes it, and the page says so
static void manager()
{
    dev::Devices devices(pxs::testing::testLoop(), QStringLiteral("DeviceManagerTest"));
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
    // A Command-click does it too: the key Qt calls Control on a Mac
    QMouseEvent command(QEvent::MouseButtonPress, QPointF(at), rail.mapToGlobal(QPointF(at)), Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    QApplication::sendEvent(&rail, &command);
    CHECK(context.router.muted(Kind::Osc) && rail.off(0));
}

// The Log's filters: a protocol is hidden and shown by its button, as it was; its gear only opens the settings
static void logFilters()
{
    pxs::devices::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context context(devices, QStringLiteral("DmTest"));
    EventLog log;
    LogPage page(context, log);
    auto *osc = page.findChild<QPushButton *>(QStringLiteral("filter%1").arg(int(EventLog::OscIn)));
    auto *gear = page.findChild<QPushButton *>(QStringLiteral("filterGear%1").arg(int(EventLog::OscIn)));
    CHECK(osc && gear && osc->isChecked());
    osc->click();
    CHECK(!osc->isChecked() && !log.wants(EventLog::OscIn) && !log.wants(EventLog::OscOut) && log.wants(EventLog::MidiIn));
    osc->click();
    CHECK(log.wants(EventLog::OscIn) && log.wants(EventLog::OscOut));
    auto *out = page.findChild<QPushButton *>(QStringLiteral("filterOut%1").arg(int(EventLog::OscIn)));
    CHECK(out && out->isChecked());
    out->click(); // Out alone hidden: still on, and kept so across a switch off and on
    CHECK(osc->isChecked() && !log.wants(EventLog::OscOut) && log.wants(EventLog::OscIn));
    osc->click();
    CHECK(!out->isChecked());
    osc->click();
    CHECK(log.wants(EventLog::OscIn) && !log.wants(EventLog::OscOut));
    gear->click();
    auto *popup = page.findChild<QFrame *>(QStringLiteral("filterPopup"));
    CHECK(popup && !log.wants(EventLog::OscOut)); // the settings switch nothing
    popup->close();
}

// The lines and the rows: the same message twice is two lines, a hidden channel is not recorded, and the rows follow the ring by adding at the
// end and removing at the start, without ever starting over
static void logRows()
{
    EventLog log(8);
    for (int k = 0; k < 8; ++k) log.append(EventLog::OscOut, QStringLiteral("/same"), {}, 1000);
    CHECK(log.entries().size() == 8);
    log.setWanted(EventLog::Keyboard, false);
    const quint64 before = log.generation();
    log.append(EventLog::Keyboard, QStringLiteral("Space = 1"), {}, 1000);
    CHECK(log.generation() == before);
    LogModel model;
    CHECK(model.update(log.entries()) && model.rowCount() == 8);
    int inserted = 0, removed = 0, resets = 0;
    QObject::connect(&model, &QAbstractItemModel::rowsInserted, &model, [&](const QModelIndex &, int a, int b) { inserted += b - a + 1; });
    QObject::connect(&model, &QAbstractItemModel::rowsRemoved, &model, [&](const QModelIndex &, int a, int b) { removed += b - a + 1; });
    QObject::connect(&model, &QAbstractItemModel::modelReset, &model, [&] { ++resets; });
    log.append(EventLog::OscOut, QStringLiteral("/same"), {}, 1100);
    log.append(EventLog::OscIn, QStringLiteral("/new"), {}, 1200);
    CHECK(model.update(log.entries()) && inserted == 2 && removed == 2 && model.rowCount() == 8);
    CHECK(model.data(model.index(6, 2), Qt::DisplayRole).toString() == QLatin1String("/same"));
    CHECK(model.data(model.index(7, 2), Qt::DisplayRole).toString() == QLatin1String("/new"));
    log.clear();
    model.update(log.entries());
    CHECK(model.rowCount() == 0 && resets == 0);
}

// Read further up while messages come: the line at the top stays there as the oldest ones leave, until it leaves too
static void logReadWhileItRuns()
{
    pxs::devices::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context context(devices, QStringLiteral("DmTest"));
    EventLog log(200);
    LogPage page(context, log);
    page.resize(700, 300);
    page.show();
    auto *view = page.findChild<QTableView *>();
    CHECK(view);
    if (!view) return;
    int said = 0;
    const auto say = [&](int lines) {
        for (int i = 0; i < lines; ++i) log.append(EventLog::OscIn, QStringLiteral("line %1").arg(++said));
        page.refresh();
    };
    const auto top = [&] { return view->model()->index(view->rowAt(0), view->model()->columnCount() - 1).data().toString(); };
    const auto last = [&] { return view->verticalScrollBar()->value() == view->verticalScrollBar()->maximum(); };
    say(200);
    CHECK(last());
    say(10); // the ring is full: the end is followed
    CHECK(last());
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum() / 2);
    const QString read = top();
    CHECK(!last() && read.startsWith(QLatin1String("line ")));
    say(20);
    CHECK(top() == read && !last());
    say(190); // it has left: the oldest line there is
    CHECK(top() == QStringLiteral("line %1").arg(said - 199) && !last());
}

// The page leaves the ports that work alone when another one appears: a note held on them is not cut
static void aPortMoreClosesNoOther()
{
#ifdef Q_OS_LINUX
    if (!QFile::exists(QStringLiteral("/dev/snd/seq"))) return;
#endif
    if (!pxs::midi::available() || !pxs::midi::virtualPorts()) return;
    pxs::devices::Devices devices(pxs::testing::testLoop(), QStringLiteral("DmTest"));
    Context context(devices, QStringLiteral("DmTest"));
    auto endpoint = *pxs::core::device::defaultEndpoint(Kind::Midi);
    endpoint.midiPort = "pxs-absent";
    CHECK(devices.addEndpoint(endpoint));
    Manager manager(context);
    int changes = 0;
    QObject::connect(&devices, &pxs::devices::Devices::changed, &manager, [&] { ++changes; });
    pxs::midi::Output another;
    std::string error;
    CHECK(another.openVirtual("pxs-another " + std::to_string(QCoreApplication::applicationPid()), &error));
    QTest::qWait(2600);
    CHECK(changes == 0);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DeviceManagerTest"));
    oscPorts();
    hostAndPort();
    relink();
    fanOut();
    midiConnections();
    midiPortBoxes();
    midiNestedRefresh();
    heldNotes();
    nestedPage();
    dmxOutputs();
    dmxPageWithoutSender();
    timecodeOutputsPage();
    addresses();
    fixtures();
    portsPage();
    applicationUndo();
    stackOutlivesTheHistory();
    oscQuery();
    writtenElsewhere();
    manager();
    std::printf(failures ? "%d failure(s)\n" : "devicemanager: ok\n", failures);
    logFilters();
    logRows();
    logReadWhileItRuns();
    aPortMoreClosesNoOther();
    return failures ? 1 : 0;
}
