// Every OSC type tag has a widget, and what is done to it arrives as that type: a device that only answers its tree, and listens in UDP.
#include <pxs/Client.h>
#include <pxs/LoopPump.h>
#include <pxs/NodeEditor.h>
#include <pxs/RemoteSource.h>
#include <pxs/SurfaceWidget.h>
#include <pxs/ValueFields.h>

#include <ColorPicker.h>
#include <Fields.h>
#include <pxs/Convert.h>
#include "OscHeard.h"
#include <pxs/core/osc/codec.h>

#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <cstdio>
#include <memory>

using namespace pxs;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

template <typename F> static bool pump(F done, int ms = 4000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

static const char *kTree = R"({"FULL_PATH": "/", "CONTENTS": {
 "level":  {"FULL_PATH": "/level",  "TYPE": "f", "ACCESS": 3, "VALUE": [0.5], "RANGE": [{"MIN": 0, "MAX": 1}]},
 "free":   {"FULL_PATH": "/free",   "TYPE": "i", "ACCESS": 3, "VALUE": [4]},
 "heat":   {"FULL_PATH": "/heat",   "TYPE": "f", "ACCESS": 1, "VALUE": [21.5]},
 "frames": {"FULL_PATH": "/frames", "TYPE": "i", "ACCESS": 1, "VALUE": [12345678]},
 "pitch":  {"FULL_PATH": "/pitch",  "TYPE": "f", "ACCESS": 3, "VALUE": [880], "DEFAULT_VALUE": [440]},
 "on":     {"FULL_PATH": "/on",     "TYPE": "T", "ACCESS": 3, "VALUE": [true]},
 "name":   {"FULL_PATH": "/name",   "TYPE": "s", "ACCESS": 3, "VALUE": ["a"]},
 "go":     {"FULL_PATH": "/go",     "TYPE": "N", "ACCESS": 2},
 "mode":   {"FULL_PATH": "/mode",   "TYPE": "i", "ACCESS": 3, "VALUE": [2], "RANGE": [{"VALS": [1, 2, 5]}]},
 "gain":   {"FULL_PATH": "/gain",   "TYPE": "f", "ACCESS": 3, "VALUE": [0.1], "RANGE": [{"VALS": [0.1, 0.25, 0.7]}]},
 "tint":   {"FULL_PATH": "/tint",   "TYPE": "r", "ACCESS": 3, "VALUE": ["#FF000080"]},
 "rgb":    {"FULL_PATH": "/rgb",    "TYPE": "fff", "ACCESS": 3, "VALUE": [0, 1, 0], "EXTENDED_TYPE": ["color.rgb.r", "color.rgb.g", "color.rgb.b"]},
 "point":  {"FULL_PATH": "/point",  "TYPE": "ff", "ACCESS": 3, "VALUE": [0, 0], "RANGE": [{"MIN": -1, "MAX": 1}, {"MIN": -1, "MAX": 1}]},
 "mixed":  {"FULL_PATH": "/mixed",  "TYPE": "sTi", "ACCESS": 3, "VALUE": ["x", false, 3]},
 "array":  {"FULL_PATH": "/array",  "TYPE": "[ff]", "ACCESS": 3, "VALUE": [[1, 2]]},
 "hollow": {"FULL_PATH": "/hollow", "TYPE": "[]", "ACCESS": 3, "VALUE": [[]]},
 "midi":   {"FULL_PATH": "/midi",   "TYPE": "m", "ACCESS": 3},
 "letter": {"FULL_PATH": "/letter", "TYPE": "c", "ACCESS": 3, "VALUE": ["a"]},
 "data":   {"FULL_PATH": "/data",   "TYPE": "b", "ACCESS": 3},
 "when":   {"FULL_PATH": "/when",   "TYPE": "t", "ACCESS": 3},
 "bang":   {"FULL_PATH": "/bang",   "TYPE": "Ni", "ACCESS": 3, "VALUE": [null, 7]},
 "ranged": {"FULL_PATH": "/ranged", "TYPE": "s[ff]i", "ACCESS": 3, "VALUE": ["a", [0.5, 5], 2],
            "RANGE": [null, [{"MIN": 0, "MAX": 1}, {"MIN": 0, "MAX": 10}], {"MIN": 0, "MAX": 5}]},
 "color":  {"FULL_PATH": "/color", "CONTENTS": {
   "r": {"FULL_PATH": "/color/r", "TYPE": "f", "ACCESS": 3, "VALUE": [1], "RANGE": [{"MIN": 0, "MAX": 1}], "EXTENDED_TYPE": ["color.rgb.r"]},
   "g": {"FULL_PATH": "/color/g", "TYPE": "f", "ACCESS": 3, "VALUE": [0], "RANGE": [{"MIN": 0, "MAX": 1}], "EXTENDED_TYPE": ["color.rgb.g"]},
   "b": {"FULL_PATH": "/color/b", "TYPE": "f", "ACCESS": 3, "VALUE": [0], "RANGE": [{"MIN": 0, "MAX": 1}], "EXTENDED_TYPE": ["color.rgb.b"]}}}
}})";

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    QUdpSocket osc;
    CHECK(osc.bind(QHostAddress::LocalHost, 0));
    QTcpServer http;
    CHECK(http.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&http, &QTcpServer::newConnection, [&] {
        while (QTcpSocket *s = http.nextPendingConnection()) {
            QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
                const QByteArray request = s->readAll();
                const QByteArray body = request.contains("HOST_INFO") ? QByteArray("{\"NAME\":\"Types\",\"OSC_PORT\":") + QByteArray::number(osc.localPort()) + "}"
                                                                      : QByteArray(kTree);
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        }
    });

    pxs::core::net::Loop loop; // the client's sockets are pxs-core's: Qt runs the loop
    pxs::LoopPump pumper(loop);
    pxs::oscquery::Client client(loop);
    client.open(QStringLiteral("127.0.0.1"), http.serverPort());
    CHECK(pump([&] { return client.tree().loaded(); }));
    pxs::oscquery::RemoteSource source(&client);

    QHash<QString, QJsonArray> told; // what the device sent back, in place of what the client holds
    const auto editorOf = [&](const QString &path) {
        const auto *node = client.tree().find(path.toStdString());
        const bool writable = node->access & 2;
        auto editor = std::make_unique<pxs::remoteview::NodeEditor>(
            source, *node,
            [&client, &told, path] {
                return told.contains(path) ? told.value(path) : convert::toJsonArray(client.tree().find(path.toStdString())->value);
            },
            writable ? std::function<void(const QJsonArray &)>(
                           [&client, path](const QJsonArray &v) { CHECK(client.write(path, convert::fromJsonArray(v))); })
                     : nullptr);
        return editor;
    };
    // The next message the device receives
    QByteArray packetSeen;
    const auto received = [&] {
        std::vector<Heard> messages;
        if (pump([&] { return osc.hasPendingDatagrams(); })) {
            QByteArray packet(int(osc.pendingDatagramSize()), Qt::Uninitialized);
            osc.readDatagram(packet.data(), packet.size());
            decodeHeard(packet, messages);
            packetSeen = packet;
        }
        return messages.empty() ? Heard() : messages.front();
    };
    // The message sent, read as the client reads what a device pushes (a binary OSC message over its WebSocket)
    const auto echo = [&](const QString &path) {
        std::vector<pxs::core::osc::Message> messages;
        CHECK(pxs::core::osc::decode(reinterpret_cast<const std::uint8_t *>(packetSeen.constData()),
                                     static_cast<std::size_t>(packetSeen.size()), messages) &&
              !messages.empty());
        if (!messages.empty()) told[path] = convert::toJsonArray(pxs::core::oscquery::fromMessage(messages.front()));
        return told.value(path);
    };
    const auto enter = [](QWidget *w) {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &press);
    };

    { // an array of nothing: no field, and no crash
        auto e = editorOf("/hollow");
        CHECK(e->findChildren<QDoubleSpinBox *>().isEmpty());
        e->refresh();
    }

    // Compact: the same values in one line each, for a row among many
    {
        const auto compactOf = [&](const QString &path) {
            const auto *node = client.tree().find(path.toStdString());
            return std::make_unique<pxs::remoteview::NodeEditor>(
                source, *node, [&client, path] { return convert::toJsonArray(client.tree().find(path.toStdString())->value); },
                [&client, path](const QJsonArray &v) { CHECK(client.write(path, convert::fromJsonArray(v))); }, nullptr, true);
        };
        auto level = compactOf("/level");
        auto *number = level->findChild<SliderField *>();
        CHECK(number && number->height() < SliderField().sizeHint().height() + 1);
        CHECK(!level->findChild<QPushButton *>()); // no reset button
        auto tint = compactOf("/tint"), rgb = compactOf("/rgb"), group = compactOf("/color/r");
        for (auto *e : {tint.get(), rgb.get(), group.get()})
            CHECK(e->findChild<ColorChip *>() && !e->findChild<ColorPicker *>());
        auto point = compactOf("/point");
        CHECK(!point->findChild<pxs::coreui::SurfaceWidget *>() && point->findChildren<SliderField *>().size() == 2);
        auto mode = compactOf("/mode");
        auto *combo = mode->findChild<QComboBox *>();
        CHECK(combo && !combo->hasFrame());
        if (auto *chip = rgb->findChild<ColorChip *>()) {
            QGuiApplication::clipboard()->setText(QStringLiteral("#0000FF"));
            CHECK(chip->paste());
            const auto m = received();
            CHECK(m.types == "fff" && m.args.value(2).toDouble() == 1.0 && m.args.value(1).toDouble() == 0.0);
            QGuiApplication::clipboard()->setText(QStringLiteral("#00FF00")); // the device as it was, for what follows
            CHECK(chip->paste());
            received();
        }
    }
    {
        auto e = editorOf("/level");
        auto *slider = e->findChild<SliderField *>();
        CHECK(slider);
        if (slider) emit slider->valueEdited(0.75);
        const auto m = received();
        CHECK(m.types == "f" && m.args.value(0).toDouble() == 0.75);
    }
    {
        auto e = editorOf("/free");
        auto *box = e->findChild<QDoubleSpinBox *>();
        CHECK(box);
        if (box) box->setValue(1000);
        const auto m = received();
        CHECK(m.types == "i" && m.args.value(0).toInt() == 1000);
    }
    { // no range announced: what is read is shown as it is, and a reset gives the device's own default
        const auto readout = [&](const QString &path) {
            auto e = editorOf(path);
            auto *label = e->findChild<QLabel *>(QStringLiteral("readout"));
            return label ? label->text() : QString();
        };
        CHECK(readout("/heat") == "21.5");
        CHECK(readout("/frames") == "12345678");
        auto e = editorOf("/pitch");
        auto *reset = e->findChild<QPushButton *>();
        CHECK(reset);
        if (reset) reset->click();
        const auto m = received();
        CHECK(m.types == "f" && m.args.value(0).toDouble() == 440);
        auto *box = e->findChild<QDoubleSpinBox *>();
        CHECK(box && box->value() == 440);
    }
    {
        auto e = editorOf("/on");
        auto *check = e->findChild<QCheckBox *>();
        CHECK(check && check->isChecked());
        if (check) check->setChecked(false);
        CHECK(received().types == "F");
    }
    {
        auto e = editorOf("/name");
        auto *field = e->findChild<pxs::widgets::TextField *>();
        CHECK(field && field->value() == "a");
        if (field) {
            field->setPlainText("two\nlines");
            enter(field);
        }
        const auto m = received();
        CHECK(m.types == "s" && m.args.value(0).toString() == "two\nlines");
    }
    {
        auto e = editorOf("/go");
        auto *button = e->findChild<QPushButton *>();
        CHECK(button);
        if (button) button->click();
        CHECK(received().address == "/go");
    }
    {
        auto e = editorOf("/mode");
        auto *combo = e->findChild<QComboBox *>();
        CHECK(combo && combo->count() == 3 && combo->currentIndex() == 1);
        if (combo) emit combo->activated(2);
        const auto m = received();
        CHECK(m.types == "i" && m.args.value(0).toInt() == 5);
    }
    { // the device says a choice back in single precision: 0.7 is still 0.7
        auto e = editorOf("/gain");
        auto *combo = e->findChild<QComboBox *>();
        CHECK(combo && combo->count() == 3 && combo->currentIndex() == 0);
        if (combo) emit combo->activated(2);
        CHECK(received().types == "f");
        echo("/gain");
        e->refresh();
        CHECK(combo && combo->currentIndex() == 2);
    }
    {
        auto e = editorOf("/tint");
        auto *picker = e->findChild<ColorPicker *>();
        CHECK(picker && picker->color() == QColor(255, 0, 0, 128));
        if (picker) emit picker->colorEdited(QColor(0, 0, 255, 255));
        const auto m = received();
        CHECK(m.types == "r" && quint32(m.args.value(0).toLongLong()) == 0x0000FFFFu);
        CHECK(echo("/tint").at(0).toDouble() == double(0x0000FFFFu));
        e->refresh();
        CHECK(picker && picker->color() == QColor(0, 0, 255));
    }
    {
        auto e = editorOf("/rgb");
        auto *picker = e->findChild<ColorPicker *>();
        CHECK(picker && !picker->hasAlpha() && picker->color() == QColor(0, 255, 0));
        if (picker) emit picker->colorEdited(QColor(255, 0, 0));
        const auto m = received();
        CHECK(m.types == "fff" && m.args.value(0).toDouble() == 1 && m.args.value(1).toDouble() == 0);
    }
    {
        auto e = editorOf("/point");
        auto *pad = e->findChild<pxs::coreui::SurfaceWidget *>();
        CHECK(pad);
        if (pad) {
            pad->resize(160, 160);
            const auto *xy = dynamic_cast<pxs::ui::XYPad *>(pad->controlAt({80, 80}));
            CHECK(xy && xy->x.value() == 0 && xy->y.value() == 0);
            if (xy) { // to the right edge, a quarter of the way up
                const pxs::ui::Rect r = xy->areaRect().inset(xy->inset);
                pad->surface().down({r.right(), r.bottom() - r.h / 4}, 1, pxs::ui::Surface::Device::Mouse);
                pad->surface().up({r.right(), r.bottom() - r.h / 4}, 1.1);
            }
        }
        const auto m = received();
        CHECK(m.types == "ff" && m.args.value(0).toDouble() == 1 && qAbs(m.args.value(1).toDouble() + 0.5) < 1e-6);
        CHECK(e->findChildren<SliderField *>().size() >= 2);
    }
    {
        auto e = editorOf("/mixed");
        auto *check = e->findChild<QCheckBox *>();
        CHECK(check);
        if (check) check->setChecked(true);
        const auto m = received();
        CHECK(m.types == "sTi" && m.args.value(0).toString() == "x" && m.args.value(2).toInt() == 3);
    }
    {
        auto e = editorOf("/array");
        const auto boxes = e->findChildren<QDoubleSpinBox *>();
        CHECK(boxes.size() == 2);
        if (boxes.size() == 2) boxes[1]->setValue(9);
        const auto m = received();
        CHECK(m.types == "[ff]" && m.args.value(1).toDouble() == 1 && m.args.value(2).toDouble() == 9);
        CHECK(convert::toJsonArray(client.tree().find("/array")->value) == QJsonArray({1, 9})); // kept without the brackets
        CHECK(echo("/array") == QJsonArray({1, 9}));
    }
    {
        auto e = editorOf("/midi");
        auto *field = e->findChild<pxs::widgets::MidiMessageField *>();
        CHECK(field);
        if (field) {
            field->setValue(0x00903C00u);
            emit field->edited(0x00903C7Fu);
        }
        const auto m = received();
        CHECK(m.types == "m" && quint32(m.args.value(0).toLongLong()) == 0x00903C7Fu);
        CHECK(echo("/midi").at(0).toDouble() == double(0x00903C7Fu));
        e->refresh();
        CHECK(field && field->value() == 0x00903C7Fu);
    }
    {
        auto e = editorOf("/letter");
        auto *field = e->findChild<pxs::widgets::TextField *>();
        CHECK(field && field->value() == "a");
        if (field) {
            field->setPlainText("az"); // one character: what was just typed
            CHECK(field->value() == "z");
            enter(field);
        }
        const auto m = received();
        CHECK(m.types == "c" && m.args.value(0).toLongLong() == qlonglong('z'));
        CHECK(echo("/letter") == QJsonArray({QStringLiteral("z")}));
        e->refresh();
        CHECK(field && field->value() == "z");
    }
    {
        auto e = editorOf("/data");
        auto *field = e->findChild<pxs::widgets::BlobField *>();
        CHECK(field);
        if (field) emit field->edited(QByteArray::fromHex("0aff12"));
        const auto m = received();
        CHECK(m.types == "b" && m.args.value(0).toByteArray() == QByteArray::fromHex("0aff12"));
        CHECK(echo("/data") == QJsonArray({QStringLiteral("0aff12")}));
        e->refresh();
        CHECK(field && field->value() == QByteArray::fromHex("0aff12"));
    }
    {
        auto e = editorOf("/when");
        auto *field = e->findChild<pxs::widgets::TimeTagField *>();
        CHECK(field && field->value() == pxs::widgets::TimeTagField::kImmediately);
        if (field) {
            const qint64 tag = qint64((quint64(0xE0000000u) << 32) | 0x80000000u); // a date after 2019, half a second
            field->setValue(tag);
            CHECK(field->value() == tag);
            emit field->edited(tag);
            const auto m = received();
            CHECK(m.types == "t" && m.args.value(0).toLongLong() == tag);
            CHECK(echo("/when").at(0).toInteger() == tag);
            e->refresh();
            CHECK(field->value() == tag);
        }
    }
    {
        auto e = editorOf("/bang"); // an impulse beside a number keeps its place
        auto *box = e->findChild<QDoubleSpinBox *>();
        CHECK(box);
        if (box) box->setValue(8);
        const auto m = received();
        CHECK(m.types == "Ni" && m.args.value(1).toInt() == 8);
        CHECK(echo("/bang").at(1).toInt() == 8);
    }

    {
        auto e = editorOf("/ranged"); // each member of an array keeps its own range, and what follows the array keeps its own too
        const auto sliders = e->findChildren<SliderField *>();
        CHECK(sliders.size() == 3);
        if (sliders.size() == 3) CHECK(sliders[0]->maximum() == 1 && sliders[1]->maximum() == 10 && sliders[2]->maximum() == 5);
    }
    {
        auto e = editorOf("/color/g"); // one channel of a colour published one node each: the whole colour
        auto *picker = e->findChild<ColorPicker *>();
        CHECK(picker && e->bound() == "/color" && picker->color() == QColor(255, 0, 0));
        if (picker) emit picker->colorEdited(QColor(0, 255, 255));
        QStringList wrote;
        for (int k = 0; k < 3; ++k) wrote << received().address;
        wrote.sort();
        CHECK(wrote == QStringList({"/color/b", "/color/g", "/color/r"}));
        CHECK(client.tree().find("/color/r")->value.at(0).number().value_or(9) == 0 &&
              client.tree().find("/color/b")->value.at(0).number().value_or(9) == 1);
    }

    std::printf(failures ? "%d failure(s)\n" : "remoteview: ok\n", failures);
    return failures ? 1 : 0;
}
