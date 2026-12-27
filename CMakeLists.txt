cmake_minimum_required(VERSION 3.21)
project(pxs VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20) # pxs-core is C++20 (its headers use operator<=>): say so here instead of relying on its targets' requirement
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Apple ld resolves archive references regardless of order. Let CMake emit
# each archive once and preserve the first occurrence when supported.
if(APPLE AND POLICY CMP0156)
    cmake_policy(SET CMP0156 NEW)
    if(POLICY CMP0179)
        cmake_policy(SET CMP0179 NEW)
    endif()
endif()

option(PXS_BUILD_TESTS "Build the pxs tests" ${PROJECT_IS_TOP_LEVEL})
option(PXS_WARNINGS "Compile this repository's own targets with -Wall -Wextra and the checks of -Woverloaded-virtual" ${PROJECT_IS_TOP_LEVEL})
option(PXS_WERROR "Make those warnings errors" OFF)
option(PXS_STRICT "Also -Wshadow -Wconversion -Wsign-conversion on this repository's own targets (the flags pxs-core is built with); GCC is warning-free with them, so CI makes them errors there" OFF)

# Build identity helpers (pxs_build_suffix, pxs_nearest_release): include(<pxs>/cmake/PixelStereoBuildId.cmake)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Widgets Network)
find_package(Threads REQUIRED)
find_package(Qt6 6.4 QUIET COMPONENTS WebSockets)
# Devices: what an application drives (OSCQuery found or added, plain OSC, DMX fixtures on 8 or 16 bits, MIDI instruments), the same in
# every application: pxs-core's device model with its transport (OSCQuery clients and discovery, UDP, the universes for the DMX outputs,
# the MIDI ports). From OSCQlock's destinations. Qt Core and Network.
add_library(pxs_devices STATIC src/devices/Devices.cpp src/devices/DevicesReceive.cpp src/devices/DevicesEndpoints.cpp
    src/devices/DevicesOutput.cpp src/devices/DevicesState.cpp src/devices/DevicesInternal.h src/devices/Receivers.cpp src/devices/Receivers.h src/devices/SendState.h src/devices/Transports.h src/devices/pxs/Devices.h)
add_library(pxs::devices ALIAS pxs_devices)
set_target_properties(pxs_devices PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_devices PUBLIC src/devices)
target_link_libraries(pxs_devices PUBLIC pxs-core::device pxs-core::net pxs-core::timecode pxs::params pxs::dmxout Qt6::Core Qt6::Network PRIVATE pxs::oscclient pxs::midi pxs::dmxnet pxs-core::osc pxs-core::dmx pxs-core::tree_osc pxs-core::device_midi)

# SMPTE timecode values, LTC audio encoding and decoding, and MIDI timecode messages.
add_library(pxs_timecode STATIC
    src/timecode/TimecodeOutputs.cpp src/timecode/pxs/TimecodeOutputs.h src/timecode/pxs/LtcOutput.h)
add_library(pxs::timecode ALIAS pxs_timecode)
set_target_properties(pxs_timecode PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_timecode PUBLIC src/timecode)
target_link_libraries(pxs_timecode PUBLIC pxs-core::timecode Qt6::Core PRIVATE pxs::midi)

# The devices on screen: the list and the editor of a device, the same in every application. Qt Widgets.
add_library(pxs_devicesview STATIC
    src/devices/DeviceManagerWindow.cpp src/devices/pxs/DeviceManagerWindow.h
    src/devices/DeviceTargetMenu.cpp src/devices/pxs/DeviceTargetMenu.h)
add_library(pxs::devicesview ALIAS pxs_devicesview)
set_target_properties(pxs_devicesview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pxs_devicesview PUBLIC pxs::devices Qt6::Widgets pxs::widgets pxs::theme PRIVATE pxs::midi)

# The device manager: a rail of pages (OSC, OSCQuery, MIDI, DMX, and the host's own), the same in every application. Qt Widgets.
# Every change of the user is one step of the history; what is sent goes through the router, which knows what is muted.
# The ring of lines a Log page shows (EventLog.h), on its own: an engine writes in it without linking a widget. Qt Core only.
add_library(pxs_eventlog STATIC src/devicemanager/EventLog.cpp src/devicemanager/pxs/devicemanager/EventLog.h)
add_library(pxs::eventlog ALIAS pxs_eventlog)
set_target_properties(pxs_eventlog PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_eventlog PUBLIC src/devicemanager)
target_link_libraries(pxs_eventlog PUBLIC pxs-core::feed Qt6::Core)

