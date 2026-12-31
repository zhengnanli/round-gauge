#!/usr/bin/env python3
"""Ask the car through the gauge, which is on USB and connected to the adapter. It only reads (services 01, 09 and 22).

  ask_car.py 7E0 010C 221E23                 the replies of the engine computer
  ask_car.py 726 22C100-22C1FF               which requests of this range a module answers, about 6 a second
  ask_car.py --watch 60 726 22C150 22C154    for 60 s, what changes while somebody works a switch, a door or a light

Needs pyserial, and the ignition on. The replies can hold the VIN and other private data of the car.
"""
import argparse
import re
import sys
import time

import serial

EACH = 16  # requests in one line


def spread(texts):
    for text in texts:
        first, _, last = text.upper().partition("-")
        width = len(first)
        for n in range(int(first, 16), int(last or first, 16) + 1):
            yield f"{n:0{width}X}"


def ask(port, module, requests):
    """{request: data in hex} of those that the car answers"""
    port.reset_input_buffer()
    port.write(f"A {module} {' '.join(requests)}\n".encode())
    found, seen, text, end = {}, 0, "", time.time() + 5 + len(requests)
    while seen < len(requests):
        if time.time() > end:
            sys.exit("No reply. Is the gauge connected to the car, with the newest firmware?")
        *lines, text = (text + port.read(max(1, port.in_waiting)).decode("ascii", "replace")).split("\n")
        for line in lines:
            if "ASK no car" in line or "ASK refused" in line:
                sys.exit("The gauge is not connected to the car" if "no car" in line else "The gauge sends only requests that read: 01, 09 and 22")
            if m := re.search(r"ASK (\w+) (\w+): (.*)", line):
                seen += 1
                reply = "".join(m[3].split()).upper()
                prefix = f"{int(m[2][0], 16) + 4:X}{m[2][1:]}"
                if prefix in reply:
                    found[m[2]] = reply.split(prefix, 1)[1].rstrip(">")
    return found


def ask_all(port, module, requests):
    found = {}
    for i in range(0, len(requests), EACH):
        found |= ask(port, module, requests[i:i + EACH])
    return found


def bits(a, b):
    if len(a) != len(b) or not re.fullmatch("[0-9A-F]+", a + b):
        return ""
    changed = int(a, 16) ^ int(b, 16)
    return "bits " + " ".join(str(i) for i in range(4 * len(a)) if changed >> i & 1)  # 0 is the last bit of the reply


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("module", help="its address, such as 7E0 for the engine")
    p.add_argument("requests", nargs="+", help="22C150, or a range 22C100-22C1FF")
    p.add_argument("--watch", type=float, metavar="SECONDS")
    p.add_argument("--port", default="/dev/ttyACM0")
    a = p.parse_args()
    port, module = serial.Serial(a.port, 115200, timeout=0.1, write_timeout=3), a.module.upper()
    last = ask_all(port, module, list(spread(a.requests)))
    for request, data in last.items():
        print(module, request, data)
    print(f"{len(last)} answered", flush=True)
    if not a.watch or not last:
        return
    restless = set()
    for _ in range(3):
        now = ask_all(port, module, list(last))
        restless |= {r for r in now if now[r] != last[r]}
    print("These change by themselves and are left out:", " ".join(sorted(restless)) or "none")
    steady = [r for r in last if r not in restless]
    print("Now work one thing after the other", flush=True)
    start = time.time()
    while steady and time.time() < start + a.watch:
        now = ask_all(port, module, steady)
        for r, data in now.items():
            if data != last[r]:
                print(f"{time.time() - start:5.1f} s  {module} {r}: {last[r]} -> {data}  {bits(last[r], data)}", flush=True)
                last[r] = data


if __name__ == "__main__":
    main()
