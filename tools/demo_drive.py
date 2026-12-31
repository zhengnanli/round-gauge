#!/usr/bin/python3
"""Pose as the phone: drive around the Marina in San Francisco.

demo_drive.py [--usb] [--unpair] [--from METERS] [--style SECONDS] [SECONDS]

The map tiles are in sim/demo.
--usb sends over the USB cable instead of Bluetooth, without the tiles: the SD card needs a map of the city.
Over Bluetooth it pairs first, as an app does: tap "Pair" on the gauge. --unpair ends that.
 --from starts further along the route,
--style changes the map style regularly (over USB). Stop the phone app first.
Route and tiles: OpenStreetMap contributors, OpenMapTiles, OpenFreeMap.
"""
import argparse
import math
import re
import secrets
import socket
import struct
import sys
import time
from pathlib import Path

STREAM = "7d9a0002-52b1-4c5e-9a43-6f1b0c2e8d10"
SERVICE = "7d9a0001-52b1-4c5e-9a43-6f1b0c2e8d10"
KEY = Path.home() / ".local/share/round-gauge/phone-key"  # of this computer, as a phone
PAIR, UNPAIR = 19, 20  # map_message_t; the answers are pair_answer_t in main/pairing.h
ROOT = Path(__file__).resolve().parent.parent
ROUTE = ROOT / "sim/demo/san_francisco.txt"
TILES = [ROOT / f"sim/demo/{name}.tile" for name in ("2619-6331", "2618-6330", "2618-6331", "2619-6330", "2620-6330", "2620-6331")]


class Drive:
    """Where the car is after some seconds; at the end it starts again."""

    def __init__(self, text):
        rows = [l.split(maxsplit=4) for l in text.splitlines() if l and l[0] != "#"]
        self.at = [(float(r[0]), float(r[1])) for r in rows]
        self.speed = [float(r[2]) for r in rows]
        self.turns = {i: (r[3], r[4]) for i, r in enumerate(rows) if len(r) > 3 and i}
        self.length = [math.hypot(*self.flat(i)) for i in range(len(rows) - 1)]

    def flat(self, i):
        a, b = self.at[i], self.at[i + 1]
        return (b[1] - a[1]) * math.cos(math.radians(a[0])) * 111320, (b[0] - a[0]) * 111320

    def time_at(self, meters):
        t = 0
        for n, v in zip(self.length, self.speed):
            if meters < n:
                return t + meters / v
            meters, t = meters - n, t + n / v
        return 0

    def street(self, seconds):
        """The name of the road under the car"""
        name, now = "Lombard Street", 0
        for i, (n, v) in enumerate(zip(self.length, self.speed)):
            if now > seconds:
                break
            if i in self.turns:
                name = self.turns[i][1].replace("US 101 North", "Lombard Street")
            now += n / v
        return name

    def position(self, seconds):
        """latitude, longitude, heading, speed, meters to the turn, (arrow, street) or None, meters to the end"""
        seconds %= sum(n / v for n, v in zip(self.length, self.speed))
        i = 0
        while seconds > self.length[i] / self.speed[i]:
            seconds -= self.length[i] / self.speed[i]
            i += 1
        done = seconds * self.speed[i]
        t = done / self.length[i]
        a, b = self.at[i], self.at[i + 1]
        east, north = self.flat(i)
        left = self.length[i] - done
        k = i + 1
        to_turn = left
        while k not in self.turns and k < len(self.length):
            to_turn += self.length[k]
            k += 1
        return (a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), math.degrees(math.atan2(east, north)) % 360,
                self.speed[i], to_turn, self.turns.get(k), left + sum(self.length[i + 1:]))


