#include <algorithm>
#include "pxs/Midi.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QThread>
#include <atomic>
#include <cmath>
#include <cstdio>
#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <functional>

#endif

using namespace pxs;
using namespace pxs::interaction;

using namespace pxs::midi;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)
// Opened, or the failure told
#define CHECK_OPEN(opened) [&] { const bool ok_ = (opened); CHECK(ok_); return ok_; }()
static bool near(double a, double b) { return std::abs(a - b) < 1e-3; }

#ifdef Q_OS_MACOS
// Runs `inside` from the next turn of the main run loop: RtMidi turns it while a port opens, which is when the application's
// queued calls and timers come in
static void duringNextOpen(std::function<void()> inside, const std::function<void()> &open)
{
    CFRunLoopSourceContext context{};
    context.info = &inside;
    context.perform = [](void *info) { (*static_cast<std::function<void()> *>(info))(); };
    CFRunLoopSourceRef source = CFRunLoopSourceCreate(nullptr, 0, &context);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    CFRunLoopSourceSignal(source);
    open();
    CFRunLoopSourceInvalidate(source);
    CFRelease(source);
}
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // What is built is read back
    {
        const auto cc = controlChange(3, 7, 1.0);
        InteractionEvent e;
        CHECK(parse(cc.data(), cc.size(), e) && e.source == InteractionSource::Midi && e.channel == 3 &&
              e.message == MidiMessageKind::ControlChange && e.number == 7 && near(e.value, 1.0));
        const auto on = noteOn(16, 60, 64 / 127.0);
        CHECK(parse(on.data(), on.size(), e) && e.channel == 16 && e.message == MidiMessageKind::Note && e.number == 60 &&
              near(e.value, 64 / 127.0));
        const auto off = noteOff(1, 60);
        CHECK(parse(off.data(), off.size(), e) && e.message == MidiMessageKind::Note && e.value == 0.0);
        const auto bend = pitchBend(2, 0.5);
        CHECK(parse(bend.data(), bend.size(), e) && e.message == MidiMessageKind::PitchBend && near(e.value, 0.5));
        const auto program = programChange(1, 12);
        CHECK(parse(program.data(), program.size(), e) && e.message == MidiMessageKind::ProgramChange && e.number == 12 && e.value == 1.0);
    }

    // A note on at velocity 0 is an off; out-of-range arguments are held within MIDI's
    {
        const uint8_t quiet[] = {0x90, 60, 0};
        InteractionEvent e;
        CHECK(parse(quiet, 3, e) && e.value == 0.0);
        const auto high = controlChange(99, 500, 5.0);
        CHECK(high[0] == 0xBF && high[1] == 127 && high[2] == 127);
    }

    // A value that is not a number is 0, one beyond the range is held (what is sent never leaves MIDI's range)
    {
        const double nan = std::nan(""), inf = HUGE_VAL;
        CHECK(controlChange(1, 7, nan)[2] == 0 && controlChange(1, 7, inf)[2] == 127 && controlChange(1, 7, -inf)[2] == 0);
        CHECK(pitchBend(1, nan)[1] == 0 && pitchBend(1, nan)[2] == 0 && pitchBend(1, inf)[1] == 127 && pitchBend(1, inf)[2] == 127);
    }

    // Not DMX-like noise: clock, SysEx, aftertouch, short messages
    {
        InteractionEvent e;
        const uint8_t clock[] = {0xF8}, sysex[] = {0xF0, 0x7F, 0xF7}, touch[] = {0xD0, 5}, shortCc[] = {0xB0, 7};
        CHECK(!parse(clock, 1, e) && !parse(sysex, 3, e) && !parse(touch, 2, e) && !parse(shortCc, 2, e) && !parse(nullptr, 0, e));
    }

    // Learn: the interaction listens for what came in, and matches it
    {
        InteractionEvent e;
        e.port = "Pad";
        const auto cc = controlChange(2, 21, 0.25);
        CHECK(parse(cc.data(), cc.size(), e));
        Interaction it = Interaction::made(InteractionSource::Osc);
        learn(it, e);
        CHECK(it.source == InteractionSource::Midi && it.midiPort == "Pad" && it.midiChannel == 2 && it.midiNumber == 21);
        CHECK(it.matches(e));
        e.number = 22;
        CHECK(!it.matches(e));
    }

    // Without a backend (or without a port) the lists are empty and the inputs open nothing; with one they just work
    {
        setClientName("pxs-test");
        Inputs inputs;
        int heard = 0;
        inputs.setCallback([&](const InteractionEvent &) { ++heard; });
        CHECK(!inputs.wanted());
        inputs.setWanted(true);
        CHECK(inputs.wanted());
        if (!available()) CHECK(inputs.open().isEmpty() && inputNames().empty() && outputNames().empty());
        inputs.setWanted(false);
        CHECK(!inputs.wanted() && inputs.open().isEmpty());
        Output out;
        std::string err;
        if (!available()) CHECK(!out.open({}, &err) && !err.empty());
    }

    // The application's own ports: one per name, shared, never listed as a port of the machine, gone with the last holder; what another
    // program sends to the virtual input reaches every listener
    bool sequencer = true;
