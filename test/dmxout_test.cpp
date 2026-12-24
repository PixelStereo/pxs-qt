#include "DmxBytes.h"
#include "pxs/DmxOut.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QThread>
#include <QUdpSocket>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <functional>
#include <map>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

// The CPU time this process has used (std::clock() is the wall time on Windows)
static double processCpuSeconds()
{
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto seconds = [](const FILETIME &t) { return double((std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) * 1e-7; };
    return seconds(kernel) + seconds(user);
#else
    return double(std::clock()) / CLOCKS_PER_SEC;
#endif
}


using namespace pxs::dmx;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

// The datagrams a socket gets, until there are `enough` of them or `ms` went by
static QList<QByteArray> listen(QUdpSocket &socket, int ms, int enough = 1)
{
    QList<QByteArray> got;
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms && got.size() < enough)
        if (socket.waitForReadyRead(20))
            while (socket.hasPendingDatagrams()) got << socket.receiveDatagram().data();
    return got;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // The defaults suit each protocol; what is not valid is said
    {
        const Output art = Output::defaults(Protocol::ArtNet), sacn = Output::defaults(Protocol::Sacn);
        CHECK(art.effectivePort() == 6454 && sacn.effectivePort() == 5568);
        // Universes are numbered from 1 in the application; the protocol's numbering is only on the wire
        CHECK(art.wireUniverse(1) == 0 && art.wireUniverse(32768) == 32767 && art.firstWireUniverse() == 0);
        CHECK(sacn.wireUniverse(1) == 1 && sacn.wireUniverse(63999) == 63999 && sacn.firstWireUniverse() == 1);
        CHECK(art.validate().isEmpty() && sacn.validate().isEmpty());
        Output o = art;
        o.rate = 60;
        CHECK(!o.validate().isEmpty()); // Art-Net stops at 44
        o = sacn;
        o.rate = 100;
        CHECK(o.validate().isEmpty() && o.maxRate() == 120); // sACN does not
        o.rate = 121;
        CHECK(!o.validate().isEmpty());
        o = art;
        o.delivery = Delivery::Unicast;
        CHECK(!o.validate().isEmpty()); // no address
        o.destinations = {"192.168.1.20", "nope"};
        CHECK(o.validate().contains("nope"));
        o.destinations = {"192.168.1.20"};
        CHECK(o.validate().isEmpty());
        o.interfaceAddress = "not an address";
        CHECK(!o.validate().isEmpty());
        o = sacn;
        o.priority = 201;
        CHECK(!o.validate().isEmpty());
    }

    // JSON round trip, and what is missing takes the protocol's default
    {
        Output o = Output::defaults(Protocol::Sacn);
        o.id = 7;
        o.name = "Stage";
        o.enabled = false;
        o.delivery = Delivery::Unicast;
        o.destinations = {"10.0.0.5", "10.0.0.6"};
        o.interfaceAddress = "10.0.0.2";
        o.port = 5570;
        o.rate = 30;
        o.priority = 150;
        o.sourceName = "Console";
        o.transmission = Transmission::Partial;
        CHECK(Output::fromJson(o.toJson()) == o);
        const Output art = Output::fromJson(QJsonObject{{"protocol", "artnet"}});
        CHECK(art.delivery == Delivery::Group && art.rate == 40 && art.priority == 100);
        CHECK(Output::fromJson(QJsonObject{{"rate", 500}, {"priority", 900}}).rate == 44);
        CHECK(Output::fromJson(QJsonObject{{"protocol", "sacn"}, {"rate", 500}}).rate == 120);
    }

    // Routing: each (output, application universe) goes to the output's own universe, numbered as its protocol numbers it
    {
        Output a = Output::defaults(Protocol::ArtNet), b = Output::defaults(Protocol::Sacn);
        a.id = 1;
        b.id = 2;
        Output off = a;
        off.id = 3;
        off.enabled = false;
        const AppUniverses frame{{{1, 1}, QByteArray(512, 1)}, {{1, 5}, QByteArray(512, 5)}, {{2, 3}, QByteArray(512, 3)},
                                 {{2, 4}, QByteArray(512, 4)}, {{3, 1}, QByteArray(512, 9)}, {{1, 40000}, QByteArray(512, 7)}};
        const Universes wire = toWire(frame, {a, b, off});
        CHECK(wire.size() == 4); // the disabled output is left out; Art-Net's universe 40000 is past its last one
        CHECK(wire.at({1, 0})[0] == 1 && wire.at({1, 4})[0] == 5);
        CHECK(wire.at({2, 3})[0] == 3 && wire.at({2, 4})[0] == 4);
        CHECK(!wire.count({3, 0}) && !wire.count({1, 39999}));
    }

    // The sender: Art-Net unicast to the loopback, at its rate, with its own sequence; partial frames; state
    {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o = Output::defaults(Protocol::ArtNet);
        o.id = 1;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = receiver.localPort();
        o.rate = 20;
        Sender sender;
        sender.follow({o});
        QByteArray levels(512, 0);
        levels[0] = char(200);
        sender.submit({{{1, 0}, levels}, {{1, 1}, levels}, {{2, 0}, levels}}); // output 2 is not ours: nothing for it
        const QList<QByteArray> got = listen(receiver, 600, 1000);             // the whole time: the rate is what is looked at
        CHECK(got.size() >= 8 && got.size() <= 30);                            // about 20 per second and universe, two universes
        int universe0 = 0, universe1 = 0;
        quint8 last = 0;
        bool ordered = true;
        for (const QByteArray &packet : got) {
            Frame f;
            CHECK(decodeFrame(packet, false, f) && f.length == 512 && quint8(f.values[0]) == 200);
            if (f.universe == 0) {
                ++universe0;
                if (last && f.sequence != quint8(last % 255 + 1)) ordered = false;
                last = f.sequence;
            }
            if (f.universe == 1) ++universe1;
        }
        CHECK(universe0 > 2 && universe1 > 2 && ordered); // a sequence of its own for each universe, 1..255
        // Packets are counted once they have left: the last one may be here before it is
        for (int i = 0; i < 200 && sender.state(1).packets < quint64(got.size()); ++i) QThread::msleep(5);
        CHECK(sender.state(1).level == OutputState::Ok && sender.state(1).packets >= quint64(got.size()));
        CHECK(sender.state(2).level == OutputState::Off);

        // Partial: only the channels handed over, in an even number
        o.transmission = Transmission::Partial;
        sender.follow({o});
        sender.submit({{{1, 0}, QByteArray(11, 5)}});
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        while (receiver.hasPendingDatagrams()) receiver.receiveDatagram(); // what was in flight
        const QList<QByteArray> partial = listen(receiver, 600, 2);
        CHECK(!partial.isEmpty());
        for (const QByteArray &packet : partial) {
            Frame f;
            CHECK(decodeFrame(packet, false, f) && f.length == 12 && f.universe == 0); // 11 rounded up to an even 12
        }
        // A bad output is an error, not a crash
        Output bad = o;
        bad.rate = 99;
        sender.follow({bad});
        for (int i = 0; i < 200 && sender.state(1).level != OutputState::Error; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(sender.state(1).level == OutputState::Error && !sender.state(1).text.isEmpty());
        sender.stop();
    }

    // sACN: the identity, the per-channel priorities of the channels that are ours, and the end of the stream
    {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o = Output::defaults(Protocol::Sacn);
        o.id = 5;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = receiver.localPort();
        o.rate = 10;
        o.priority = 120;
        o.sourceName = "Test console";
        Sender sender;
        const QUuid cid = QUuid::createUuid();
        sender.setCid(cid);
        CHECK(sender.cid() == cid);
        sender.follow({o});
        QByteArray levels(512, 0), ours(512, 0);
        levels[2] = char(99);
        ours[2] = 1; // channel 3 is ours, the others are not
        sender.submit({{{5, 4}, levels}}, {{{5, 4}, ours}});
        const QList<QByteArray> got = listen(receiver, 1500, 8);
        int levelsSeen = 0, prioritiesSeen = 0;
        for (const QByteArray &packet : got) {
            if (packet.size() > 125 && quint8(packet[125]) == 0xDD) {
                ++prioritiesSeen;
                CHECK(quint8(packet[126 + 2]) == 120 && quint8(packet[126 + 3]) == 0); // ours at the priority, the rest at 0
                continue;
            }
            Frame f;
            CHECK(decodeFrame(packet, true, f) && f.universe == 4 && f.priority == 120 && f.name == "Test console" &&
                  f.cid == toBytes(cid.toRfc4122()));
            CHECK(!f.terminated && quint8(f.values[2]) == 99);
            ++levelsSeen;
        }
        CHECK(levelsSeen >= 3 && prioritiesSeen >= 1);
        // Switched off: the stream is ended (three terminated frames), not just left to time out
        while (receiver.hasPendingDatagrams()) receiver.receiveDatagram();
        sender.follow({});
        const QList<QByteArray> end = listen(receiver, 600, 3);
        int terminated = 0;
        for (const QByteArray &packet : end) {
            Frame f;
            if (decodeFrame(packet, true, f) && f.terminated) ++terminated;
        }
        CHECK(terminated >= 3);
        sender.stop();
    }

    // A universe that is no longer sent on an output that stays: its stream is ended, the others go on, and it can come back
    {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o = Output::defaults(Protocol::Sacn);
        o.id = 8;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = receiver.localPort();
        const QByteArray levels(channelCount, char(99));
        Sender sender;
        sender.follow({o});
        struct Seen { int live = 0, ended = 0, liveAfterEnd = 0; };
        const auto hear = [&](const std::function<bool(std::map<int, Seen> &)> &enough) {
            std::map<int, Seen> seen;
            QElapsedTimer t;
            for (t.start(); !enough(seen) && t.elapsed() < 3000;)
                for (const QByteArray &packet : listen(receiver, 50, 1)) {
                    Frame f;
                    if (!decodeFrame(packet, true, f) || f.startCode) continue;
                    Seen &u = seen[f.universe];
                    if (f.terminated) ++u.ended;
                    else ++(u.ended ? u.liveAfterEnd : u.live);
                }
            return seen;
        };
        sender.submit({{{8, 1}, levels}, {{8, 2}, levels}});
        auto seen = hear([](auto &s) { return s[1].live > 1 && s[2].live > 1; });
        CHECK(seen[1].live > 1 && seen[2].live > 1 && !seen[1].ended && !seen[2].ended);
        sender.submit({{{8, 1}, levels}});
        seen = hear([](auto &s) { return s[2].ended >= 3 && s[1].live > 5; });
        CHECK(seen[2].ended == 3 && !seen[2].liveAfterEnd && !seen[1].ended && seen[1].live > 5);
        sender.submit({{{8, 1}, levels}, {{8, 2}, levels}});
        seen = hear([](auto &s) { return s[2].live > 1; });
        CHECK(seen[2].live > 1 && !seen[2].ended);
        sender.stop();
    }

    // An sACN output that has nothing to send yet waits; it does not spin on the priorities it has not got
    {
        Output o = Output::defaults(Protocol::Sacn);
        o.id = 7;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = 46467;
        Sender sender;
        sender.follow({o});
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const double from = processCpuSeconds();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const double cpu = processCpuSeconds() - from;
        CHECK(cpu < 0.1); // it was the whole 0.3 s while it spun
        sender.stop();
    }

    // A new identity set while the stream runs is the one that goes out, and the one that is known as ours
    {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o = Output::defaults(Protocol::Sacn);
        o.id = 6;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = receiver.localPort();
        o.rate = 20;
        Sender sender;
        QByteArray levels(512, 0);
        sender.follow({o});
        sender.submit({{{6, 1}, levels}}, {});
        CHECK(!listen(receiver, 1500, 1).isEmpty()); // the stream runs, with the identity it was born with
        const QUuid later = QUuid::createUuid();
        sender.setCid(later);
        while (receiver.hasPendingDatagrams()) receiver.receiveDatagram();
        const QList<QByteArray> got = listen(receiver, 1500, 6);
        // The change is picked up by the next frame the thread builds: one that was already built (or on its way) with the old identity may
        // still arrive first. From the first frame with the new one, every frame has it, and none goes back.
        int seen = 0;
        bool changed = false;
        for (const QByteArray &packet : got) {
            Frame f;
            if (decodeFrame(packet, true, f) && !f.terminated && f.universe == 1) {
                if (f.cid == toBytes(later.toRfc4122())) {
                    changed = true;
                    ++seen;
                } else {
                    CHECK(!changed); // the old identity after the new one: it went back
                }
            }
        }
        CHECK(changed && seen >= 3);
        sender.stop();
    }

#ifndef _WIN32
    // An output that cannot be opened (no descriptor is left here; in a show, its network card is not there yet) starts once it can be
    {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o = Output::defaults(Protocol::ArtNet);
        o.id = 8;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.interfaceAddress = "127.0.0.1";
        o.port = receiver.localPort();
        rlimit usual{};
        CHECK(getrlimit(RLIMIT_NOFILE, &usual) == 0);
        rlimit none = usual;
        none.rlim_cur = 0;
        CHECK(setrlimit(RLIMIT_NOFILE, &none) == 0);
        Sender sender;
        sender.follow({o});
        sender.submit({{{8, 0}, QByteArray(512, 1)}}, {});
        for (int k = 0; k < 100 && sender.state(8).level != OutputState::Error; ++k) QThread::msleep(10);
        CHECK(sender.state(8).level == OutputState::Error && !sender.state(8).text.isEmpty());
        CHECK(setrlimit(RLIMIT_NOFILE, &usual) == 0);
        CHECK(!listen(receiver, 5000).isEmpty());
        for (int k = 0; k < 100 && sender.state(8).level != OutputState::Ok; ++k) QThread::msleep(10);
        CHECK(sender.state(8).level == OutputState::Ok && sender.state(8).sourcePort != 0);
    }
#endif

    if (failures) return 1;
    std::printf("dmxout passed\n");
    return 0;
}
