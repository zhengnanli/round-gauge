#!/usr/bin/env python3
"""Copy the logs of the drives from the gauge over USB: get_logs.py [folder] [--last N] [--list]

Logs that are already in the folder with their full size are skipped. Needs pyserial."""
import argparse
import base64
import re
import sys
import time
import zlib
from pathlib import Path

import serial

BLOCK = 64 * 1024


def lines(port, command, end):
    """Send a command and give the lines of its answer."""
    port.reset_input_buffer()
    port.write(f"\n{command}\n".encode())
    quiet = time.time() + 5
    while time.time() < quiet:
        line = port.readline().decode("ascii", "replace").strip()
        if end in line:
            yield line
            return
        if line:
            yield line
        if line.startswith("LOG"):
            quiet = time.time() + 5
    raise TimeoutError("The gauge does not answer")


def catalog(port):
    for _ in range(5):  # USB can lose a line
        logs, count = [], None
        for line in lines(port, "Z", "LOGS END"):
            if found := re.fullmatch(r"LOG (\d{6}[\w-]*\.csv) (\d+)", line, re.I):
                logs.append((found[1], int(found[2])))
            elif found := re.search(r"LOGS END (\d+)$", line):
                count = int(found[1])
        if count == len(logs):
            return sorted(logs)
    raise TimeoutError("The list of the logs did not arrive whole")


def block(port, name, at, size):
    data = b""
    for line in lines(port, f"Z {name} {at}", "LOGDATA END"):
        part = line.split()
        if len(part) != 4 or part[0] != "LOGDATA" or int(part[1]) != at + len(data):
            continue  # a message of the firmware, or a line after a lost one
        try:
            raw = base64.b64decode(part[3], validate=True)
        except ValueError:
            continue
        if zlib.crc32(raw) == int(part[2], 16):
            data += raw
    return data[:size]


def fetch(port, name, size):
    data, failures = b"", 0
    while len(data) < size:
        more = block(port, name, len(data), size - len(data))
        failures = 0 if more else failures + 1
        if failures == 5:
            raise TimeoutError(f"{name}: no data after {len(data)} bytes")
        data += more
        if sys.stderr.isatty():
            print(f"\r{name}  {100 * len(data) // size} %", end="", file=sys.stderr)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", nargs="?", default="logs", type=Path)
    parser.add_argument("--last", type=int, help="only the newest N logs")
    parser.add_argument("--list", action="store_true", help="show the logs, copy nothing")
    parser.add_argument("--port", default="/dev/ttyACM0")
    args = parser.parse_args()
    with serial.Serial(args.port, 115200, timeout=0.5) as port:
        logs = catalog(port)
        if args.last:
            logs = logs[-args.last:]
        if args.list or not logs:
            for name, size in logs:
                print(f"{size:>10}  {name}")
            print(f"{len(logs)} logs")
            return
        args.folder.mkdir(parents=True, exist_ok=True)
        for name, size in logs:
            path = args.folder / name
            if path.exists() and path.stat().st_size >= size:
                continue
            path.write_bytes(fetch(port, name, size))
            print(f"\r{path}  {size} bytes")


if __name__ == "__main__":
    main()
