#!/usr/bin/env python3
"""Save what the panel shows: screenshot.py out.ppm ["command to send first" ...]"""
import re
import sys
import time

import serial

N = 466
port = serial.Serial("/dev/ttyACM0", 115200, timeout=1, write_timeout=3)
for line in sys.argv[2:]:
    port.write((line + "\n").encode())
    time.sleep(0.8)
for _ in range(3):  # USB loses a row now and then
    port.reset_input_buffer()
    port.write(b"S\n")
    text = b""
    end = time.time() + 15
    while b"ROW %d " % (N - 1) not in text[-6000:-1900] and time.time() < end:
        text += port.read(max(1, port.in_waiting))  # large reads: the board does not wait for us
    rows = {int(y): row for y, row in re.findall(rb"ROW (\d+) ([0-9a-f]{%d})\s" % (4 * N), text)}
    if len(rows) == N:
        break
else:
    sys.exit(f"Only {len(rows)} of {N} rows arrived")
with open(sys.argv[1], "wb") as f:
    f.write(b"P6 %d %d 255\n" % (N, N))
    for y in range(N):
        for x in range(N):
            p = int(rows[y][4 * x:4 * x + 4], 16)
            f.write(bytes(((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31)))
