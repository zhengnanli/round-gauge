#!/usr/bin/env python3
"""Send lines to the gauge over USB: send.py time | send.py "F 2" ["F 3" ...]"""
import sys
import time

import serial

port = serial.Serial("/dev/ttyACM0", 115200, timeout=0.2)
for line in sys.argv[1:]:
    if line == "time":
        line = time.strftime("T %H:%M:%S")
    port.write((line + "\n").encode())
    time.sleep(0.2)
