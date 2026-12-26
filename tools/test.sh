#!/bin/sh
# Run the tests that need no board: the user interface, the maps, the OBD protocol and the phone app's texts.
# Needs a C compiler, CMake, zlib, Python 3 and Java 17, and LVGL (see sim/CMakeLists.txt).
set -eu
cd "$(dirname "$0")/.."
mkdir -p sim/out
cmake -S sim -B sim/out > sim/out/log.txt
cmake --build sim/out -j "$(getconf _NPROCESSORS_ONLN)" >> sim/out/log.txt 2>&1 || { grep -E 'error|undefined' sim/out/log.txt; exit 1; }
cd sim/out
python3 ../make_test_map.py testmaps
./sim
./test_obd
java=../../phone/app/src/main/java/dev/roundgauge/map
javac -encoding UTF-8 -d classes $java/Turn.java ../../phone/TurnTest.java
java -cp classes TurnTest
