# pxs-qt

**One address space, every protocol, one look.** The Qt library shared by the Pixel Stereo applications: NyxMap, ISFLab, Synop,
DMXPulse, AtemRemoteOSC, MpOsc and Krumb. Declare a parameter once, and it is on the network (OSC, OSCQuery), in the
interface, in the presets, under the mappings. Qt 6.4+, C++17, AGPL-3.0.

```cpp
pxs::core::tree::Tree tree;   // pxs-core: the address space has no Qt in it
auto opacity = std::make_unique<pxs::core::tree::Parameter>("opacity", "Opacity", pxs::core::tree::Parameter::Type::Float);
opacity->range(0, 1).bind(get, set);   // get: () -> pxs::core::Value, set: (const Value &) -> void
tree.add("/layer/1/opacity", std::move(opacity)).description = "How opaque the layer is";

pxs::OscService osc(&tree, "MyApp");
osc.start(0, 0);   // OSC over UDP, OSCQuery over HTTP and WebSocket, announced on the network (mDNS)
```

That is all it takes for any OSCQuery client to find the app, read its tree, listen to its changes and drive it.

## What is in the box

**Expose**

| Module | What it gives you |
|---|---|
| `pxs::params` | how a parameter is declared (type, range, unit, default) and how the others are told it changed |
| `pxs::tree` | the address space: nodes, parameters, **actions** (received, stateless) and **signals** (emitted, stateless), OSC applied to it, **presets by address** |
| `pxs::osc` | Qt-facing OSC API (and the WebSocket frames); implemented over [pxs-core](https://github.com/PixelStereo/pxs-core) |
| `pxs::oscquery` | OSCQuery server on the proposal's terms, with WebSocket `LISTEN`, `PATH_ADDED`/`REMOVED`/`CHANGED`, `EXTENDED_TYPE`, `UNIT`, mDNS |
| `pxs::convert` | the bridge between Qt types and pxs-core's (`QVariant` and `Value`, strings, JSON, OSC messages) |
| `pxs::oscclient` | the other way round: find devices, read their tree, follow their values, write to them |

**Control**

| Module | What it gives you |
|---|---|
| `pxs::interaction` | a value driven from outside (key, MIDI, OSC, signal, audio) through a chain of filters, with pick-up and an Action mode (NyxMap's Interaction panel, for everyone) |
| `pxs::midi` | MIDI messages as events (parse, build, **learn**), the ports, the inputs to listen to; bring your own RtMidi (`PXS_RTMIDI_TARGET`) or use the system one |
| `pxs::timecode` | SMPTE timecode, LTC and MTC with Qt types, and the patch that says where each timecode goes |
| `pxs::dmx` | Art-Net and sACN frames, encoded and decoded, strictly checked; Qt Core only |
| `pxs::dmxout` | the **DMX outputs** of an application, the same everywhere: an `Output` (Art-Net or sACN, unicast or the protocol's group, network card, port, rate, sACN priority and source name, full or partial frames, a map from your universes to the network's; validated, saved as JSON), `route()` to apply it, and a `Sender` that streams the universes on a thread of its own with a sequence per universe, per-channel sACN priorities and clean end of stream |
| `pxs::devices` | the **devices an application drives**, the same everywhere (pxs-core's device model with its transport): OSCQuery devices found on the network or added by address, plain OSC receivers (with declared addresses, or open to any path), **DMX fixtures** on 8 or 16 bits (coarse then fine) in your universes, ready for `pxs::dmxout`, and **MIDI** instruments (CC, notes, pitch bend, program change); ids kept across launches, saved as JSON where you like |
| `pxs::dmxnet` | a **Monitor** (what every source sends, the HTP / LTP / sACN priority merge) and a **Transmitter** that recognises its own frames |
| `pxs::bind` | expose an interface's own widgets as parameters and actions |
| `pxs::sequence`, `pxs::sequenceview` | **cue sequences** (GO / GO BACK, pre-wait and post-wait, steps that recall a snapshot or drive a timeline) and their cue list on screen |
| `pxs::presetview` | the **preset library**: recall, edit, lock, with the values each preset captured |
| `pxs::animview` | right-click any number to **animate** it (waves or keys) |
| `pxs::effectsview` | the editor of an **effect chain** |
| `pxs::controls` | a web page of controls (free grid, pages, edit mode, SVG widgets) and the server behind it |

**Look**

| Module | What it gives you |
|---|---|
| `pxs::timelineview` | the editor of a timeline (from NyxMap): transport, ruler and zoom, a row per track (keys or a wave, colours, events, points, filters), on what the application says through a `TimelineHost` |
| `pxs::theme` | colour tokens (a colour for each protocol too), the `graphite` and `nyxmap` dark palettes, the shared style sheet |
| `pxs::devicesview` | what an application needs around the manager: the **Device Manager window** (a tool window that holds the manager, opened from the Window menu, keeping its place) and the **menus of targets and sources** (the devices' addresses, with "New address…") |
| `pxs::devicemanager` | the **device manager**, the same everywhere: a rail of pages (OSC, OSCQuery, MIDI, DMX outputs and inputs, DMX fixtures, Ports, and the host's own), each the list of what there is of a kind with the page of the selected one. A device is connected to an address, a port of the machine or an audio device, and its port is made for it (the MIDI ports of a device are switched on in a popup, as the outputs of a timecode are); the router knows what is muted; every change is one step of a history, on its own stack or the application's. Ports from Synop; its DMX outputs are edited there too (the list, the settings of the selected one, what it is doing). It replaces the Devices panel and the DMX outputs panel |
| `pxs::devicemanager_media` | the **Timecode and Audio pages** of the device manager: clocks sent as MTC on MIDI ports or LTC on audio outputs (one line each, its outputs switched on in a popup), what an application adds (NDI for one), and the audio devices with their level. Built only where Qt Multimedia and `third_party/miniaudio` are there |
| `pxs::atc` | **ATC over NDI and OMT** as outputs of those clocks (`atcOutputs()`), through [pxs-av](https://github.com/PixelStereo/pxs-av) (`third_party/pxs-av`), which loads the runtimes when an output is switched on. Built only with `pxs::devicemanager_media` and the submodule |
| `pxs::filterview` | the **filter chain of a signal**: a card per filter to fold, rename, set and drag to another place (its curve drawn for a Curve, its ADSR in the hand for an Envelope), one bar for the signal coming in and one for the signal going out, whose range follows the chain (a Remap's Out, a Clamp's ends); hooks for presets and undo |
| `pxs::curveview` | **curves on screen**: the keys of an animation track (click, drag, draw over, easings, Bézier handles, hold) and the ADSR envelope to take in the hand |
| `pxs::widgets` | number fields (drag, type, snap), the colour picker, and the fields of what is not a number: XY pad, text, MIDI message, time tag, binary data; `RowWidgets`, the widgets in the rows of a tree, made for the rows on screen |
| `pxs::remoteview` | the **widgets of a node of an OSCQuery device**, for every type tag it can announce (`NodeEditor`): slider, number, switch, menu, button, text, colour, XY pad, MIDI, character, binary data, time tag, several arguments at once. A colour picker is shown for an `r`, or for numbers whose `EXTENDED_TYPE` says `color.rgb`, whether they come as one node (`fff`, `ffff`) or one node per channel. In the OSCQuery tree of the device manager the picker stands for its channels, which are not listed. In its **compact** form (a button above the tree; the default of the preset view) each value is one line: a number is dragged sideways or double-clicked to type, a colour is a square that opens the picker and copies and pastes as `#RRGGBB[AA]` (`ColorChip`) |
| `pxs::dmxview` | the **512-channel grid** of a DMX universe with its editor: click a channel (or several) and see the network's level above the level to send, set it by click, drag, wheel or typing; or read-only, as a monitor |

**Ship**

| | |
|---|---|
| `cmake/PixelStereoBuildId.cmake`, `scripts/build_id.py` | the version in the name: `0.2.1`, `0.2.1+3`, `0.2.1+3+` |
| `packaging/windows.nsi`, `scripts/package-macos.sh` | the Windows installer, the signed macOS zip |
| `.github/workflows/release-downloads.yml`, `scripts/release_downloads.py` | a reusable workflow that keeps the README download badges and `VERSION` in step with the latest complete release |
| `docs/conventions.md` | how the applications are named, built, packaged and released |

Control protocols live here; **media transport** (NDI, OMT, texture sharing, sound cards) lives in
[pxs-av](https://github.com/PixelStereo/pxs-av), which has no Qt. See `docs/architecture.md` for the reasoning, the vocabulary and what comes next.

## Using it

Add it as a submodule that follows `main`, pinned to a commit that passed CI:

```sh
git submodule add -b main https://github.com/PixelStereo/pxs-qt.git third_party/pxs-qt
git submodule update --init --recursive
```

```cmake
add_subdirectory(third_party/pxs-qt EXCLUDE_FROM_ALL)
include(third_party/pxs-qt/cmake/PixelStereoBuildId.cmake)
target_link_libraries(MyApp PRIVATE pxs::tree pxs::oscquery pxs::theme pxs::widgets)
```

Every module is its own target: link only what the application needs. The Qt modules link `pxs-core` internally;
`pxs-core::osc` itself has no Qt dependency. The PixelStereo Dependency Bot opens a PR in the consuming applications when
`main` moves.

## Read on

| | |
|---|---|
| `docs/architecture.md` | the contract: parameter, action, signal; mapping; presets; which protocols belong here |
| `docs/parameters.md` | declaring a parameter |
| `docs/oscquery.md` | what the server answers, the WebSocket, the attributes, who can reach it |
| `docs/conventions.md` | names, builds, downloads |

## Migrating an application

An application migrates by removing its own copy of a module, linking the pxs one, and keeping its includes: `pxs::osc`
is byte for byte the codec MpOsc and NyxMap carried (`#include "OscCodec.h"`, namespace `osc::`).
