#!/usr/bin/python3
"""Stand-in for the Vgate iCar Pro 2S: a BLE peripheral named IOS-Vlink that
answers ELM327 commands with a simulated drive. Needs BlueZ, no root."""
import math
import time

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

BASE = "/dev/roundgauge"
UUID = "0000%s-0000-1000-8000-00805f9b34fb"
PROPS = "org.freedesktop.DBus.Properties"
SERVICE = "org.bluez.GattService1"
CHAR = "org.bluez.GattCharacteristic1"
ADVERT = "org.bluez.LEAdvertisement1"


def reply(cmd):
    if cmd == "ATZ":
        return "ELM327 v2.3"
    if cmd.startswith("AT"):
        return "OK"
    t = time.monotonic()
    speed = 90 + 80 * math.sin(t / 8)
    gear = min(10, int(speed // 20) + 1)
    rpm = 1200 + (speed % 20) / 20 * 5200
    data = {
        "010C": "%04X" % int(rpm * 4),
        "010D": "%02X" % int(speed),
        "010B": "%02X" % int(150 + 90 * math.sin(t / 3)),
        "0133": "%02X" % 100,
        "0105": "%02X" % (91 + 40),
        "0142": "%04X" % 14100,
        "01A4": "03%X00400" % gear,
        "012F": "%02X" % 163,
        "010F": "%02X" % (40 + 40),
        "010E": "%02X" % int(128 + 25 + 10 * math.sin(t)),
        "0111": "%02X" % int(127 + 120 * math.sin(t / 3)),
        "0166": "01%04X0000" % int(32 * (80 + 60 * math.sin(t / 3))),
        "221E1C": "%04X" % (84 * 16),
        "221E23": "%02X" % 103,  # the lever in D
        "222813": "%04X" % 690,
        "222814": "%04X" % 685,
        "222815": "%04X" % 670,
        "222816": "%04X" % 672,
    }
    req = cmd if cmd in data else cmd[:-1]  # without the response count, if there is one
    return "%X%s%s" % (int(req[0]) + 4, req[1:], data[req]) if req in data else "NO DATA"


class Node(dbus.service.Object):
    def __init__(self, bus, path, iface, props):
        super().__init__(bus, BASE + path)
        self.iface, self.props = iface, props

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return self.props

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass


class App(dbus.service.Object):
    def __init__(self, bus, nodes):
        super().__init__(bus, BASE)
        self.nodes = nodes

    @dbus.service.method("org.freedesktop.DBus.ObjectManager", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {n.__dbus_object_path__: {n.iface: n.props} for n in self.nodes}


class Notify(Node):
    @dbus.service.method(CHAR)
    def StartNotify(self):
        print("subscribed", flush=True)

    @dbus.service.method(CHAR)
    def StopNotify(self):
        print("unsubscribed", flush=True)

    def send(self, text):
        raw = text.encode()
        for i in range(0, len(raw), 20):
            self.PropertiesChanged(CHAR, {"Value": dbus.ByteArray(raw[i:i + 20])}, [])


class Write(Node):
    buf, count = "", 0

    @dbus.service.method(CHAR, in_signature="aya{sv}")
    def WriteValue(self, value, options):
        self.buf += bytes(value).decode("ascii", "replace")
        while "\r" in self.buf:
            cmd, self.buf = self.buf.split("\r", 1)
            self.count += 1
            if self.count <= 20 or self.count % 200 == 0:
                print(self.count, cmd, "->", reply(cmd), flush=True)
            self.notify.send(reply(cmd) + "\r\r>")


class Advert(Node):
    @dbus.service.method(ADVERT)
    def Release(self):
        print("advert released", flush=True)


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    objects = dbus.Interface(bus.get_object("org.bluez", "/"), "org.freedesktop.DBus.ObjectManager").GetManagedObjects()
    path = next(p for p, i in objects.items() if "org.bluez.LEAdvertisingManager1" in i)
    adapter = bus.get_object("org.bluez", path)

    svc_path = dbus.ObjectPath(BASE + "/service")
    svc = Node(bus, "/service", SERVICE, {"UUID": UUID % "18f0", "Primary": True})
    notify = Notify(bus, "/service/notify", CHAR, {
        "UUID": UUID % "2af0", "Service": svc_path, "Flags": dbus.Array(["notify"], "s")})
    write = Write(bus, "/service/write", CHAR, {
        "UUID": UUID % "2af1", "Service": svc_path,
        "Flags": dbus.Array(["write", "write-without-response"], "s")})
    write.notify = notify
    app = App(bus, [svc, notify, write])
    advert = Advert(bus, "/advert", ADVERT, {"Type": "peripheral", "LocalName": "IOS-Vlink"})

    loop = GLib.MainLoop()

    def failed(e):
        print("failed:", e, flush=True)
        loop.quit()

    dbus.Interface(adapter, "org.bluez.GattManager1").RegisterApplication(
        app.__dbus_object_path__, {}, reply_handler=lambda: print("GATT ready", flush=True), error_handler=failed)
    dbus.Interface(adapter, "org.bluez.LEAdvertisingManager1").RegisterAdvertisement(
        advert.__dbus_object_path__, {}, reply_handler=lambda: print("advertising IOS-Vlink", flush=True), error_handler=failed)
    loop.run()


main()
