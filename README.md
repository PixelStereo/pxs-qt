# pxs-qt

**Put a Qt application on the network in a few lines of C++20.**

Expose your widgets over OSC and OSCQuery, drive DMX, MIDI and timecode, and get the panels a show application needs:
a device manager, a timeline editor, presets, mappings and filters. pxs-qt is the Qt face of
[pxs-core](https://github.com/PixelStereo/pxs-core). It needs Qt 6.4 or later and runs on macOS, Linux and Windows.

## Expose two widgets

Link `pxs::app`, `pxs::bind` and `pxs::widgets`: this is the whole program. Send an OSC float to `/mix/level` or a boolean to
`/mix/on`. OSCQuery clients can discover the app, read its tree, listen to its changes and drive it.

```cpp
// A Qt application that every other one can see and drive over OSC and OSCQuery: two widgets, exposed by their address.
#include <pxs/App.h>
#include <pxs/Bind.h>

#include <SliderField.h>

#include <QApplication>
#include <QCheckBox>
#include <QVBoxLayout>
#include <QWidget>

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    pxs::App app("Lights");
    pxs::SliderField level;
    level.setRange(0, 1);
    QCheckBox on("On");
    pxs::bindNumber(app.tree(), "/mix/level", &level);
    pxs::bindToggle(app.tree(), "/mix/on", &on);
    app.serve();
    QWidget window;
    auto *column = new QVBoxLayout(&window);
    column->addWidget(&level);
    column->addWidget(&on);
    window.show();
    return qt.exec();
}
```

[lights.cpp](examples/lights.cpp) goes further, as a short tour: the pxs look, a fold box, names that bring their value back
with a click, the pxs slider, dial, colour chip and XY pad, presets recalled with a fade and an oscillator. A lamp drawn on screen
follows the values, moved by hand or by a message; it sends no DMX. Build `pxs_example_lights` with the tests, and drive it from
a terminal with the OSC port its window shows:

```bash
oscsend localhost <port> /lamp/level f 0.3
```

Three more examples:

- [gallery.cpp](examples/gallery.cpp) shows every shared widget (`pxs::coreui`: knobs, sliders, ranges, pads, piano, steps, meters,
  curves, colours…) on six pages, light or dark, and a seventh with the fields that are Qt's.
- [timecoder.cpp](examples/timecoder.cpp) generates MIDI timecode on a virtual port and LTC on the audio output chosen, run,
  paused and rewound by hand or over OSC and OSCQuery. MTC needs a build with MIDI (`-DPXS_CORE_BUILD_RTMIDI=ON`, or an RtMidi
  of your own).
- [devices.cpp](examples/devices.cpp) is the Device Manager as an application, one line for each standard page
  (`pxs::devicemanager::pages`): OSC, OSCQuery, MIDI, DMX outputs and fixtures, timecode, audio, ports and a log, with discovery,
  undo and saved state. An application takes the pages it wants and adds its own. ATC over NDI or OMT is not in it (it needs
  pxs-av).

`timecoder` and `devices` need Qt Multimedia.

[scripts/build_examples.sh](scripts/build_examples.sh) builds the four into `build/examples`, with MIDI (macOS and Linux):

```bash
scripts/build_examples.sh             # build them
scripts/build_examples.sh run devices # build, then run one: lights, gallery, timecoder or devices
```

## Animate a value

A parameter can also be declared without a widget. The core's frames run only while something moves.

```cpp
#include <pxs/App.h>

#include <QCoreApplication>

int main(int argc, char **argv)
{
    QCoreApplication qt(argc, argv);
    pxs::App app("Lights");
    app.core().number("/mix/level", 0.5, 0, 1);
    app.core().oscillate("/mix/level", 4, 0.2, 0.8);
    app.serve();
    return qt.exec();
}
```

## Add it to your project

Pin a commit of `main` that passed CI, as a submodule:

```sh
git submodule add https://github.com/PixelStereo/pxs-qt.git third_party/pxs-qt
git submodule update --init --recursive
```

```cmake
add_subdirectory(third_party/pxs-qt EXCLUDE_FROM_ALL)
target_link_libraries(MyApp PRIVATE pxs::app pxs::bind pxs::widgets)
```

Every module is its own target: link only what the application needs. ATC over NDI or OMT also needs
[pxs-av](https://github.com/PixelStereo/pxs-av), added first:

```cmake
add_subdirectory(third_party/pxs-av EXCLUDE_FROM_ALL)
add_subdirectory(third_party/pxs-qt EXCLUDE_FROM_ALL)
target_link_libraries(MyApp PRIVATE pxs::atc)
```

## Guides

Use [pxs-core](https://github.com/PixelStereo/pxs-core) alone for an application without Qt, or
[pxs-flutter](https://github.com/PixelStereo/pxs-flutter) for Flutter.

| Guide | What it covers |
|---|---|
| [docs/architecture.md](docs/architecture.md) | the contract: parameter, action, signal; mapping; presets; which protocols belong here |
| [docs/parameters.md](docs/parameters.md) | declaring a parameter |
| [docs/oscquery.md](docs/oscquery.md) | what the server answers, the WebSocket, the attributes, who can reach it |
| [docs/conventions.md](docs/conventions.md) | how the applications are named, built, packaged and released |
| [pxs-core's guides](https://github.com/PixelStereo/pxs-core#guides) | the protocols, the address space, devices and timecode |

## Targets

### Application and network

| Target | Header | What it does |
|---|---|---|
| `pxs::app` | `pxs/App.h`, `pxs/LoopPump.h` | pxs-core's application (parameters, animations, presets, project file, OSC, OSCQuery, mDNS) run by Qt's loop |
| `pxs::tree` | `pxs/Parameter.h` | what a module links to declare parameters in pxs-core's address space |
| `pxs::params` | `pxs/Parameter.h`, `pxs/ChangeFeed.h` | how a parameter is declared (type, range, unit, default) and how the others are told it changed |
| `pxs::bind` | `pxs/Bind.h` | an interface's own widgets as parameters and actions |
| `pxs::convert` | `pxs/Convert.h` | Qt types to pxs-core's and back: `QVariant`, `QString`, `QJson`, OSC messages |
| `pxs::oscclient` | `pxs/Client.h`, `pxs/RemoteSource.h` | OSCQuery devices: find them, read their tree, follow their values, write to them |
| `pxs::controls` | `pxs/Server.h`, `pxs/ControlsPage.h` | a web page of controls (free grid, pages, edit mode, SVG widgets) and the server behind it |

### Devices, DMX, MIDI and timecode

| Target | Header | What it does |
|---|---|---|
| `pxs::devices` | `pxs/Devices.h` | the devices an application drives: OSCQuery, plain OSC, DMX fixtures on 8 or 16 bits, MIDI; ids kept across launches, JSON |
| `pxs::devicesview` | `pxs/DeviceManagerWindow.h`, `pxs/DeviceTargetMenu.h` | the Device Manager window and the menus of targets and sources |
| `pxs::devicemanager` | `pxs/devicemanager/Manager.h` | the device manager: one page per kind (OSC, OSCQuery, MIDI, DMX outputs and inputs, fixtures, ports, and the host's own), with undo |
| `pxs::devicemanager_media` | `pxs/devicemanager/MediaPages.h` | the Timecode and Audio pages: MTC on MIDI ports, LTC on audio outputs. Needs Qt Multimedia and `pxs-core::audio` |
| `pxs::atc` | `pxs/devicemanager/AtcOutputs.h` | ATC over NDI and OMT as outputs of those clocks. Needs `pxs::devicemanager_media` and pxs-av |
| `pxs::timecode` | `pxs/TimecodeOutputs.h` | named timecode outputs, patched to MIDI (MTC), audio (LTC) or video (ATC) |
| `pxs::midi` | `pxs/Midi.h` | MIDI messages as events (parse, build, learn), the ports and the inputs |
| `pxs::dmx` | `pxs/Dmx.h` | the names of pxs-core's Art-Net and sACN frames, for Qt |
| `pxs::dmxnet` | `pxs/DmxNet.h` | a monitor of every source (HTP, LTP, sACN priority) and a transmitter that recognises its own frames |
| `pxs::dmxout` | `pxs/DmxOut.h` | the names of pxs-core's DMX outputs and of the thread that streams them, for Qt |
| `pxs::dmxview` | `pxs/ChannelGrid.h`, `pxs/LevelControl.h` | the 512-channel grid of a universe, to edit or to watch |

### Shows: sequences, presets, mappings and curves

| Target | Header | What it does |
|---|---|---|
| `pxs::sequence` | `pxs/Sequencer.h`, `pxs/BeatClock.h` | cue lists and the musical clock, with the application's change feed |
| `pxs::sequenceview` | `pxs/SequenceView.h` | the cue list on screen: GO, GO BACK, Stop, one row per step |
| `pxs::presetview` | `pxs/PresetView.h` | presets to capture, edit, lock and recall |
| `pxs::interaction` | `Interactions.h` | a value driven from outside (key, MIDI, OSC, signal, audio) through a chain of filters |
| `pxs::filterview` | `pxs/FilterEditor.h` | the filter chain of a signal, one card per filter |
| `pxs::curveview` | `pxs/CurveLane.h`, `pxs/AdsrCurve.h` | the keys of an animation track and the ADSR envelope |
| `pxs::timelineview` | `pxs/TimelineEditor.h` | the timeline editor: transport, ruler, one row per track |
| `pxs::animview` | `pxs/AnimationBinder.h` | a right-click menu to animate any number on screen |

### Widgets and theme

| Target | Header | What it does |
|---|---|---|
| `pxs::widgets` | `SliderField.h`, `ColorPicker.h`, `Fields.h` | number fields, colour picker, XY pad, text, MIDI message, time tag and binary data |
| `pxs::remoteview` | `pxs/NodeEditor.h`, `pxs/ArgumentsEditor.h` | the widgets of an OSCQuery node, for every type tag it can announce |
| `pxs::effectsview` | `pxs/EffectsView.h` | a chain of effects the application hosts, with their fields and response curves |
| `pxs::theme` | `pxs/Theme.h`, `pxs/ThemeColors.h` | colour tokens, the dark palettes and the shared style sheet |

Media transport (OMT, NDI, capture) stays out of pxs-qt: it belongs to the applications that draw or play.

## What you can rely on

- **The address space has no Qt in it.** The tree, the protocols and the models are pxs-core's; `pxs::convert` is the
  bridge at the edges.
- **One thread owns the tree.** An application run by `pxs::App` does everything on the GUI thread, and nothing polls:
  at rest it sleeps until a packet or one of its own timers.
- **CI on three systems.** The tests run on Linux, macOS and Windows, and on Linux with Qt 6.4. Further jobs build with
  `-Wshadow -Wconversion -Wsign-conversion` as errors, run the suite under AddressSanitizer and
  UndefinedBehaviorSanitizer, and check the format of the changed lines.

## Building and testing

```sh
git clone --recurse-submodules https://github.com/PixelStereo/pxs-qt.git
cd pxs-qt
cmake -S . -B build
cmake --build build
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

Options: `PXS_BUILD_TESTS` and `PXS_WARNINGS` (on when top-level), `PXS_WERROR` and `PXS_STRICT` (off).

## Versions

pxs-qt is before 1.0: the API changes without compatibility layers. Applications pin a commit of `main`. A change of
what an application must write is listed under **Breaking** in [CHANGELOG.md](CHANGELOG.md), with what to write instead.

## License

GNU Affero General Public License, version 3 ([LICENSE](LICENSE)).

### Running a saved project without Qt

Keep the model and native callbacks in pxs-core. The Qt front end can save an App project with
`app.core().save(path)`. For scalar projects, build the standalone runner directly from the submodule.

```sh
cmake -S third_party/pxs-core -B build-core -DCMAKE_BUILD_TYPE=Release
cmake --build build-core --target pxs-headless
./build-core/pxs-headless project third_party/pxs-core/examples/lights.json --local
```

See [the core project format and native entry points](third_party/pxs-core/docs/network.md#starting-an-app-project-without-a-ui)
for supported values and application-specific behavior.
