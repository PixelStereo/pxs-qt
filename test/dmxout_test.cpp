// What pxs-qt adds to pxs-core's DMX outputs: their JSON as Qt has it, and whose frame it is that a Qt socket heard. The outputs and what
// streams them are tested in pxs-core.
#include "DmxBytes.h"
#include "pxs/DmxOut.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QUdpSocket>
#include <cstdio>

using namespace pxs::dmx;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // JSON round trip; what is missing or is no output takes the defaults
    {
        Output o;
        o.protocol = Protocol::Sacn;
        o.id = 7;
        o.name = "Scène";
        o.delivery = Delivery::Unicast;
        o.destinations = {"10.0.0.5", "10.0.0.6"};
        o.rate = 100;
        const QJsonObject json = outputToJson(o);
        CHECK(json["name"].toString() == QStringLiteral("Scène") && json["protocol"].toString() == "sacn");
        CHECK(outputFromJson(json) == o);
        CHECK(outputFromJson({}) == Output{});
        CHECK(outputFromJson(QJsonObject{{"rate", 500}, {"priority", 900}}).rate == 44);
    }

    // Universe 1 of the application is Art-Net's 0 and sACN's 1; the frames heard are the sender's, and nobody else's
    for (const Protocol protocol : {Protocol::ArtNet, Protocol::Sacn}) {
        QUdpSocket receiver;
        CHECK(receiver.bind(QHostAddress::LocalHost, 0));
        Output o;
        o.protocol = protocol;
        o.id = 1;
        o.delivery = Delivery::Unicast;
        o.destinations = {"127.0.0.1"};
        o.port = receiver.localPort();
        Sender sender, other;
        sender.setOutputs({o});
        sender.submit({{{1, 1}, {200}}});
        bool heard = false, owned = false;
        QElapsedTimer clock;
        for (clock.start(); !owned && clock.elapsed() < 5000;) { // the sender knows its port a moment after its first frame may be here
            if (!receiver.waitForReadyRead(50)) continue;
            const QNetworkDatagram d = receiver.receiveDatagram();
            Frame f;
            CHECK(decodeFrame(d.data(), o.sacn(), f) && f.universe == (o.sacn() ? 1 : 0) && f.values[0] == 200);
            heard = true;
            owned = ownsFrame(sender, f, d.senderAddress(), quint16(d.senderPort()));
            CHECK(!ownsFrame(other, f, d.senderAddress(), quint16(d.senderPort())));
        }
        CHECK(heard && owned);
    }

    if (failures) return 1;
    std::printf("dmxout passed\n");
    return 0;
}
