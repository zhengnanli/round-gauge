#!/bin/sh
# Build, install, and check for 12 s that the board starts once and does not restart.
# Needs a shell with ESP-IDF loaded.
set -eu
cd "$(dirname "$0")/.."
idf.py build > build/log.txt 2>&1 || { grep -hoE '[^ ]*(error|undefined).*' build/log.txt; exit 1; }
idf.py -p /dev/ttyACM0 flash > build/flash.txt 2>&1 || { tail -5 build/flash.txt; exit 1; }
python - <<'PY'
import re, sys, time
import serial
port = serial.Serial("/dev/ttyACM0", 115200, timeout=0.1)
port.dtr = False
port.rts = True
time.sleep(0.1)
port.rts = False
log, end = b"", time.time() + 12
while time.time() < end:
    log += port.read(4096)
text = log.decode("utf-8", "replace")
starts = text.count("rst:0x")
bad = re.findall(r"^.*(?:assert|Guru|abort|E \(\d+\)|Backtrace).*$", text, re.M)
print("\n".join(bad[:8]))
sys.exit(f"The board started {starts} times" if starts != 1 or bad else print("Installed. The board started once, without errors."))
PY