def position_message(lat, lon, heading, speed):
    world = 1 << 26
    x = (lon + 180) / 360 * world
    y = (1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * world
    scale = math.cos(math.radians(lat)) * 40075016.7 / world
    return struct.pack("<iiHHH", int(x * 16), int(y * 16), int(heading * 100) % 36000, int(speed * 100), int(scale * 10000)) + b"\x01"  # a demo


def turn_message(meters, street, to_go):
    text = f"{round(meters / 10) * 10} m\0{street}\0{max(1, round(to_go / 800))} min  {to_go / 1000:.1f} km\0"
    return struct.pack("<H", min(65535, int(meters))) + text.encode()


def arrow_message(way):
    from PIL import Image, ImageDraw
    m = Image.new("L", (256, 256))
    d = ImageDraw.Draw(m)
    if way == "S":
        d.line([(128, 232), (128, 80)], fill=255, width=36)
        d.polygon([(64, 100), (128, 24), (192, 100)], fill=255)
    else:
        d.line([(56, 232), (56, 136), (72, 104), (104, 88), (184, 88)], fill=255, width=36, joint="curve")
        d.polygon([(168, 24), (244, 88), (168, 152)], fill=255)
    m = m.resize((64, 64), Image.LANCZOS)
    p = (m.transpose(Image.FLIP_LEFT_RIGHT) if way == "L" else m).tobytes()
    return bytes(p[i] >> 4 | p[i + 1] >> 4 << 4 for i in range(0, 4096, 2))


class Bluetooth:
    def __init__(self):
        import dbus
        self.dbus, self.bus = dbus, dbus.SystemBus()
        self.root = dbus.Interface(self.bus.get_object("org.bluez", "/"), "org.freedesktop.DBus.ObjectManager")
        adapter = self.interface(self.objects("org.bluez.Adapter1")[0][0], "org.bluez.Adapter1")
        adapter.SetDiscoveryFilter({"UUIDs": dbus.Array([SERVICE], signature="s"), "Transport": "le"})
        adapter.StartDiscovery()
        found = self.wait(lambda: next((p for p, d in self.objects("org.bluez.Device1") if SERVICE in d.get("UUIDs", [])
                                        and ("RSSI" in d or d["Connected"])), None))
        adapter.StopDiscovery()
        if not found:
            sys.exit("The gauge was not found")
        self.device = self.interface(found, "org.bluez.Device1")
        self.device.Connect(timeout=20)
        stream = self.wait(lambda: next((p for p, c in self.objects("org.bluez.GattCharacteristic1")
                                         if p.startswith(found) and c["UUID"] == STREAM), None))
        if not stream:
            self.close()
            sys.exit("The gauge has no map service")
        self.stream = self.interface(stream, "org.bluez.GattCharacteristic1")

    def interface(self, path, name):
        return self.dbus.Interface(self.bus.get_object("org.bluez", path), name)

    def objects(self, kind):
        return [(p, i[kind]) for p, i in self.root.GetManagedObjects().items() if kind in i]

    @staticmethod
    def wait(look):
        end = time.time() + 15
        while time.time() < end:
            if result := look():
                return result
            time.sleep(0.2)

    def pair(self):
        if not KEY.exists():
            KEY.parent.mkdir(parents=True, exist_ok=True)
            KEY.touch(0o600)
            KEY.write_bytes(secrets.token_bytes(16))
        hello = b"\1" + KEY.read_bytes() + socket.gethostname().encode() + b"\0"
        for _ in range(35):
            answer = self.answer(PAIR | 0xC0, hello)
            if answer != 0x9A:
                break
            print("Tap \"Pair\" on the gauge")
            time.sleep(1)
        if answer:
            self.close()
            sys.exit({0x9B: "Not paired", 0x9C: "On the gauge, open Settings, Phone first: it has a phone already"}.get(answer, f"Error {answer:#x}"))

    def answer(self, flags, data):
        """0, or the attribute error"""
        try:
            self.write(flags, data)
        except self.dbus.DBusException as e:
            found = re.search(r"0x([0-9a-f]{2})", str(e))
            if not found:
                raise
            return int(found[1], 16)
        return 0

    def write(self, flags, data):
        self.stream.WriteValue(self.dbus.ByteArray(bytes([flags]) + data), {"type": "request"})

    def send(self, kind, data, between=lambda: None):
        if len(data) <= 500:
            return self.write(kind | 0xC0, data)
        data = struct.pack("<I", len(data)) + data
        for at in range(0, len(data), 500):
            self.write(kind | (0x40 if at == 0 else 0) | (0x80 if at + 500 >= len(data) else 0), data[at:at + 500])
            between()

    def close(self):
        self.device.Disconnect()


class Usb:
    """Small messages only: no arrows and no tiles."""

    def __init__(self, port):
        self.port = port

    def send(self, kind, data, between=None):
        if len(data) <= 160:
            self.port.write(f"D {kind} {data.hex()}\n".encode())

    def close(self):
        self.port.close()


def main():
    p = argparse.ArgumentParser()
    p.add_argument("seconds", nargs="?", type=float, default=60)
    p.add_argument("--usb", action="store_true")
    p.add_argument("--unpair", action="store_true")
    p.add_argument("--from", dest="start", type=float, default=0)
    p.add_argument("--style", type=float, default=0)
    o = p.parse_args()
    port = None
    if o.usb or o.style:
        import serial
        port = serial.Serial("/dev/ttyACM0", 115200, timeout=0)
    drive = Drive(ROUTE.read_text())
    link = Usb(port) if o.usb else Bluetooth()
    if not o.usb:
        link.pair()
    if o.unpair:
        link.send(UNPAIR, b"")
        return link.close()
    begun, offset = time.time(), drive.time_at(o.start)
    last = style = way = None

    def tick(small_only=True):
        nonlocal last, style, way
        now = time.time() - begun
        if last is not None and now - last < 1:
            return
        last = now
        if o.style and int(now / o.style) % 3 != style:
            style = int(now / o.style) % 3
            port.write(b"M %d\n" % style)
        lat, lon, heading, speed, meters, turn, to_go = drive.position(offset + now)
        link.send(1, position_message(lat, lon, heading, speed))
        if turn and turn[0] != way and not small_only:  # the gauge takes one large message at a time
            way = turn[0]
            link.send(4, arrow_message(way))
        link.send(3, turn_message(meters, turn[1], to_go) if turn else b"")

    try:
        tick(False)
        if not o.usb:
            for tile in TILES:
                link.send(2, tile.read_bytes(), tick)
        while time.time() - begun < o.seconds:
            tick(False)
            time.sleep(0.05)
        link.send(3, b"")
    finally:
        link.close()


if __name__ == "__main__":
    main()