add_library(pxs_devicemanager STATIC
    src/devicemanager/Ports.cpp src/devicemanager/History.cpp src/devicemanager/Router.cpp src/devicemanager/Connections.cpp
    src/devicemanager/ListPage.cpp src/devicemanager/Pages.cpp src/devicemanager/OscQueryView.cpp src/devicemanager/Manager.cpp
    src/devicemanager/TimecodeOutputsPage.cpp src/devicemanager/DmxPage.cpp src/devicemanager/DmxOutputs.cpp src/devicemanager/DmxInputs.cpp
    src/devicemanager/Addresses.cpp src/devicemanager/Fixtures.cpp src/devicemanager/PortsPage.cpp
    src/devicemanager/StandardPages.cpp src/devicemanager/pxs/devicemanager/StandardPages.h
    src/devicemanager/LogPage.cpp src/devicemanager/LogMachine.cpp src/devicemanager/pxs/devicemanager/LogPage.h
    src/devicemanager/pxs/devicemanager/Absent.h src/devicemanager/pxs/devicemanager/Addresses.h src/devicemanager/pxs/devicemanager/Fixtures.h src/devicemanager/pxs/devicemanager/PortsPage.h src/devicemanager/pxs/devicemanager/Connections.h src/devicemanager/pxs/devicemanager/Context.h src/devicemanager/pxs/devicemanager/DmxInputs.h src/devicemanager/pxs/devicemanager/DmxOutputs.h src/devicemanager/pxs/devicemanager/DmxPage.h src/devicemanager/pxs/devicemanager/History.h src/devicemanager/pxs/devicemanager/IconRail.h src/devicemanager/pxs/devicemanager/ListPage.h src/devicemanager/pxs/devicemanager/Manager.h src/devicemanager/pxs/devicemanager/OscQueryView.h src/devicemanager/pxs/devicemanager/Pages.h src/devicemanager/pxs/devicemanager/Ports.h src/devicemanager/pxs/devicemanager/ProtocolColor.h src/devicemanager/pxs/devicemanager/RailIcons.h 
    src/devicemanager/pxs/devicemanager/Router.h src/devicemanager/pxs/devicemanager/RowList.h src/devicemanager/pxs/devicemanager/SideFrame.h src/devicemanager/pxs/devicemanager/TimecodeOutputsPage.h)
add_library(pxs::devicemanager ALIAS pxs_devicemanager)
set_target_properties(pxs_devicemanager PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_devicemanager PUBLIC src/devicemanager)
target_link_libraries(pxs_devicemanager PUBLIC pxs::eventlog pxs::devices pxs::oscclient pxs::remoteview pxs::midi pxs::controls pxs::dmxout
    pxs::dmxnet pxs::dmxview pxs::theme pxs::widgets Qt6::Widgets Qt6::Network)

# The timecode and audio pages of the device manager: the clocks (MTC on MIDI ports, LTC on audio outputs, what an application adds, NDI for one),
# the audio devices and their level. They need Qt Multimedia and pxs-core::audio, so only an application that has them gets them.
find_package(Qt6 6.4 QUIET COMPONENTS Multimedia)

# The portable wire formats (OSC, DMX, WebSocket frames) live in pxs-core, a submodule of this repository. This repository
# keeps the Qt-facing API; each target below is an adapter over a pxs-core module. The wire formats are converted at its boundary; the shared
# model (Tree, Parameter, Preset, the interaction and timeline types) is pxs-core's own and appears in its headers.
# An application that already added pxs-core itself shares that one (a second copy would define the targets twice).
# The ports need an RtMidi, which pxs does not carry: an application that has one (it may patch or vendor it) names its target before
# add_subdirectory, set(PXS_RTMIDI_TARGET rtmidi). Otherwise pxs-core's bundled backend when enabled (PXS_CORE_BUILD_RTMIDI), then the
# system package. pxs-core's midi_ports module is built over what is chosen here.
if(NOT TARGET pxs-core::osc)
    if(NOT PXS_RTMIDI_TARGET AND NOT PXS_CORE_BUILD_RTMIDI)
        find_package(RtMidi CONFIG QUIET)
        if(TARGET RtMidi::rtmidi)
            set(PXS_RTMIDI_TARGET RtMidi::rtmidi)
        endif()
    endif()
    if(PXS_RTMIDI_TARGET AND NOT PXS_CORE_RTMIDI_TARGET)
        set(PXS_CORE_RTMIDI_TARGET ${PXS_RTMIDI_TARGET})
    endif()
