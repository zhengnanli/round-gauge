#!/bin/sh
# Run the tests that need no board: the user interface, the maps, the OBD protocol and the log of the drives.
# Needs a C compiler with #embed (GCC 15, Clang 19, or newer), CMake, zlib, Python 3, and LVGL (see sim/CMakeLists.txt).
set -eu
cd "$(dirname "$0")/.."
mkdir -p sim/out
cmake -S sim -B sim/out > sim/out/log.txt
cmake --build sim/out -j "$(getconf _NPROCESSORS_ONLN)" >> sim/out/log.txt 2>&1 || { grep -E 'error|undefined' sim/out/log.txt; exit 1; }
cd sim/out
python3 ../make_test_map.py testmaps
./sim
./test_obd
./test_trip
./test_sprint
./test_pairing
