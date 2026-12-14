# Code review of pxs-qt (December 2026)

A review of the whole repository (43 000 lines, 36 tests, seven applications that pin it), made from measurements first, then from reading.
Each finding says what was seen, how, how serious it is, and whether it is **fixed** (commit), **deferred** (with the reason) or
**blocked** (by pxs-core, which this review does not change). Nothing is left out because it was inconvenient.

## What was measured

| Check | Result |
|---|---|
| Build, GCC 13, Qt 6.4.2, Release | compiles, 36/36 tests (35/35 with `PXS_CORE_BUILD_AUDIO=OFF`) |
| `-Wall -Wextra -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual -Wnull-dereference -Wduplicated-cond -Wlogical-op -Wcast-qual` | 0 in `-Wall`/`-Wextra` apart from the findings below; 73 `-Wshadow` (read: three could hide a bug, none did) |
| ASan + UBSan, all tests | clean (LeakSanitizer reports 4 701 bytes, all inside `libproxy`/glib started by Qt's network stack, none from this repository) |
| TSan, all tests | 9 tests report 200 races; in every one the access TSan blames is inside Qt, libc or the sanitizer (an event or an allocation handed from one thread to another, synchronised by futexes TSan cannot see, the distribution's Qt not being instrumented); none is in this repository's code. That is a statement about what TSan can see with an uninstrumented Qt, not a proof of absence: see F1 for the one threaded component |
| CI (#163: Ubuntu Qt 6.8.3, Windows Qt 6.8.3, macOS Qt 6.10.3, Debian bookworm Qt 6.4) | green on the pxs-core 0c7a608 migration alone |
| History of fixes (`git log --grep`) | 117 commits, almost all additions; the patches are listed under F4 |

Not measured here: MSVC and macOS builds of the changes of this branch, Qt 6.8/6.10, `src/atc` and its integration job (they need pxs-av),
the applications themselves (NyxMap builds against this layer; it was read, not built).

## Findings

### F1 · The cue clock thread had no test and no written contract — **fixed**, then **removed**
> Later, the sequencer moved into pxs-core and lost its clock thread: it runs on its owner's thread, so this finding and the references to `SequencerHost` and `sequence_threads_test` below describe the code as it was at review time.

`Sequencer` runs a thread of its own that calls the application's `SequencerHost`. Every existing test uses a host with `fadesManual() == true`,
which returns at the first line of `startTimer()`: no test ever left the calling thread. With pxs-core 0c7a608 a `pxs::core::tree::Tree`
used from a thread other than its owner's aborts in every build, so *which thread calls the host* became a safety contract.
- `test/sequence_threads_test.cpp` runs a real pre-wait and records the thread of each host call.
- `SequencerHost.h` lists, call by call, which thread calls what. First measured: `snapshotDuration` on the caller's; `timeScale`
  (every tick, about 2 ms) and `recallSnapshotById` on the clock's: so a host with a Tree had to move the commands itself, which no
  host did.
- **Then made impossible by design**: the clock thread only decides *when*. Every command (`recallSnapshot*`, `recallPreset`,
  `controlAnimation`, `noteCueInput`, the recaller) is queued in order to the thread the sequencer lives in (`Sequencer::onOwner`), which
  owns what the host drives; the questions (`timeScale`, durations, `beatClock`) stay on the clock and read no tree. The test now fails
  if any command comes from another thread. Cost, measured by the test: GO to recall 54 ms for a 50 ms pre-wait, so about 4 ms for the
  crossing on an idle loop. The price: the sequencer's thread must run its event loop, and a busy loop delays cues by as much.
- **Still to check, for the applications**: NyxMap's `EngineSequencerHost` no longer needs to be thread-safe for commands, but its
  `timeScale`/`beatClock` implementations must read no tree. Check it at the NyxMap bump.

### F2 · Layers of fallback virtuals in `SequencerHost` and `Sequencer` — **fixed** (breaking)
`SequencerHost` had a bare-seconds recall, a `…Timed` recall and a `…Timed` recall with a `Preset`, each defaulting to the one below
(26 virtuals); `Sequencer` had `setRecaller` and `setTimedRecaller` wrapping each other. The sequencer called only the `…Timed` ones; the
others were dead weight that hid each other (`-Woverloaded-virtual`). One virtual per operation now, taking the `StepFade`. See `CHANGELOG.md`.

### F3 · `Anim.h` and `Interactions.h` included each other — **fixed** (breaking)
`InteractionStage::curve` was a whole `AnimTrack` (of which only `keys` was ever read, except one editor call) and `AnimTrack` holds
`InteractionStage` filters. The cycle was cut by an `#include` at the bottom of `Anim.h` ("whoever includes one has both"). `curve` is now the keys.

### F4 · Patches found in the history — **one deferred**
- `8e0643c` guards `OscService` callbacks with a `weak_ptr<int>` generation token and queues the Tree's output to the Qt thread when it is called
  from another. The token is legitimate (a Tree's dispatch snapshot can outlive an observer); the "from another thread" branches are now
  unreachable by the Tree's owner rule, since the Tree aborts first. **Deferred**: removing them is right only if no application builds the service on a
  thread other than the Tree's; that is an application audit, not a local change. Same for `onStructure` and the stream callback.
- `c750c41`, `4f34f48`: a lock not held while a port opens; a refresh no longer leaves two pages. Both are root-cause fixes with their test; nothing to change.
- No other commit message of the history names a workaround.

### F5 · No warnings, no sanitizer option, C++ standard declared lower than what is built — **fixed**
`CMAKE_CXX_STANDARD 17` while pxs-core's headers need C++20 (`operator<=>`): it built only because pxs-core's targets demand C++20 and pass
it on. Declared. `PXS_WARNINGS` (on at the top level) and `PXS_WERROR` added, on this repository's own targets only (never pxs-core's or an
application's). `-Wuseless-cast` was **not** turned on: the casts it flags (`qulonglong`, `qint64`) are aliases of the same type on Linux
only, and are needed on Windows and macOS. MSVC keeps its defaults (not verified here).

### F6 · A helper written for an invariant and never called — **fixed**
`everyPatchHasItsPort` (devicemanager_media_test) existed since the test was added and was never called; the assertion it was written
for ("every patch has its port") was never made. It is called at the three places where patches change. An unused `countOf` was removed.

### F7 · Dead code — **fixed**
`stateColor` (widgets/Status.cpp), an unused variable (`TrackRow::showSignals`), an implicit `this` capture deprecated in C++20 (`Client.cpp`).

### F8 · Documentation said the opposite of the code — **fixed**
`docs/architecture.md` and `CMakeLists.txt` said "no pxs-core type or header appears in a pxs-qt header" and "C++17": 50 public headers include
pxs-core's, and it is C++20. Reworded by kind of type (formats converted at the boundary; the shared model appears as it is).

### F9 · Two models of an animation: this layer's and pxs-core's — **done**
`Anim.h`, `Anim.cpp` and `AnimPlayer` (about 640 lines) were a Qt copy of `core::animation` (`Track`, `Animation`, `Player`, JSON). What kept
them was `AnimTrack::hold` (steps) and the events of a colour and of a point's axes. pxs-core now has them: `Track::mode` (`Interpolated`, `Steps`,
`Events`), events for every kind of track, an oscillator never events, a track alone as JSON. Before the copy was deleted, 16 timelines (curves,
steps, events, oscillators with flags left on, colours, points, filters, every loop mode) went through both players and their writes were compared
call for call: three differed (an oscillator left with flags, colour events, events on a point's axis) and were fixed in pxs-core first; then the
copy went. What is here is the JSON in `QJsonObject` (`pxs::timeline::definitionToJson`…), the same text pxs-core writes; `anim_test` keeps
the keys of NyxMap's projects as expectations. The tree of a track exposes `curve/mode` ("interpolate", "steps", "events") in place of the two
booleans `curve/interpolate` and `curve/hold`. `InteractionStage` is pxs-core's `interaction::Stage` too.

### F10 · Aliases and names in the global namespace — **partly done**
`AnimWave`, `AnimLoop`, `AnimState`, `AnimAction`, `AnimKey`, `kAnim*`, `InteractionFilter`, `MathOp` are the application-facing names of
pxs-core's enums and types; `AnimTrack`, `Animation`, `Interaction*` and seven public headers (`SequencerHost.h`, `BeatClock.h`, `Sequencer.h`,
`TimelineHost.h`, `InteractionRunner.h`, `Parameter.h`, `ChangeFeed.h`) are in the global namespace. Counts: about 450 uses in this
repository, about 160 in NyxMap and Synop. They are the vocabulary of the layer, not a shim hiding a rename. A change would be mechanical but
across both, and unverified without NyxMap's build. **Deferred**, and best done once with F9: when `Anim.h` goes, what stays gets `pxs::` in the
same breaking release. Done with F9: `AnimTrack`, `Animation`, `AnimKey`, `AnimWave`, `AnimLoop`, `AnimState`, `AnimAction`, `kAnim*`, `easeCurve` and
`InteractionStage` are gone, the code says pxs-core's names. Left: `InteractionFilter`, `MathOp`, `Interaction*` and the seven headers without a namespace.

### F11 · Very large files — **deferred**
`TimelineEditor.cpp` 2 407 lines, `Sequencer.cpp` 1 489, `Devices.cpp` 1 406, `ControlsPage.h` 1 020 (a page of HTML and JavaScript in a C++
raw string). Not split: the split of a file for its size, with no seam that a test can hold, is churn. `ControlsPage.h` as a Qt resource
would be better, but resources in a *static* library need an explicit initialisation that every consumer would then have to call; that is a
decision for the applications, not a hygiene change.

## Frictions with pxs-core (not corrected from here)
1. ~~`Track` has no *steps* mode~~ — done in pxs-core (`Track::mode`).
2. `tree/model.h` declares `Parameter` but the `Tree` API needs `Parameter::Type`: the common case takes two includes.
3. CHANGELOG's list of moved OSCQuery symbols is not complete (`HttpAnswer`, `defaultExtensionsJson`).
4. `describeJson` moved to the `pxs-core::oscquery` target: a consumer that links only `tree` finds out at link time.
5. C++20 is now required (`Player::Key`'s `operator<=>`), not in the CHANGELOG.
6. A `Tree`'s owner thread is fixed at construction and cannot be handed over; `find` (a read) also needs the owner.