endif()
if(NOT TARGET pxs-core::osc)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pxs-core/CMakeLists.txt")
        message(FATAL_ERROR "third_party/pxs-core is empty. It is a submodule of this repository's own submodule: run\n"
                            "  git submodule update --init --recursive\n"
                            "(or clone with --recurse-submodules).")
    endif()
    if(TARGET Qt6::Multimedia AND NOT DEFINED PXS_CORE_BUILD_AUDIO)
        set(PXS_CORE_BUILD_AUDIO ON)
    endif()
    add_subdirectory(third_party/pxs-core EXCLUDE_FROM_ALL)
endif()

if(TARGET Qt6::Multimedia AND TARGET pxs-core::audio)
    add_library(pxs_devicemanager_media STATIC
        src/devicemanager/media/Timecodes.cpp src/devicemanager/media/MediaPages.cpp
        src/devicemanager/pxs/devicemanager/Timecodes.h src/devicemanager/pxs/devicemanager/MediaPages.h
        src/devicemanager/pxs/devicemanager/AudioTap.h src/devicemanager/pxs/devicemanager/AudioGen.h)
    add_library(pxs::devicemanager_media ALIAS pxs_devicemanager_media)
    set_target_properties(pxs_devicemanager_media PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(pxs_devicemanager_media PUBLIC pxs::devicemanager pxs::timecode pxs-core::signal Qt6::Multimedia PRIVATE pxs-core::audio)
endif()

# The parent project supplies the NDI and OMT transports for ATC.
if(TARGET pxs::devicemanager_media AND TARGET pxs-av::core AND TARGET pxs-av::ndi AND TARGET pxs-av::omt)
    add_library(pxs_atc STATIC src/atc/AtcOutputs.cpp src/atc/pxs/devicemanager/AtcOutputs.h)
    add_library(pxs::atc ALIAS pxs_atc)
    set_target_properties(pxs_atc PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(pxs_atc PUBLIC src/atc)
    target_link_libraries(pxs_atc PUBLIC pxs::devicemanager_media pxs-av::core PRIVATE pxs-av::ndi pxs-av::omt)
endif()

if(TARGET pxs-core::scenario_runtime)
    # Device-backed show composition and its embeddable editors.
    add_library(pxs_scenario STATIC 
        src/scenario/Scenario.cpp src/scenario/Document.cpp src/scenario/Explain.cpp src/scenario/Rules.h src/scenario/pxs/Scenario.h
        src/scenario/ViewKit.cpp src/scenario/ViewKit.h src/scenario/Dialogs.cpp src/scenario/SetupView.cpp src/scenario/TimelineViews.cpp
        src/scenario/SequenceEditor.cpp src/scenario/RuleViews.cpp src/scenario/ScoreView.cpp src/scenario/MonitorViews.cpp
        src/scenario/Graph.cpp src/scenario/Trace.cpp)
    add_library(pxs::scenario ALIAS pxs_scenario)
    set_target_properties(pxs_scenario PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
    target_include_directories(pxs_scenario PUBLIC src/scenario)
    target_link_libraries(pxs_scenario PRIVATE pxs::widgets pxs::presetview PUBLIC pxs-core::scenario_runtime pxs::sequenceview pxs::timelineview pxs::devicemanager pxs::devicesview)
endif()

if(PXS_BUILD_TESTS)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
endif()

# The bridge to pxs-core's portable types (QVariant <-> Value, QString <-> UTF-8, QJson <-> JSON text, the OSC message of the Qt API <-> pxs-core's):
# what an application that moves to pxs::core::tree uses at its edges. Its header names pxs-core's types, so pxs-core is PUBLIC here.
add_library(pxs_convert STATIC src/convert/Convert.cpp src/convert/pxs/Convert.h)
add_library(pxs::convert ALIAS pxs_convert)
target_include_directories(pxs_convert PUBLIC src/convert)
target_link_libraries(pxs_convert PUBLIC pxs-core::tree pxs-core::value pxs-core::osc Qt6::Core)

# Parameters and the address space live in pxs-core (pxs::core::tree: no Qt). This is their Qt face, for an application written on Qt types:
# The application's change feed and ParamInfo (pxs-core's, with UTF-8 text): a parameter is pxs-core's, there is no Qt face of it.
add_library(pxs_params INTERFACE) # ParamInfo, and the application's change feed (headers only)
add_library(pxs::params ALIAS pxs_params)
target_include_directories(pxs_params INTERFACE src/params)
target_link_libraries(pxs_params INTERFACE pxs-core::tree pxs-core::feed pxs::convert Qt6::Core)

# The look: colour tokens, dark palettes, the style sheet every application shares
add_library(pxs_theme STATIC src/theme/Theme.cpp src/theme/pxs/Theme.h src/theme/pxs/Popup.h src/theme/pxs/Speed.h)
add_library(pxs::theme ALIAS pxs_theme)
target_include_directories(pxs_theme PUBLIC src/theme)
target_link_libraries(pxs_theme PUBLIC Qt6::Widgets)

# The application menu and the File menu every application has (Settings, Check for Updates, New, Open, Open Recent, Close, Save, Save As),
# and the update check against the application's GitHub Releases. Qt Widgets and Network.
add_library(pxs_appmenu STATIC src/appmenu/AppMenu.cpp src/appmenu/UpdateChecker.cpp src/appmenu/UpdateInstaller.cpp src/appmenu/pxs/AppMenu.h src/appmenu/pxs/UpdateChecker.h src/appmenu/pxs/UpdateInstaller.h)
add_library(pxs::appmenu ALIAS pxs_appmenu)
set_target_properties(pxs_appmenu PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_appmenu PUBLIC src/appmenu)
target_link_libraries(pxs_appmenu PUBLIC Qt6::Widgets Qt6::Network)

add_library(pxs_tree INTERFACE)
add_library(pxs::tree ALIAS pxs_tree)
target_link_libraries(pxs_tree INTERFACE pxs::params)

# There is no network code in this repository: an application's OSC, OSCQuery, WebSocket and mDNS are pxs-core::net's (pxs::App runs it on Qt's loop)

# Widgets used by several applications: the slider field (drag, type, snap) and the color picker
# An application in a few lines: pxs-core's app::App (its network included) run by Qt's loop
add_library(pxs_app STATIC src/app/App.cpp src/app/pxs/App.h src/app/LoopPump.cpp src/app/pxs/LoopPump.h)
add_library(pxs::app ALIAS pxs_app)
set_target_properties(pxs_app PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_app PUBLIC src/app)
target_link_libraries(pxs_app PUBLIC pxs::tree Qt6::Core pxs-core::app)

add_library(pxs_widgets STATIC src/widgets/Fields.cpp src/widgets/Fields.h src/widgets/SliderField.h
    src/widgets/ColorPicker.cpp src/widgets/ColorPicker.h src/widgets/Status.cpp src/widgets/pxs/Status.h
    src/widgets/ChainCards.cpp src/widgets/pxs/ChainCards.h
    src/widgets/FoldBox.cpp src/widgets/pxs/FoldBox.h
    src/widgets/ResetLabel.cpp src/widgets/pxs/ResetLabel.h
    src/widgets/pxs/FieldBinder.h
    src/widgets/ValueFields.cpp src/widgets/pxs/ValueFields.h
    src/widgets/RowWidgets.cpp src/widgets/pxs/RowWidgets.h)
add_library(pxs::widgets ALIAS pxs_widgets)
set_target_properties(pxs_widgets PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_widgets PUBLIC src/widgets)
target_link_libraries(pxs_widgets PUBLIC Qt6::Widgets pxs::theme pxs-core::tree pxs-core::ui)
target_sources(pxs_widgets PRIVATE src/widgets/FadeBar.cpp src/widgets/pxs/FadeBar.h
    src/coreui/UiPainter.cpp src/coreui/pxs/UiPainter.h)
target_include_directories(pxs_widgets PUBLIC src/coreui)

# The Qt host of pxs-core's shared widgets: their events, painting, text entry, menus and color picker
add_library(pxs_coreui STATIC src/coreui/SurfaceWidget.cpp src/coreui/pxs/SurfaceWidget.h)
add_library(pxs::coreui ALIAS pxs_coreui)
set_target_properties(pxs_coreui PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pxs_coreui PUBLIC pxs::widgets pxs::theme pxs-core::ui Qt6::Widgets)

# Audio effects chain, shared numeric fields and interactive filter response. DSP stays in the host.
add_library(pxs_effectsview STATIC src/effectsview/EffectsView.cpp src/effectsview/pxs/EffectsView.h)
add_library(pxs::effectsview ALIAS pxs_effectsview)
set_target_properties(pxs_effectsview PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_effectsview PUBLIC src/effectsview)
target_link_libraries(pxs_effectsview PUBLIC pxs::widgets pxs::theme Qt6::Widgets)

# Animation of any number: the right-click Animate menu on the fields an application hands over (the numbers of a view, with their
# address), over pxs-core's animation registry. Optional: a view that is given no binder shows no animation.
add_library(pxs_animview STATIC src/animview/AnimationBinder.cpp src/animview/pxs/AnimationBinder.h)
add_library(pxs::animview ALIAS pxs_animview)
set_target_properties(pxs_animview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_animview PUBLIC src/animview)
target_link_libraries(pxs_animview PUBLIC pxs::widgets pxs-core::animation pxs-core::tree Qt6::Widgets)

# Interactions: a value driven from outside (a key, a MIDI controller, an OSC message, a signal) through a chain of
# filters (remap, average, attack-release, curve, threshold, toggle, envelope…), with pick-up and an Action mode; the
# graph of them. Qt Core only.
add_library(pxs_interaction STATIC src/interaction/Interactions.cpp src/interaction/Anim.cpp src/interaction/TimelineTree.cpp src/interaction/TimelineTree.h src/interaction/Interactions.h
    src/interaction/InteractionGraph.h src/interaction/Anim.h)
add_library(pxs::interaction ALIAS pxs_interaction)
target_include_directories(pxs_interaction PUBLIC src/interaction)
target_link_libraries(pxs_interaction PUBLIC Qt6::Core pxs-core::timeline pxs-core::animation pxs-core::filter pxs-core::interaction pxs::params PRIVATE pxs-core::device)

# Sequences, the cue lists of a show: ordered steps that recall a snapshot or a preset or drive a timeline, played by GO,
# with their waits, follows, groups, tracking and clocks. All of that is pxs-core's (pxs-core::sequence): this is its Qt face, with the
# signals of its changes and the timer that moves its time (Sequencer.h), and the musical clock with the application's change feed (BeatClock.h)
add_library(pxs_sequence STATIC src/sequence/Sequencer.cpp src/sequence/BeatClock.cpp src/sequence/TimeText.cpp src/sequence/pxs/TimeText.h src/sequence/pxs/Sequencer.h src/sequence/pxs/BeatClock.h)
add_library(pxs::sequence ALIAS pxs_sequence)
set_target_properties(pxs_sequence PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_sequence PUBLIC src/sequence)
target_link_libraries(pxs_sequence PUBLIC pxs-core::sequence pxs::params Qt6::Core)

# A sequence as a cue list on screen, for an application whose steps drive timelines (OSCQlock): GO, the step on standby, the times
# of the steps on their way in their colours, undo steps. Qt Widgets
add_library(pxs_sequenceview STATIC src/sequenceview/SequenceView.cpp src/sequenceview/StepClipboard.cpp src/sequenceview/LibraryRail.cpp src/sequenceview/SnapshotView.cpp
    src/sequenceview/pxs/DocumentEdit.h src/sequenceview/pxs/SequenceView.h src/sequenceview/pxs/StepClipboard.h src/sequenceview/pxs/LibraryRail.h src/sequenceview/pxs/LibraryTree.h src/sequenceview/pxs/SnapshotView.h)
add_library(pxs::sequenceview ALIAS pxs_sequenceview)
target_link_libraries(pxs_sequenceview PUBLIC pxs::theme)
set_target_properties(pxs_sequenceview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_sequenceview PUBLIC src/sequenceview)
target_link_libraries(pxs_sequenceview PUBLIC pxs::sequence Qt6::Widgets)

# Preset management and recall view (library of presets, scope inspection and live tree capture)
add_library(pxs_presetview STATIC src/presetview/PresetView.cpp src/presetview/pxs/PresetView.h)
add_library(pxs::presetview ALIAS pxs_presetview)
set_target_properties(pxs_presetview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_presetview PUBLIC src/presetview)
target_link_libraries(pxs_sequenceview PRIVATE pxs::presetview)
target_link_libraries(pxs_presetview PUBLIC pxs::interaction pxs::tree pxs::params pxs::theme Qt6::Widgets)
target_link_libraries(pxs_presetview PRIVATE pxs::remoteview)

# Expose an interface's own widgets (check box, number field, menu, text field, button) as parameters and messages
add_library(pxs_bind STATIC src/bind/Bind.cpp src/bind/pxs/Bind.h)
add_library(pxs::bind ALIAS pxs_bind)
set_target_properties(pxs_bind PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_bind PUBLIC src/bind)
target_link_libraries(pxs_bind PUBLIC pxs::tree pxs::widgets)

# Controls: the model of a control (kinds, JSON, its place on the page) and the page an application serves for them: a free grid,
# pages for the groups, Edit mode, SVG widgets, and the server (HTTP and WebSocket) that gives a page its controls. Qt Core and Network.
add_library(pxs_controls STATIC src/controls/Server.cpp src/controls/pxs/Server.h src/controls/pxs/ControlsPage.h)
add_library(pxs::controls ALIAS pxs_controls)
set_target_properties(pxs_controls PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_controls PUBLIC src/controls src/theme)
target_link_libraries(pxs_controls PUBLIC pxs-core::controls Qt6::Core Qt6::Network)

# DMX over the network: the frames of Art-Net and sACN, encoded and decoded. Qt Core only.
add_library(pxs_dmx INTERFACE) # the names of pxs-core's DMX frame (headers only)
add_library(pxs::dmx ALIAS pxs_dmx)
target_include_directories(pxs_dmx INTERFACE src/dmx)
target_link_libraries(pxs_dmx INTERFACE Qt6::Core pxs-core::dmx)

# DMX on the network: a Monitor (Art-Net and sACN in, what each source sends, the merge of the sources) and a Transmitter.
add_library(pxs_dmxnet STATIC src/dmx/DmxNet.cpp src/dmx/pxs/DmxNet.h)
add_library(pxs::dmxnet ALIAS pxs_dmxnet)
set_target_properties(pxs_dmxnet PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_link_libraries(pxs_dmxnet PUBLIC pxs::dmx pxs-core::dmx_net Qt6::Network)

# The DMX outputs of an application: settings, routing, and the Sender that streams the universes on a thread of its own. Art-Net and sACN.
add_library(pxs_dmxout INTERFACE)
add_library(pxs::dmxout ALIAS pxs_dmxout)
target_include_directories(pxs_dmxout INTERFACE src/dmxout)
target_link_libraries(pxs_dmxout INTERFACE pxs::dmx pxs-core::dmx_net Qt6::Network)

# DMX on screen: the grid of 512 channels with its editor (the network's level above the level to send). Qt Widgets.
add_library(pxs_dmxview STATIC src/dmxview/ChannelGrid.cpp src/dmxview/LevelControl.cpp src/dmxview/pxs/ChannelGrid.h src/dmxview/pxs/LevelControl.h)
add_library(pxs::dmxview ALIAS pxs_dmxview)
target_link_libraries(pxs_dmxview PUBLIC pxs::theme)
set_target_properties(pxs_dmxview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_dmxview PUBLIC src/dmxview)
target_link_libraries(pxs_dmxview PUBLIC Qt6::Widgets)

# Curves on screen: the keys of an animation track (click, drag, draw, easings, Bézier) and the ADSR envelope to take in the hand. Qt Widgets.
add_library(pxs_curveview STATIC src/curveview/CurveLane.cpp src/curveview/pxs/CurveLane.h src/curveview/pxs/CurveScale.h src/curveview/pxs/AdsrCurve.h)
add_library(pxs::curveview ALIAS pxs_curveview)
target_link_libraries(pxs_curveview PUBLIC pxs::theme)
set_target_properties(pxs_curveview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_curveview PUBLIC src/curveview)
target_link_libraries(pxs_curveview PUBLIC pxs::interaction pxs::theme Qt6::Widgets)

# The chain of filters of one signal on screen: cards to fold, move by drag and set, with the signal before and after. Qt Widgets.
add_library(pxs_filterview STATIC src/filterview/FilterEditor.cpp src/filterview/pxs/FilterEditor.h
    src/filterview/TargetChooser.cpp src/filterview/pxs/TargetChooser.h)
add_library(pxs::filterview ALIAS pxs_filterview)
set_target_properties(pxs_filterview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_filterview PUBLIC src/filterview)
target_link_libraries(pxs_filterview PUBLIC pxs::interaction pxs::widgets pxs::curveview Qt6::Widgets)

# The editor of a timeline : its transport, its ruler and zoom, and a row per track (keys or a wave, colours, events, points,
# filters), on what an application tells it through a Host. Qt Widgets.
add_library(pxs_timelineview STATIC src/timelineview/AnimEditor.cpp src/timelineview/TrackRow.cpp src/timelineview/EventLane.cpp src/timelineview/ColorLane.cpp src/timelineview/KeyLane.cpp src/timelineview/TimeRuler.cpp src/timelineview/XyPathPreview.cpp src/timelineview/Menus.cpp src/timelineview/TimelineInternal.h src/timelineview/pxs/TimelineEditor.h)
add_library(pxs::timelineview ALIAS pxs_timelineview)
target_link_libraries(pxs_timelineview PUBLIC pxs::theme)
set_target_properties(pxs_timelineview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_timelineview PUBLIC src/timelineview)
target_link_libraries(pxs_timelineview PUBLIC pxs::interaction pxs::params pxs::curveview pxs::widgets pxs::filterview Qt6::Widgets)


# MIDI: the messages as interaction events (parse, build, learn) and the inputs to listen to. The ports are pxs-core's (module
# pxs-core::midi_ports): its RtMidi is chosen where pxs-core is added (above).
add_library(pxs_midi STATIC src/midi/MidiMessage.cpp src/midi/pxs/Midi.h)
add_library(pxs::midi ALIAS pxs_midi)
set_target_properties(pxs_midi PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_midi PUBLIC src/midi)
target_link_libraries(pxs_midi PUBLIC pxs::interaction pxs-core::midi_ports Qt6::Core PRIVATE pxs-core::midi)

# OSCQuery client: reads a device's tree, follows its values (pxs-core's net::OscQueryClient on the application's loop: WebSocket LISTEN, else polled),
# writes over OSC, and offers the device to the controls as a ParameterSource.
add_library(pxs_oscclient STATIC src/oscclient/Client.cpp src/oscclient/pxs/Client.h src/oscclient/pxs/RemoteSource.h)
add_library(pxs::oscclient ALIAS pxs_oscclient)
set_target_properties(pxs_oscclient PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_oscclient PUBLIC src/oscclient)
target_link_libraries(pxs_oscclient PUBLIC pxs::params pxs::controls pxs-core::oscquery pxs-core::net pxs-core::mdns Qt6::Core)

# The widgets of a node of an OSCQuery device, for every type it can announce
add_library(pxs_remoteview STATIC src/remoteview/NodeEditor.cpp src/remoteview/ArgumentsEditor.cpp
    src/remoteview/pxs/ArgumentsEditor.h src/remoteview/pxs/NodeEditor.h)
add_library(pxs::remoteview ALIAS pxs_remoteview)
set_target_properties(pxs_remoteview PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(pxs_remoteview PUBLIC src/remoteview)
target_link_libraries(pxs_remoteview PUBLIC pxs::oscclient pxs::controls pxs::widgets Qt6::Widgets PRIVATE pxs::coreui)

if(PXS_BUILD_TESTS)
    enable_testing()
    # The test test/<name>_test.cpp, with the libraries it links: the executable pxs_<name>_test, known to ctest as <name>
    function(pxs_test name)
        add_executable(pxs_${name}_test test/${name}_test.cpp)
        set_target_properties(pxs_${name}_test PROPERTIES AUTOMOC ON)
        target_include_directories(pxs_${name}_test PRIVATE test)
        target_link_libraries(pxs_${name}_test PRIVATE ${ARGN})
        add_test(NAME ${name} COMMAND pxs_${name}_test)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
    endfunction()
    pxs_test(controls_page pxs::controls)
    pxs_test(appmenu pxs::appmenu Qt6::Test)
    pxs_test(dmxnet pxs::dmxnet)
    pxs_test(filterview pxs::filterview Qt6::Test)
    pxs_test(effectsview pxs::effectsview Qt6::Test)
    pxs_test(animview pxs::animview pxs::effectsview Qt6::Test)
    pxs_test(dmxview pxs::dmxview Qt6::Test)
    pxs_test(dmxout pxs::dmxout pxs::dmxnet)
    pxs_test(midi pxs::midi)
    set_tests_properties(midi PROPERTIES TIMEOUT 60) # a deadlock fails instead of hanging
    if(APPLE)
        target_link_libraries(pxs_midi_test PRIVATE "-framework CoreFoundation")
    endif()
    pxs_test(devices pxs::devicesview pxs::oscclient pxs::midi pxs::app pxs-core::mdns Qt6::Test)
    if(TARGET pxs_scenario)
        pxs_test(scenario pxs::scenario pxs::app Qt6::Test)
        pxs_test(oscquery_load pxs::scenario pxs::app pxs::oscclient)
        set_tests_properties(oscquery_load PROPERTIES TIMEOUT 35)
    endif()
    pxs_test(coreui pxs::coreui Qt6::Test)
    pxs_test(devicemanager pxs::devicemanager pxs::oscclient pxs::tree pxs::app Qt6::Test)
    if(TARGET pxs_atc)
        pxs_test(atc pxs::atc)
    endif()
    if(TARGET pxs_devicemanager_media)
        pxs_test(devicemanager_media pxs::devicemanager_media pxs::app Qt6::Test)
    endif()
    pxs_test(oscclient pxs::oscclient pxs::tree pxs::app pxs-core::mdns)
    if(Qt6WebSockets_FOUND) # a device that pushes: the test stands in for its WebSocket
        target_link_libraries(pxs_oscclient_test PRIVATE Qt6::WebSockets)
        target_compile_definitions(pxs_oscclient_test PRIVATE PXS_HAS_WEBSOCKETS)
    endif()
    pxs_test(remoteview pxs::remoteview pxs::app)
    pxs_test(controls_server pxs::controls)
    pxs_test(params pxs::params)
    pxs_test(convert pxs::convert)
    pxs_test(oscquery_spec pxs::tree pxs-core::oscquery Qt6::Core)
    if(Qt6WebSockets_FOUND)
        pxs_test(websocket pxs::app Qt6::WebSockets Qt6::Network)
    endif()
    pxs_test(app pxs::app pxs::bind Qt6::Network)
    add_executable(pxs_example_lights examples/lights.cpp)
    target_link_libraries(pxs_example_lights PRIVATE pxs::app pxs::bind pxs::coreui pxs::widgets pxs::theme)
    # Every shared widget, on the pages of pxs-core's own gallery
    get_target_property(pxs_core_dir pxs-core::ui SOURCE_DIR)
    add_executable(pxs_example_gallery examples/gallery.cpp "${pxs_core_dir}/examples/widgets/gallery.cpp")
    target_include_directories(pxs_example_gallery PRIVATE "${pxs_core_dir}/examples/widgets")
    target_link_libraries(pxs_example_gallery PRIVATE pxs::coreui pxs::widgets pxs::theme)
    if(TARGET pxs::devicemanager_media) # the sound card: LTC, the Timecode and Audio pages
        add_executable(pxs_example_timecoder examples/timecoder.cpp)
        target_link_libraries(pxs_example_timecoder PRIVATE pxs::app pxs::bind pxs::theme pxs::timecode pxs-core::audio)
        add_executable(pxs_example_devices examples/devices.cpp)
        target_link_libraries(pxs_example_devices PRIVATE pxs::app pxs::devicemanager_media pxs::theme)
        set_target_properties(pxs_example_devices PROPERTIES OUTPUT_NAME "Device Manager") # what macOS calls it in its menu
    endif()
    pxs_test(bind pxs::bind pxs-core::oscquery)
    pxs_test(interaction_graph pxs::interaction)
    add_executable(curve_span_bench EXCLUDE_FROM_ALL test/curve_span_bench.cpp)
    target_link_libraries(curve_span_bench PRIVATE pxs::curveview)
    pxs_test(timelineview pxs::timelineview)
    pxs_test(anim pxs::interaction)
    pxs_test(sequence pxs::sequence)
    pxs_test(sequenceview pxs::sequenceview Qt6::Test)
    pxs_test(presetview pxs::presetview pxs::widgets Qt6::Test)
    pxs_test(interaction pxs::interaction)
    pxs_test(theme pxs::theme)
    pxs_test(widgets pxs::widgets)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_FOUND)
        add_test(NAME design_tokens COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_design_tokens.py)
    endif()
    # The Windows installer still compiles, where NSIS is there (what it does is only seen on Windows)
    find_program(PXS_MAKENSIS makensis)
    if(PXS_MAKENSIS)
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/nsis/payload/App.exe "")
        add_test(NAME windows_installer COMMAND ${PXS_MAKENSIS} -WX -DPRODUCT=App -DAPP_VERSION=1.2.3 -DAPP_EXE=App.exe
                 -DPAYLOAD=${CMAKE_CURRENT_BINARY_DIR}/nsis/payload -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/nsis/App-Setup.exe
                 ${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows.nsi)
        set_tests_properties(windows_installer PROPERTIES ENVIRONMENT "LC_ALL=en_US.UTF-8")
    endif()
    add_test(NAME build_id COMMAND ${CMAKE_COMMAND} -DPXS_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
             -P ${CMAKE_CURRENT_SOURCE_DIR}/test/build_id_test.cmake)
endif()

# Warnings, on this repository's own targets only (never pxs-core's, never an application's). GCC and Clang; MSVC keeps its defaults.
# -Wmissing-field-initializers is off: the aggregates of this code are written with the members that matter.
if(PXS_WARNINGS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    get_directory_property(_pxs_targets BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _pxs_targets)
        get_target_property(_type ${_target} TYPE)
        if(_type STREQUAL "INTERFACE_LIBRARY")
            continue()
        endif()
        target_compile_options(${_target} PRIVATE -Wall -Wextra -Wnon-virtual-dtor -Woverloaded-virtual -Wno-missing-field-initializers)
        if(PXS_STRICT)
            target_compile_options(${_target} PRIVATE -Wshadow -Wconversion -Wsign-conversion)
            # GCC 12 reports std::string::operator=(const char *) as an overlapping memcpy (GCC bug 105329), fixed in 13
            if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
                target_compile_options(${_target} PRIVATE -Wno-restrict)
            endif()
        endif()
        if(PXS_WERROR)
            target_compile_options(${_target} PRIVATE -Werror)
        endif()
    endforeach()
endif()
