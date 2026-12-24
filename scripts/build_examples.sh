#!/usr/bin/env bash
# Builds the example applications of examples/ into build/examples, with MIDI (the bundled RtMidi).
# Usage: scripts/build_examples.sh [run <lights|gallery|timecoder|devices>]
# Qt is found by CMake; elsewhere than Homebrew, say where it is: CMAKE_PREFIX_PATH=/path/to/Qt/6.x/<kit>
# timecoder and devices need Qt Multimedia: without it they are left out.
set -euo pipefail
cd "$(dirname "$0")/.."

case "${1:-} ${2:-}" in
    " " | "run lights" | "run gallery" | "run timecoder" | "run devices") ;;
    *) sed -n '2,5p' "$0" >&2; exit 2 ;;
esac

if [ -z "${CMAKE_PREFIX_PATH:-}" ] && command -v brew >/dev/null && brew --prefix qt >/dev/null 2>&1; then
    export CMAKE_PREFIX_PATH="$(brew --prefix qt)"
fi

git submodule update --init --recursive
build=build/examples
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DPXS_BUILD_TESTS=ON -DPXS_CORE_BUILD_RTMIDI=ON
targets=$(cmake --build "$build" --target help | grep -oE 'pxs_example_[a-z]+' | sort -u)
# shellcheck disable=SC2086 # one word for each target
cmake --build "$build" --parallel --target $targets

echo
# devices is the program "Device Manager"
program() { if [ "$1" = devices ]; then echo "$build/Device Manager"; else echo "$build/pxs_example_$1"; fi; }
for t in $targets; do echo "Built: $(program "${t#pxs_example_}")"; done
if [ "${1:-}" = run ]; then exec "$(program "$2")"; fi