#ifdef Q_OS_LINUX
    sequencer = QFile::exists(QStringLiteral("/dev/snd/seq")); // no ALSA sequencer in CI containers
#endif
    if (available() && virtualPorts() && sequencer) {
        const std::string outName = QStringLiteral("pxs-test %1 Midi Out").arg(QCoreApplication::applicationPid()).toStdString();
        const std::string inName = QStringLiteral("pxs-test %1 Midi In").arg(QCoreApplication::applicationPid()).toStdString();
        std::string err;
        auto first = virtualOutput(outName, &err);
        auto second = virtualOutput(outName, &err);
        CHECK(first && first == second && first->name() == outName);
        std::atomic<int> learned{0};
        Inputs inputs;
        inputs.setCallback([&](const InteractionEvent &event) {
            Interaction binding = Interaction::made(InteractionSource::Osc);
            learn(binding, event);
            if (binding.midiPort == inName && binding.midiChannel == 1 && binding.midiNumber == 21 && binding.matches(event)) ++learned;
        });
        inputs.setWanted(true);
        auto in = virtualInput(inName, &err);
        CHECK(in && in == virtualInput(inName, &err) && in->name() == inName);
        if (!in || !first) return 1;
        CHECK(isOwnPort(outName) && isOwnPort(inName) && !isOwnPort("Someone else's port"));
        const auto listed = [](const std::vector<std::string> &names, const std::string &name) {
            return std::find(names.begin(), names.end(), name) != names.end();
        };
        CHECK(!listed(inputNames(), outName) && !listed(outputNames(), inName));
        inputs.rescan();
        CHECK(inputs.open().contains(QString::fromStdString(inName)) && !inputs.open().contains(QString::fromStdString(outName)));

        std::atomic<int> heard{0}, alsoHeard{0};
        const int token = in->listen([&](const uint8_t *msg, size_t len) {
            if (len == 3 && (msg[0] & 0xF0) == 0xB0 && msg[1] == 21) ++heard;
        });
        in->listen([&](const uint8_t *, size_t) { ++alsoHeard; });
        Output other; // another program, sending to our input by its name
        if (CHECK_OPEN(other.open(inName, &err))) {
            other.send(controlChange(1, 21, 0.5));
            QElapsedTimer t;
            t.start();
            while ((heard == 0 || alsoHeard == 0 || learned == 0) && t.elapsed() < 3000) QThread::msleep(10);
            CHECK(heard == 1 && alsoHeard >= 1 && learned == 1);
            inputs.setWanted(false);
            in->stop(token);
            other.send(controlChange(1, 21, 0.75));
            t.restart();
            while (alsoHeard < 2 && t.elapsed() < 3000) QThread::msleep(10);
            CHECK(heard == 1 && alsoHeard >= 2 && learned == 1);
        }
        first.reset();
        second.reset();
        in.reset();
        CHECK(!isOwnPort(outName) && !isOwnPort(inName));

#ifdef Q_OS_MACOS
        // A call that comes back while a port opens neither hangs nor leaves a second port of that name
        {
            std::shared_ptr<SharedInput> inner, outer;
            duringNextOpen([&] { inner = virtualInput(inName, &err); }, [&] { outer = virtualInput(inName, &err); });
            CHECK(inner && inner == outer && isOwnPort(inName));
            inner.reset();
            outer.reset();
            CHECK(!isOwnPort(inName));
        }
        {
            std::shared_ptr<Output> inner, outer;
            duringNextOpen([&] { inner = virtualOutput(outName, &err); }, [&] { outer = virtualOutput(outName, &err); });
            CHECK(inner && inner == outer && isOwnPort(outName));
            inner.reset();
            outer.reset();
            CHECK(!isOwnPort(outName));
        }
        {
            bool inputsEnumerated = false;
            std::shared_ptr<Output> outer;
            duringNextOpen([&] { openVirtualInputs(); inputsEnumerated = true; }, [&] { outer = virtualOutput(outName, &err); });
            CHECK(inputsEnumerated && outer);
        }
#endif
    }

    if (failures) return 1;
    std::printf("midi passed%s\n", available() ? " (with a MIDI backend)" : " (no MIDI backend)");
    return 0;
}
