#!/usr/bin/env python3
"""Print the board's serial log for N seconds: read_log.py [seconds] [--reset]"""
import sys
import time

import serial

seconds = float(next((a for a in sys.argv[1:] if a[0] != "-"), 20))
port = serial.Serial("/dev/ttyACM0", 115200, timeout=0.2)
if "--reset" in sys.argv:
    port.dtr = False
    port.rts = True
    time.sleep(0.1)
    port.rts = False
end = time.time() + seconds
while time.time() < end:
    try:
        sys.stdout.write(port.read(4096).decode("utf-8", "replace"))
        sys.stdout.flush()
    except serial.SerialException:  # the USB port drops for a moment on reset
        time.sleep(0.5)
        port = serial.Serial("/dev/ttyACM0", 115200, timeout=0.2)
