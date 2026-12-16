# Conventions

These rules apply to every Pixel Stereo application. The mechanisms are in this repository; an application only
passes its own names.

## The application is complete without its interface

The first rule of every Pixel Stereo application. What it does (its parameters, animations, interactions, presets, project file, devices, its
clock, and its network: OSC, OSCQuery, mDNS) lives in pxs-core and runs with no window and no display (`pxs-core::app`, `pxs-headless`). Qt is a
**face** on it: it shows and edits through the tree and the handles, owns no state the application needs, and does not run a network stack or decide
a rate of its own. `pxs::App` is the way in: the core's application, network included, run by Qt's loop on the sockets and the time the core says. An
application has a test with no widget (it starts, answers OSCQuery, takes a write, animates) before its face is written. A feature that only works
through a widget is not finished. The rule is written in pxs-core's `docs/design.md`.

This repository has no network code of its own: the Qt classes that were a second stack (`OscService`, `QueryServer`, `MdnsResponder`) are gone,
and `pxs-core::net` (through `pxs::App`) is the only one. What a toolkit's server had that applications used (an interface of its own, its own HOST_INFO) is
`core::net::ServiceOptions`.

## The application carries its version in its name

| Build | Name |
|---|---|
| a release (the tagged commit, nothing modified; any build made by CI on a tag) | `App 0.2.1` |
| built 3 commits after the 0.2.1 release | `App 0.2.1+3` |
| the same, with changes that are not committed | `App 0.2.1+3+` |

The bundle (`App 0.2.1.app`), the Windows executable and the window title carry that name; the build writes it in
`application.json` (`name`, `version`, `executable`) so that packaging scripts never rebuild it. Use
`pxs_build_suffix()` and `pxs_nearest_release()` from `cmake/PixelStereoBuildId.cmake`, or `scripts/build_id.py` from a Python packager (CI must check out the tags: `fetch-depth: 0`). The number counted from is the
nearest release tag, not a `VERSION` file that can lag behind (the file is synchronised after a release is published).
The suffix is computed when CMake configures. A source archive without Git metadata has no suffix.

## Downloads

Release files are named `<App>-<os>-<arch>-<tag><suffix>`, the same in every application:

| | |
|---|---|
| os | `macos`, `windows`, `linux` (and `android`, `ios`) |
| arch | `arm64`, `x64` (Intel or AMD 64-bit), `universal` for a macOS app holding both |
| tag | the release tag, `v1.2.3` |
| suffix | `.zip` (macOS), `-Setup.exe` (Windows), `.AppImage` / `.tar.gz` / `.deb` (Linux), `.apk`, `-unsigned.ipa` / `.ipa` |

`MyApp-macos-arm64-v0.3.1.zip`, `MyApp-windows-x64-v0.3.1-Setup.exe`, `MyApp-linux-x64-v0.6.8.AppImage`. A build that is
not a release says `dev` in place of the tag. The README download links are rewritten from these names (the script
accepts the older names of releases published before the rule, until a newer release exists).

- **macOS: two zips, `arm64` (Apple Silicon) and `x64` (Intel), each with the application inside; runners `macos-latest` and `macos-15-intel`.** Never a DMG. Qt deployed into the bundle, every Mach-O file and bundle
  signed ad hoc (without a valid signature an Apple Silicon Mac calls the download "damaged"), then
  `ditto -c -k --keepParent` (Python's `zipfile` loses the symlinks the signature depends on). Check the zip, not the
  folder: extract it, `codesign --verify --deep --strict`, launch it. See `scripts/package-macos.sh`.
- **Windows: an installer**, `App-windows-x64-<tag>-Setup.exe`, built with `packaging/windows.nsi`.
  - The user chooses: **all users (the default)**, or only the current user (no administrator rights needed).
    Silent installs: `/S /AllUsers` or `/S /CurrentUser`, and `/D=<dir>` last.
  - **Nothing else to install:** the Visual C++ runtime DLLs (`vcruntime140`, `vcruntime140_1`, `msvcp140`…) are next to
    the executable, from the compiler's `Microsoft.VC*.CRT` redistributable folder. No `vc_redist` installer in the
    package (use `windeployqt --no-compiler-runtime`), no prompt about Visual Studio.
  - The payload goes in `<install dir>\app`, emptied before each install: the executable name carries the version, so an
    upgrade must not leave the previous one beside the new one.
  - The CI installs the result silently in a clean folder and starts what it installed.
- **Linux**: an AppImage and a `tar.gz` where the application has a Linux version; `linux-x64`, and `linux-arm64` for the Raspberry Pi 4 and 5 (64-bit Raspberry Pi OS), which has its own badge (`rpi`).

## The README follows the releases

`<!-- release-downloads:start -->` / `end` markers in the README (graphite platform badges: macOS Apple Silicon, macOS Intel, Windows, Linux), rewritten together with
`VERSION` when a release is published, from the newest release that has every requested file (a release being
uploaded never produces dead links). The application's About box reads its version from the build, so it follows too.
An application only calls the shared workflow:

```yaml
name: Release downloads
on:
  release: { types: [published, edited, deleted] }
  workflow_dispatch:
permissions: { contents: write }
jobs:
  update:
    uses: PixelStereo/pxs-qt/.github/workflows/release-downloads.yml@v0.12.1
    with: { app: MyApp, platforms: "mac,win", pxs-ref: v0.12.1 }   # platforms: mac (Apple Silicon, and Intel when the release has it), mac-arm, mac-intel, win, linux, rpi
```

The script is `scripts/release_downloads.py`; the commit says which release it follows.

## Licence

AGPL-3.0, for the applications and for this repository.

## Parameters

Declared once with `pxs::params`, see `parameters.md`.

## The look

Always dark (never a light theme, never following the system). A palette is a set of colour tokens (`pxs::graphite()`,
a palette of its own); an application's own style sheet is written with the tokens (`@text`, `@muted`, `@fill`, `@border`,
`@focus`…), never with literal colours, and handed to `pxs::apply()`. A button that is on has the accent on its contour; one that stands for a kind with a colour of its own takes that colour instead with `pxs::setButtonColor()`, never with a rule per button in a style sheet. Checkable buttons are named `toggle`, group boxes
`section`, small labels above a control `caption`, so the shared sheet styles them everywhere the same way. Tabs are part of that sheet too (recessed tab, raised selected tab with the accent underline): do not restyle them per application. `pxs::apply()` also sets the Fusion style with the shared check boxes (a dark rounded square, the accent as a filled square when on): every `QCheckBox` and checkable list row looks the same in all the applications, so never restyle `QCheckBox::indicator` in a style sheet and do not subclass a check box to draw one (call `pxs::paintCheck()` for a custom widget). An application that installs a proxy style of its own before `pxs::apply()` keeps it.
