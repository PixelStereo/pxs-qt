#!/bin/sh
# Builds Lookoutix and opens it: ./example/build.sh   (CMAKE_PREFIX_PATH=... if Qt is not found)
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$root" -B "$root/build-example" -DPXS_BUILD_EXAMPLES=ON -DPXS_BUILD_TESTS=OFF ${CMAKE_PREFIX_PATH:+-DCMAKE_PREFIX_PATH="$CMAKE_PREFIX_PATH"} >/dev/null
cmake --build "$root/build-example" --target Lookoutix -j"$(getconf _NPROCESSORS_ONLN)"
case $(uname) in Darwin) open "$root/build-example/example/Lookoutix.app";; *) "$root/build-example/example/Lookoutix";; esac
