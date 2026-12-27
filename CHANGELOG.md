# Changelog

pxs-qt is the Qt face of [pxs-core](https://github.com/PixelStereo/pxs-core): applications pin it as a submodule. A change of what an
application must write to build against it is listed under **Breaking**, with what to write instead.

## Unreleased

### Breaking
- DMX universes have the protocol's own numbers everywhere (pxs-core): Art-Net from 0, sACN from 1. Stop adding or taking one; a saved Art-Net patch means one universe higher.
- `SequenceView::seconds` is `pxs::secondsText` (`pxs/TimeText.h`, target `pxs::sequence`).

### Changed
- `tools/make_icons.cpp`: the icons of an application (iconset, PNG, ICO) from its painted logo. It was Krumb's and Qlock's.
- The DMX page shows Output, Input or Both, following what is selected. A host that sends its own DMX gives `DmxPage::sent`.

### Added
- For an engine without widgets: `pxs::eventlog` (the `EventLog` of the Log page), `timeline::AnimationPlayback` in `<Anim.h>`, and `pxs::secondsText`.
- `test/BrowserClient.h`: the HTTP and WebSocket client of the controls server's test, for the applications that serve pages of their own.
- `ui::XYPad::swing` of pxs-core, through `pxs::coreui`: with `spring`, a pad let go of swings back to its default. The gallery's stick has it.
- The remote page: a control with a physics may go back to its default when it is let go (`Physics::home`).
- `SliderField` rests on pxs-core's `ui::Slider` (its bar style): same functions, same gestures. `SurfaceWidget::setWheelEnabled(false)` lets the wheel scroll what holds the widget.
- pxs-core's new widgets (`pxs/ui/play.h`: range slider, angle, jog wheel, steps, pads, piano, tap tempo, hold button; `GradientEditor`) through `pxs::coreui`; the color picker answers a gradient too. `SurfaceWidget::add` takes a control already made. `examples/gallery.cpp` shows every widget.
- **Breaking:** `pxs::RangeKnob` and `pxs::widgets::XYPad` are gone, they doubled pxs-core's: `coreui::KnobWidget` and `coreui::ControlWidget<ui::XYPad>`. `FadeBar` follows the application's theme.
- `Scenario`: the show it saves, the loops its rules may not make, the way a variable reads its source, the timelines its cues hold and its presets' fades are pxs-core's (`core::scenario`). The format is the same. **Breaking:** `Variable` derives from `core::scenario::Reading`, so its mapping is written first: `{{.mapping = true, .inputHigh = 127}, 0, "Energy", source}`.
- Art-Net timecode (ArtTimeCode): a clock of the Timecode page can read it, on the port and the card of an Art-Net output (`Devices::timecodeReceived`, `dmx::Monitor::timecodeReceived`). A clock whose input is a DMX output that was removed says so, it does not become a generator.
- sACN universe synchronization: the universes of a console that synchronizes them change together. `dmx::Monitor` holds the levels until the Sync packet, joins the groups those packets come on, and logs each one. Such a console was not heard at all.
- Scenario: a variable connected to nothing is set by hand ("Set value" in the variables, or "Simulate input…" in the score) or by a rule, and its value is enough to hold a cue, from 0.5 up. It used to wait for the heartbeat of a source it does not have. A variable with a source still needs it. `Scenario::connected()`.
- Scenario presets have stable ids, shows are validated before they replace the current one (format version 2 only), inputs are queued and replayed in order, automatic feedback loops are rejected; clipboard and undo stay with their sequence document; an update waits for the window to agree to close.
- `pxs::coreui` (`pxs/SurfaceWidget.h`, `pxs/UiPainter.h`): the Qt host of pxs-core's shared widgets (`pxs::ui`). `SurfaceWidget`, `ControlWidget<T>` and `KnobWidget` give them mouse, touch, wheel and keyboard, text entry, menus and the color picker.
- `pxs::coreui` draws a disabled widget's controls disabled, and writes numbers with the user's decimal mark.
- The controls page says every second which controls a hand holds: one with a physics is no longer let go after 4 s under a finger that rests.

### Changed
- Effect and filter cards have no "⋮⋮" grip: any part of a card that is not a control drags it, and Up and Down move the card that has the keyboard focus.
- Shift makes a drag, the wheel and the arrows ten times faster in every control, Alt+Shift ten times finer, as in pxs-core's shared widgets (`pxs/Speed.h`). Shift used to be the finer one here.
- A DMX level clicked where it already is is held. A number field follows its value while the cursor is in it, until one types.
- Score: several cues selected are dragged together, one undo puts them back.
- "Check show" is pxs-core's (`core::scenario::review`); `Scenario::document()` gives the show as it is saved.
- `pxs/DocumentEdit.h`: the undo step of an edit of a show, one class for the views that each had theirs. `KeyLane` is what the colour and the event lanes share.
- Devices: the DMX outputs, the levels and their universes, the message of an OSC event and "host:port" are pxs-core's (`device::DmxBoard`, `tree::toOscMessage`, `device::hostPort`), and so are their MIDI ports (`device::MidiPorts`) and what listens to DMX (`net::DmxReceiver`; `dmx::Monitor` takes the loop it runs on); OSC goes through its `net::UdpSocket`, IPv4 and IPv6 on one port. `pxs/Devices.h` no longer includes `<QUdpSocket>`: include it where you use it.
- Scenario: "Simulation" becomes "Outputs on" (`setOutputsEnabled()`, `outputsEnabled()`, `outputsChanged()`, and `switchOutputs()` for a button, which asks first while the show plays). With the outputs off, the show runs the same: real inputs are heard, and a hold needs the heartbeat of its source; only a value put in by hand lasts. Switching no longer stops the show nor forgets the values, and `simulate()` no longer turns the outputs off. A new or loaded show, and a replay, have their outputs off, as before. `setSimulation()`, `simulation()` and `simulationChanged()` are gone: write `setOutputsEnabled(!on)`, `!outputsEnabled()`, `outputsChanged()`.
- The JSON of an interaction's filter (`interactionStageToJson`, `interactionStageFromJson`) is pxs-core's own, no longer written a second time here.
- The Log page is a table with filters (protocol, in and out, each device), `EventLog`, `LogModel` and `LogPage`, taken from the
  applications' own logs. It shows what the devices receive too.
- `examples/lights.cpp` is a short tour of the toolkit: look, fields, reset labels, presets with a fade, an oscillator.
- `examples/timecoder.cpp` generates MTC and LTC; `examples/devices.cpp` opens the whole device manager. `pxs::devicemanager::pages`: the standard pages of the device manager, declared once (names, tips, icons, muted texts, badges),
  and `LogPage`. `pxs/LtcOutput.h`: the
  sound card as `TimecodeRouter` takes it.
- Accessibility: buttons, check boxes, radio buttons, combos and fields are at least 24 px high; a focused button shows a 2 px ring; the envelope, the XY pad and fold boxes work from the keyboard.
- Texts set on widgets (labels, buttons, tooltips, menus, accessible names) are translatable; status strings, combo items, headers and the remote page are not yet; `pxs` ships no translation.
- Every painted view (curves, lanes, grids, cue list, DMX view) takes its colours from the applied `Palette` (new: `canvas`, `gridMinor`, `gridMajor`); `pxs::dmxview`, `pxs::curveview`, `pxs::timelineview` and `pxs::sequenceview` link `pxs::theme`. `pxs::tokens` names the spacing, radius and type measures, which the style sheets (`@radius-m`, `@caption`…) and layouts use; `test/design_tokens` fails on a colour, radius, type size or gap written out. Paddings and gaps sit on a 4 px grid.
- Icon buttons (+, −, ×, rewind) have accessible names; the remote page shows the palette's status colours.
- A focused button shows a light ring, told from the accent of a button that is on; captions are 11 px.
- The controls web page names no application ("Remote control").

### Fixed
- Scenario: a timeline of more than 256 tracks, or a track of more than 4096 keys, is refused and said (`Scenario::tooLong`): the show was saved, then could never be opened again. The dialog of a parallel cue stops at 64 timelines, those past it were lost.
- Scenario: a preset keeps what an OSCQuery device holds now, asked of it when it is captured (`Scenario::readValues`, `Devices::readValues`, `oscquery::Client::readValues`), not what it held when it was read; those that do not answer are counted as unavailable.
- Devices: the same value asked again of an OSCQuery device is sent again, its operator may have moved it since: a cue played again had no effect. Only a value repeated without a pause (a timeline that rests on it) is held back. A MIDI message that no port took is not taken for sent.
- Devices: a DMX universe that the protocol of its output does not have (0 in sACN, 32768 in Art-Net) is refused, and said for a fixture whose output changed its protocol.
- Updates on Windows: the installer waits for the application to quit, installs over the installation that runs (this user's, or everybody's) and starts the new version. It closed the application for good, and could install a second copy.
- `Scenario`: a burst that fills the queue of inputs no longer loses those of the variables (64 more places, in the same order): a held cue is released.
- Cue list: dragging several selected cues moves them all, not the current one only.
- Devices: when several endpoints name the same MIDI port, all of them are connected again once it is plugged back in, not the first only.
- Scenario: a show of more than 10,000 rules or presets opens again: it was saved, then refused.
- Device manager: plugging or unplugging a MIDI port or a sound card no longer closes the open list of timecode outputs, nor loses the name or the start being typed, on the Timecode and Audio pages
- Cues: splitting a group keeps its scene, its section, the variables that hold it and its release, which were lost; and Simplify Against Previous Cue is not offered after a cue that a variable may hold back
- Timecode: a clock whose input is taken away while it runs no longer jumps to the last frame of that input, nor takes its rate
- Remote view: a read-only value without a range is shown as it is, where it was held between 0 and 1, and a large whole number has all its digits; "Reset" of a value without a range gives the default the device announces, where it sent 1 at most
- Open Recent: the whole path of a file is shown in its tooltip
- Cue list: a name or a time typed in a cue that plays stays while it is typed: the cue's progress took it back twenty times a second
- Cue list: a time finer than its field (a third of a second, a frame of timecode) is no longer rounded by opening its cell, nor by applying another field of the inspector
- Cue list: a cue put or moved in the middle of a folder leaves two folders, where both halves stayed the same one
- Presets: the preset chosen stays chosen when one before it is removed
- DMX fixtures: one whose output was removed keeps its patch, shown as "Removed output": Apply took it to the first output there was, or dropped the patch
- OSCQuery: a choice among numbers with decimals stays shown once the device has sent it back
- Filters: the filters may change while the name of one is typed (an undo, another target): no crash, and the name is not given to the one that took its place. A card dragged while its list was made again is no longer looked for in the list it left
- Timeline: Fit and All keep the axis shown of an XY track, and its path; Fit frames the axis shown. A key put before the one that starts from the current value leaves it an ordinary key
- Devices: a MIDI device called as its port no longer has the port's id: the show saved with them was refused when it was opened, and removing the device left it there. An OSCQuery server added by its address goes for good when it is removed, its connection with it. The same for every server found on the network and its device; a remembered device follows its server when that one's id changed
- Controls page: a hand that stops on a fader, a pad or a colour without letting go sends where it stopped (up to 33 ms of the movement were kept until it let go), and two fingers on a pad of several points both send theirs
- `widgets`: Shift is ten times finer than the cursor however the drag goes; a range closed on one value opens again by both ends; the color wheel keeps its saturation in black.
- Libraries: a group whose name was emptied shows the name it keeps.
- Controls page: when it listens on one address, that one alone is told, an IPv6 address between brackets.
- Envelope: a point no longer follows the mouse when the button was released while the window was hidden.
- Filters: "Remove Target", chosen after the targets changed under the open menu, no longer removes another one.
- Open Recent: a file whose name has an "&" shows it.
- DMX view: with "active only", the selection stays on its channels when others appear or go; a level could be set on another channel.
- DMX view: Shift and the wheel change a level on a Mac, where Shift turns the wheel sideways.
- Scenario: a key edited while its timeline plays keeps where the track started from; a timeline that a rule no longer uses is left alone, and a rule whose timeline is gone is not kept.
- Scenario: in the graph, a rule that is moved stays selected, and only the wheel zooms; a relay says what holds it.
- Scenario: OK in the properties of a cue keeps a release that its field shows rounded.
- Device manager: a MIDI port that appears no longer closes and opens again all the others.
- Device manager: a value of an OSCQuery device written from elsewhere in the application is shown (`oscquery::Client::written`).
- Device manager: the log keeps the lines being read when new ones come; they slid away under the eyes.
- Device manager: a new address takes a number that is free; after one was removed, it could take the name of another, and Apply refused the table.
- Device manager: the clip mark of an audio meter stays its time.
- A number is typed with a point or a comma everywhere (`convert::numberTyped`). In an event of a timeline, "0,5" was sent as 0; in a preset, it was refused without a word.
- Timelines: a wheel turned mostly up or down over an event or a color lane scrolls the tracks, as over a curve; it moved the time.
- `FlowLayout`: a hidden widget takes no room, and the height is no longer too large by the top margin.
- Devices: the application no longer lists itself among the devices of the network when its name was taken and it announced itself under another one.
- Devices: a message that removes the device or the endpoint it came by no longer deletes the socket it is being read from; a device edited while the devices are refreshed neither.
- Devices: "New address…" and the search of a parameter do nothing when their panel went meanwhile; Enter takes the parameter that was typed, not the one shown before the search caught up.
- What goes away and comes back is taken again, without anybody asking: an OSCQuery server that restarts (it stayed "failed" after a single error), a MIDI controller unplugged then plugged in, or plugged in after the show was opened, an OSC host that has no address yet, and a DMX output or input whose network card is not there yet. Looked for every two seconds; `Devices::changed` is emitted only when something came or went.
- Timecode: a MIDI port or a sound card unplugged then plugged in again is sent to again. `TimecodeRouter::AudioDevice::connected()`: an application's own device may say when it is gone.
- Scenario: a right click in the graph, the cue strip or the trace no longer acts as a left click (it could connect two nodes, open a timeline, or change the selection).
- `dmx::Sender`: an sACN universe that an output no longer sends has its stream ended, as when the output is switched off. The receivers held its last levels until they timed out.
- Device manager: an IPv6 address is typed and shown with its port as `[::1]:9000` (`devices::hostPort`, `devices::parseHostPort`). Typed alone, its last group was taken for a port.
- Device manager: Apply on a fixture takes its circuits and its patches together, in one step to undo; what was typed in the other table was lost.
- Timecode: a project loaded after another no longer gives its clocks the settings the first one had.
- Scenario: renaming a timeline can be undone.
- Scenario: OK in the dialog of a rule or a preset keeps what changed elsewhere meanwhile, and the properties of a cue keep a hold whose variable is gone.
- Filter editor: dragging the envelope ends with a final `chainChanged`, as the other settings do; an application that saves only then missed it.
- `dmx::Transmitter` counts the packets of each universe by itself, as Art-Net and sACN ask; with several universes, a receiver could drop some as late.
- A menu or a dialog whose panel goes while it is open (a device changed on the network) no longer crashes the application: it is cancelled. `pxs/Popup.h`. The questions and the warnings too: `pxs::ask()` and `pxs::tell()`, in place of `QMessageBox::question()` and the like.
- The menu of a cue or of a preset is for that cue or that preset, wherever it is once something is chosen: when the list changed under the open menu, Delete, Duplicate, Play and Recall went to the one that had taken its row. The same for a parameter added to a preset, or removed from it.
- Animations: a number of passes is taken once it is typed. 12 was first 1 pass, which ended the animation that was playing.
- Presets: "Edit or rename…" of a custom scope opens that scope, even if another one was removed while the menu was open.
- Libraries: "Rename Group", chosen after the list was made again under the open menu, no longer uses a row that is gone.
- Effects and filters: "Duplicate", chosen when the chain was emptied under the open menu, no longer reads out of bounds.
- `dmx::Monitor` makes a line of its log only when `logged` is connected: receiving a frame for the show costs 1 µs, not 3.5.
- The controls page: a Hold button pressed while the page is built again (somebody edits it, or shows another page) stayed on for ever. The page waits for the hands, or lets go for them. Two taps 140 ms apart both go; the second one was thinned out.
- The controls page: a number typed in the inspector, then a tap on another tile, was set on that other tile. It goes to the one it was typed for.
- The controls page: the points of a filter's curve can be dragged. The point stopped at the first move, and the curve was never sent.
- The controls page writes a value with the decimals its step and its lowest value have, as pxs-core's widgets do: with a step of 0.25, 0.25 was shown as 0.3; with a step of 2.5, 2.5 as 3. Its unit keeps its capitals (dB, ms).
- The device manager on a Mac: a Command-click on a page of the rail switches it on or off, as an Alt-click does; it opened the page.
- Controls page: a text being typed goes on when the page is built again under it (a layout or a list sent by the application); the field lost the keyboard, and half of the word was sent.
- Scenario: renaming a variable, or changing its smoothing, no longer releases the cues it holds; an edit no longer drops a launch that waits for its turn, nor the minimum interval of the rules left as they were.
- Scenario: a session replayed late keeps the recorded intervals through relays and variables; "Replay last input" starts from the values before that input, so a falling edge fires again; a recording no longer stops at an input that waited in the queue.
- Scenario: a playhead or a speed driven by a track no longer fills the journal and the trace (a rewind still starts a new span); an animation that starts from the current value reads the device's while outputs are simulated.
- Scenario: which timeline wins a shared target is known once for all the values of a tick (150 timelines of 20 tracks: 26 ms a tick before, 2.4 ms now).
- Cancelling the download of an update, or refusing to close a window for it, is no longer told as a failure: no warning, and the browser is not opened. `UpdateInstaller::cancelled()` says it. On macOS, a download that cannot be unpacked is told and its folder removed.
- A destination that comes back (an endpoint connected again, refreshed, or resolved after a lookup) is told the current values again by every device patched on it, whatever the other destinations of the device were told.
- A value is sent again to a destination that has not been told it: when an endpoint moves (host, port, MIDI port) or an OSCQuery server comes back, every device patched on it forgets what it sent (OSC values and MIDI messages), and so does a device whose patches change, on undo and redo too. It forgot an id of the wrong kind (an endpoint's, for a cache kept by device), so the same value was not sent to the new destination.
- `Devices::send` looks at the route and the destinations before it skips a value that has not changed: a muted or offline device says so (false).
- A new DMX output takes an id no output has had and no fixture is patched on: a fixture left on a deleted output did not move to the next output made.
- Two DMX fixtures on one channel: the one written last holds it (the order of their ids decided).
- `PresetView`: typing in a row, then creating, duplicating or loading presets, or closing the view, wrote in freed memory. What is typed now goes to its preset, or is dropped if that preset is gone.
- Picking the color of a timeline key that is removed meanwhile (an undo, a remote change) wrote past the end of the track.
- An OSC endpoint with an IPv6 address said "Connected" and sent nothing: it is sent to, and a host name with no IPv4 address is reached by IPv6.

### Added
- Tooling: `.clang-format` (CI's `format` job checks only the lines a change touches, the code was not formatted by the tool), a `strict` CI job (`-DPXS_STRICT=ON`:
  `-Wshadow -Wconversion -Wsign-conversion`, the flags pxs-core is built with, as errors on GCC) and a `sanitizers` job (the whole suite under ASan and UBSan). The
  own sources and tests are warning-free with those flags; this removes no behaviour, renames shadowing locals and makes conversions explicit.
- `pxs::LoopPump` (`pxs/LoopPump.h`, in `pxs::app`): any pxs-core `net::Loop` run by Qt's loop; `pxs::App` is built on it. An application at rest sleeps until a
  packet or a timer of its own (pxs-core's frames run only while something moves).
- `pxs::App` (`pxs/App.h`, target `pxs::app`, `examples/lights.cpp`): pxs-core's `app::App` (parameters, animations, presets, project file and its
  network) run by Qt's loop. Qt only lends its wait: a `QSocketNotifier` per socket and one timer sleep on what the core says (`waitingOn()`, `nextDueMs()`), and `App::pump(0)` does what is ready; nothing polls. The submodule is pinned on pxs-core's
  `claude/exciting-dirac-g3eh9d` (PixelStereo/pxs-core#63), not yet on its `main`.

### Breaking
- **The DMX outputs are pxs-core's** (`dmx::Output`, `net::DmxThread`; `pxs/DmxOut.h` gives their names to Qt). Universes are the application's own, from 1, in all that is handed to the `Sender`: `toWire`, `route`, `AppUniverses` and the universe an output started from are gone, `Devices::dmxUniverses()` goes to `Sender::submit()` as it is. `follow()` is `setOutputs()`, `Output::defaults(p)` an `Output` whose `protocol` is set, `toJson()`/`fromJson()` are `outputToJson()`/`outputFromJson()`, `sender.ownsFrame(…)` is `ownsFrame(sender, …)`. An output's texts are UTF-8 `std::string`, levels `std::vector<std::uint8_t>`, `wireUniverse()` is optional; a state is `OutputState::Level::Ok` and its `text` is `error`. A universe the protocol has not is said as the output's error; it was dropped in silence.
- `pxs::nyxmap()` is gone: the library knows no application. An application that wants another look makes its own `Palette` from `pxs::graphite()`.
- **`devices::Devices::dmxChanged` is emitted once per turn of the event loop for the values sent**, no longer inside each `send()`: an application that needs the signal before `send()` returns reads `dmxUniverses()` or `dmxLevel()`, which are up to date at once. Before, every value sent rebuilt every universe, and a frame of 512 circuits took 30 ms.
- `presetview::addParameterEditors` takes `edits` as a function that gives the preset to write in (`const std::function<tree::Preset *()> &`), not a reference: what is typed is entered later, and the preset may have moved or gone meanwhile. For a preset that stays put, write `[&preset] { return &preset; }`; else find it each time (by its id) and give null when it is gone.
- **The controls model and server are pxs-core's** (`pxs-core::controls`: `Control`, the list functions, `Filters`, `Physics`, and the protocol in `Hub`). `pxs::controls::Control`, `ControlList.h`, `Filters.h`, `Physics.h` and `src/osc` (`WebSocketFrame`) are gone: write `pxs::core::controls::Control` (UTF-8 `std::string`, `Value`, no `QString`/`QJson`) and its list functions. `pxs::controls::Server` is a thin Qt transport over the hub (`QTcpServer`, a 50 ms timer, a 16 ms one while physics moves); its hooks take a `ClientId` instead of a `QTcpSocket *` (`message(ClientId, type, object)`, `clientGone(ClientId)`), and a `Backend` is pxs-core's, with `std::string` and `std::uint64_t`. `oscquery::RemoteSource` and `NodeEditor` speak `core::controls::ParameterSource` (UTF-8 paths, `core::Value`). Toggle views now read any non-zero number as on. Projects and pages saved by the former model are not read.
- **`TimelineHost` is pxs-core's `animation::Host`** (`pxs/core/animation/host.h`): the editor asks it with UTF-8 `std::string` paths (`animatableParams(holder)`, `animParamValue(holder, path, &value)`, `trackModes`, `waveAround`, `parameterInfo`, …) and the defaults live there. `pxs/TimelineHost.h` and `timeline::TrackModes` are gone (`animation::TrackModes`); `timeline::AnimationPlayback` moved to `pxs/TimelineEditor.h`.
- **The MIDI ports are pxs-core's** (`pxs/core/midi/ports.h`, `pxs-core::midi_ports`): `pxs::midi::Output`, `Input`, `SharedInput`, `virtualOutput`, `virtualInput`, `openInput`, `openVirtualInputs`, `isOwnPort`, `setClientName`, `available`, `virtualPorts` are now `using` of the core's, so port names are UTF-8 `std::string` (`inputNames()` and `outputNames()` return `std::vector<std::string>`, `open(...)` and `virtualOutput(...)` report errors in a `std::string`); `pxs::midi::qtNames()` makes a `QStringList` of a list for a widget. `Midi.cpp` is gone: `pxs::midi::Inputs` keeps the interaction events and a `QTimer` over the core's `Listener`. The RtMidi is chosen as before (`PXS_RTMIDI_TARGET` or `PXS_CORE_BUILD_RTMIDI`), and passed to pxs-core as `PXS_CORE_RTMIDI_TARGET`.
- The Qt face of the interaction runner is gone (`InteractionRunner`, `InteractionHost`, `pxs/InteractionCore.h`: `toCore(ParamInfo)`, `toVariant`). It only converted `QString` and `QVariant` to pxs-core's runner and back, a second host interface for the same job. An application implements `pxs::core::interaction::Host` (UTF-8 `std::string`, `core::Value`) and owns a `pxs::core::interaction::Runner`; pxs-core's own tests cover the runner. Its two Qt test files went with it.
- Removed what no application and no test used: `interactionStateJson`, `applyInteractionState`, `describeEvent`, `applyMathOp`, `mergedJson`, `interactionGroupToJson` and `interactionGroupFromJson`. For the words of an event, call `pxs::core::interaction::describe`; for a math operation, `pxs::core::filter::apply`.
- The words of an interaction (`interactionLabel`, `describeEvent`, `interactionSourceName`, `midiMessageName`, `conditionOpName`, `interactionStageName`, `interactionStageSpan`) are written once, in pxs-core (`pxs/core/interaction/describe.h`, UTF-8 `std::string`); the `QString` functions are one-line conversions.
- The MIDI message builders (`pxs::midi::controlChange`, `noteOn`, `noteOff`, `pitchBend`, `programChange`) are now using-declarations of pxs-core's `pxs::core::midi` functions (same arguments, same bytes); there is no second implementation.
- DMX frames are pxs-core's: `pxs::dmx::Frame` is `pxs::core::dmx::Frame` (levels and CID as `std::vector<std::uint8_t>`, name UTF-8) and `encode`/`decode` are the core's (bytes, not `QByteArray`); the Qt codec and its test are gone. `dmx::Monitor` keeps its sockets and signals, and the streams, the packets that come late and the HTP/LTP/priority merge are `pxs::core::dmx::Sources`: `Monitor::streams()` is a `std::map<std::string, Stream>` and `Stream` is the core's. `pxs::dmx` is headers only.
- The audio test signal's generator moved to pxs-core (`pxs::core::signal::TestSignal`); `audiogen::Source` is an alias of it (`signal` is now `kind`) and `audiogen::Signal` of `signal::Kind`. pxs-qt keeps only the sink and the channel choice.
- `pxs::Parameter` (the Qt face of a parameter) is gone, and `pxs::ParamInfo` is now `pxs::core::tree::ParamInfo`: `path`, `label`, `unit`, `extendedType` are UTF-8 `std::string`s, `choices` a `std::vector<std::string>`, `defaultValue` a `core::Value`. Use `pxs::core::tree::Parameter` (`bind` with `core::Value`, `.feed(&pxs::changeFeed())` for the application's change feed) and convert to `QString` where it is shown (`pxs::convert`). `ParamInfo::fromCore`/`toCore` are removed with the copy they converted. `pxs::params` is now headers only.
- The Qt OSC codec is gone (`OscCodec.h`, namespace `osc::`: `Message`, `encode`, `decode`, `match`, `safeName`, `uniqueSegments`, `SegmentNamer`), with `convert::toCore`/`fromCore` of its message and the `osc` test: use `pxs::core::osc` (`codec.h`, `names.h`, matching), which pxs-core tests. `pxs::osc` now holds only the WebSocket frames, until the controls server moves to the core.
- `pxs::oscquery::RemoteTree`, `RemoteNode` and `describe()` are gone: the client's tree is core's `pxs::core::oscquery::RemoteTree`/`RemoteNode` (`describeNode()` for a local tree). `Client::tree()` returns it, `Client::write()` takes a `core::ValueList`, `Client::valueChanged` carries one, and `Client::toMessage`/`toJson` are removed (core's `oscquery::toMessage`/`fromMessage` do that). Paths in the tree are UTF-8 `std::string`s: convert at the widget, not in the model.

- **`pxs/Timecode.h` and `pxs::ChangeFeed` are gone.** `Timecode`, `TcRate`, `TcReading`, `TcSequence`, `ltc::` and `mtc::` were pxs-core's types under a subclass that only added `QString`: use `pxs::core::timecode::…` (`pxs/core/timecode/timecode.h`) and convert at the edge (`QString::fromStdString(tc.toString())`, `Timecode::parse(text.toStdString(), rate)`). `pxs::ChangeFeed` (a `QString` adapter of the core's) is replaced by `pxs::core::ChangeFeed::Observer` on `pxs::changeFeed()`: `changeFeed().observe(&observer)`, with UTF-8 `string_view` paths.

- **`OnsetAnalysis`, `OnsetFlux` and `Published<T>` are pxs-core's.** They had no Qt in them, and sat next to a copy of the core's onset constants. Write `#include <pxs/core/interaction/onset_analysis.h>`, `pxs::core::interaction::OnsetAnalysis` / `OnsetFlux`, and `pxs::core::feed::Published<T>` (`pxs/core/feed/published.h`); `pxs/OnsetAnalysis.h` and `pxs/Published.h` are gone, and `InteractionHost::audioFlux` returns the core's `OnsetFlux`.

- **`PresetView` can show an application's library**: `PresetView(tree, library)` works on a `tree::PresetLibrary` (an `App`'s `library()`), so there is one list of presets, not a copy in the view; `refresh()` shows what the application changed in it.
- **`PresetView` keeps no presets of its own**: the list, the custom scopes and the locks are pxs-core's `tree::PresetLibrary` (capture of a scope, duplicate, delete, update from the live values, parameters by hand, locks). `CustomScope` is the core's (`std::string` id, name and paths), and the view's own random ids are gone: the core makes them.
- **The sequencer is pxs-core's** (`pxs-core::sequence`). `pxs::Sequencer` is now its Qt face: the `changed()` and `positionChanged()` signals plus a `QTimer` on the owner thread that runs only while something is on its way. Project files written by earlier versions do not load (profiles and sequences are one document now, steps carry an explicit `kind`).
  - `Sequencer(core::sequence::Host&)` replaces `Sequencer(SequencerHost&, Annotated<QRecursiveMutex>&)`. The host is id-based and is the core's; descriptions are `std::string`, a step's fade is `Step::fade`.
  - There is no clock thread and no lock: call it from its owner thread, or `post()` a function from another one. `setTimeScale()` slows or freezes time for tests.
  - Removed: `setRecaller`, `setPresetRecaller`, `setRecallRecorder`, `captureBeforeRecall`, `cueTiming`, `stepToJson`/`stepFromJson`/`profilesToJson` (use the core's `toJson`/`documentFromJson`), `AnnotatedMutex`, the Qt `TimingHistogram`. `stepElapsed` is show time.
- **`Devices` takes pxs-core's network loop, and finds devices through it.** `Devices(core::net::Loop &loop, selfName = {}, selfPort = 0, parent = nullptr)`: the loop
  is the one the application already runs (`pxs::LoopPump`, or `pxs::App`'s); it outlives the `Devices`. `startDiscovery()` uses `core::net::Discovery` on it
  (`Devices::discovery()` gives it), and `pxs::oscquery::Discovery` (`pxs/Discovery.h`) is gone with its `Device` and `DnsRecord`: write `pxs::core::net::Discovery` and
  `pxs::core::mdns::Device` (name and host as UTF-8, `address` an IPv4 in host order, 0 for none). The announcements' parsing and the choice of the routable address
  are pxs-core's own (its mdns tests).
- **`pxs::oscquery::Client` runs on pxs-core's loop.** `Client(core::net::Loop &loop, parent = nullptr)`: the transport (HTTP, WebSocket, OSC over UDP) is
  `core::net::OscQueryClient`'s, so `pxs_oscclient` no longer links `Qt6::Network` or `Qt6::WebSockets` and no longer defines `PXS_HAS_WEBSOCKETS`. The public API
  (`open`, `close`, `listen`, `ignore`, `write`, `refresh`, the four signals, `toMessage`/`toJson`) is unchanged; the loop must be run (`pxs::LoopPump` or `pxs::App`).
- **One interaction model: pxs-core's.** `Interaction`, `InteractionGraph`, `InteractionEvent`, `InteractionCondition`, `InteractionConsequence`, `InteractionGroup`,
  `InteractionTelemetry` and the enumerations (`InteractionSource`, `MidiMessageKind`, `Takeover`, `InteractionMode`, `ConditionOp`, `Interaction::AudioFeature`)
  are aliases of `pxs::core::interaction`'s: no second copy, no `toCore` / `fromCore`. Their texts are UTF-8 `std::string`, and some fields are renamed:
  `layer` / `param` → `holder` / `path` (of an interaction and of a consequence), `sourceLayer` / `sourceParam` → `sourceHolder` / `sourcePath`; the OSC
  arguments of a consequence are JSON text. What was a member is a function of Interactions.h: `interactionLabel`, `interactionToJson` / `interactionFromJson`,
  `interactionStateJson` / `applyInteractionState`, `interactionFiltersToJson` / `interactionFiltersFromJson`, `mergedJson`, `straightCurve`,
  `describeEvent`, `interactionGroupToJson` / `interactionGroupFromJson`, `interactionGraphToJson` / `interactionGraphFromJson` (a graph's `compile` and `connect` are
  pxs-core's); `Interaction::made(source)` is pxs-core's, as is `matches`. The JSON is pxs-core's (read through its limits).
  Compared with the Qt code it replaces: `matches`, `conditionsMet` (a millionth of tolerance), `movesOverTime` and `made` (pick-up for MIDI and OSC, jump
  otherwise) are the same rules line for line. Two differences: a key is compared case-insensitively over ASCII only (Qt folded the case of any character),
  and `interactionFromJson(o, fallback)` returns `fallback` when pxs-core refuses the document (more conditions than its limit, a filter it cannot read,
  nesting too deep); the Qt reader kept what it could. Out-of-range numbers are still clamped, as before.
- **No header of this repository declares a name in the global namespace any more.** `ParamInfo`, `Parameter`, `ChangeFeed`, `changeFeed()`, `Published`,
  `BeatClock`, `Sequencer`, `SequencerHost`, `SliderField`, `RangeField`, `NumberBox`, `IntBox`, `ColorPicker`, the onset analysis are in `pxs`; the interaction
  model (`Interaction`, `InteractionGraph`, `InteractionEvent`, `InteractionFilter`, `MathOp`, `InteractionRunner`, `InteractionHost`…) is in `pxs::interaction`;
  `TimelineHost`, `AnimationPlayback`, `TrackModes` are in `pxs::timeline`. Write `using namespace pxs;` (and `pxs::interaction`), or qualify.
- **One network stack: pxs-core's.** `pxs::OscService`, `pxs::QueryServer` and `pxs::MdnsResponder` and the target `pxs::oscquery` are deleted (700 lines of
  Qt sockets around pxs-core's own rules). An application runs `pxs::App` (Qt's loop on `core::net`) and reaches the service with `core().service()`:
  `start(oscPort, httpPort, announce)` is `core::app::Options`, `setLocalOnly` is `Options::localOnly`, `setBindAddress`, `setExtensions` and
  `setHostInfoMore` are `core::net::ServiceOptions::bindAddress`, `extensionsJson` and `moreJson` (restart the service with them), `setTargets` is
  `addTarget` / `clearTargets`, `setBeforeAnswer` and `pollSubscriptions` are on the same service. Not carried over: `QueryServer::packetReceived`
  (a WebSocket frame is applied to the tree like a UDP packet; an application with a tree of its own that has no `Tree` behind it — an application's namespace —
  moves its parameters onto one), `setCorsOpen` (CORS follows `localOnly`), `stream()`/`broadcast()` by hand (the tree's observers do it). The tests
  that used them as a fixture (`oscclient`, `devicemanager`, `websocket`) use `pxs::App`; the HTTP, UDP and CORS checks of `oscquery_test` moved to
  pxs-core's `net_test`, and `oscquery_spec_test` reads pxs-core's answers with Qt's JSON.
- **The commands of a `SequencerHost` always arrive on the sequencer's thread.** The clock thread decides when and queues each command
  (recall, control of a timeline, `noteCueInput`, the recaller) in order to the thread the sequencer was built on, which owns the Tree it
  drives: a host no longer moves them itself, and the sequencer's thread must run its event loop. Questions (`timeScale`, durations,
  `beatClock`, `animationPlayTime`) may still come from the clock thread and must read no tree. About 4 ms added between a cue and its
  recall on an idle loop (`sequence_threads_test`). `Sequencer::fireSnapshot` takes `viaInterface`.
- **One animation model: pxs-core's.** `Anim.h` no longer has `AnimTrack`, `Animation`, `AnimPlayer`, `AnimSink`, `AnimKey`, `AnimWave`, `AnimLoop`,
  `AnimState`, `AnimAction`, `kAnim*`, `easeCurve`: write pxs-core's (`core::animation::Track`, `Animation`, `Player`, `Sink`; `core::timeline::Key`,
  `Wave`, `Loop`, `State`, `Action`, `ease`). Paths are `std::string` (`Track::path`, was `param`), the holder is `Track::holder` (was `layer`), an
  oscillator is `Track::oscillating` and `Track::oscillator.{wave, period, center, amplitude, phase, seed}`, the two booleans `interpolate` and `hold` are
  `Track::mode` (`Interpolated`, `Steps`, `Events`; `flags()` is `isEvents()`), a track's name is `std::string`. A `Sink` has `std::string` paths and
  `std::uint64_t` holders. The JSON functions are in `pxs::timeline` (`definitionToJson`, `definitionFromJson`, `snapshotToJson`, `snapshotFromJson`,
  `trackToJson`, `trackFromJson`, `waveKeys`, `loopKey`, `loopFromKey`); the text is the same as before. `Animation::pinned` and `folded` are gone (the
  application keeps them by the timeline's id). The tree of a track has `curve/mode` in place of `curve/interpolate` and `curve/hold`.
  `TimelineHost::animationFilterSignal` takes a `Player::Key`.
- **`InteractionStage` is `core::interaction::Stage`.** `name` and `adsrControl` are `std::string`, `setting(i)` is `value(i)`, and what only Qt does
  with it is `interactionStageName`, `interactionStageSpan`, `interactionStageToJson`, `interactionStageFromJson`. `toCore` / `fromCore` of a stage are gone.
- **pxs-core 0c7a608.** `pxs/core/tree/tree.h` is gone: an application that includes it includes `tree/model.h`, `tree/parameter.h` and
  `osc/codec.h` for what it uses. OSCQuery moved from `core::tree` to `core::oscquery` (`oscquery/description.h`, `answer.h`, `remote.h`); a
  target that calls it links `pxs-core::oscquery`. See pxs-core's CHANGELOG for the rest (a `Tree` used from another thread than its
  owner's aborts; `Runner` and `animation::Registry` take a change asked from a step callback at the end of the step).
- **`SequencerHost`: one virtual per operation, taking the step's `StepFade`.** The recall and duration calls that took a bare fade in
  seconds are gone (`recallSnapshot(int, double)`, `recallSnapshotById(quint64, double)`, `snapshotDuration(quint64, double)`,
  `recallPreset(int, double)`, `presetDuration(quint64, double)` and the overloads with a `Preset`), and the `…Timed` ones took their names:

  | before | now |
  |---|---|
  | `recallSnapshotTimed(int, const StepFade &)` | `recallSnapshot(int, const StepFade &)` |
  | `recallSnapshotByIdTimed(quint64, const StepFade &)` | `recallSnapshotById(quint64, const StepFade &)` |
  | `snapshotDurationTimed(quint64, const StepFade &)` | `snapshotDuration(quint64, const StepFade &)` |
  | `recallPresetTimed(int, const StepFade &, const Preset &)` | `recallPreset(int, const StepFade &, const Preset &)` |
  | `presetDurationTimed(quint64, const StepFade &, const Preset &)` | `presetDuration(quint64, const StepFade &, const Preset &)` |

  The sequencer called only the `…Timed` ones; the others were a fallback chain (and `-Woverloaded-virtual` found them hidden in hosts).
  The new virtuals have defaults (no snapshots, no presets), so a host still written on the old signatures compiles and recalls nothing
  unless its overrides say `override`: **mark every override `override`** and the compiler lists what is left to change. An application's
  `EngineSequencerHost` (`Engine.cpp`) is the one to port.
- **`Sequencer::setRecaller` and `setPresetRecaller` take a `std::function<void(int, const StepFade &)>`** (they took the fade in
  seconds); `setTimedRecaller` and `setTimedPresetRecaller` are gone. An application that called `setTimedRecaller(f)` calls `setRecaller(f)`.

- **`InteractionStage::curve` is `std::vector<AnimKey>`, not an `AnimTrack`** (only its keys were ever read). `stage.curve.keys` becomes `stage.curve`;
  `Interaction::straightCurve()` returns the keys. `Interactions.h` no longer includes `Anim.h` (it was a cycle, resolved by an include at the
  bottom of `Anim.h`): `Anim.h` includes `Interactions.h`. Include `Anim.h` where you use `AnimKey` or `AnimTrack` (read in an application: 2 files include `Interactions.h` and use the `Anim*` names without `Anim.h`; read, not built).

### Changed
- The build declares C++20 (pxs-core's headers need it) and turns on `-Wall -Wextra -Woverloaded-virtual` on this repository's own
  targets (`PXS_WARNINGS`, on at the top level; `PXS_WERROR` makes them errors).
