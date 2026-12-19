# SPDX-License-Identifier: GPL-3.0-only
"""Stand-in for BlueZ and an iPhone on a private session bus.

Offers one powered adapter. When the app registers its GATT application it is
read back and checked; after the advertisement is registered, the "iPhone"
reads the report map and subscribes to every input report, as iOS does. Every
call and every notification is written to the record file as one JSON line.

usage: fake_bluez.py <record-file>
"""

import json
import sys

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

HID = "00001812-0000-1000-8000-00805f9b34fb"
REPORT = "00002a4d-0000-1000-8000-00805f9b34fb"
REPORT_MAP = "00002a4b-0000-1000-8000-00805f9b34fb"
REFERENCE = "00002908-0000-1000-8000-00805f9b34fb"
ADAPTER = "/org/bluez/hci0"
DEVICE = ADAPTER + "/dev_AA_BB_CC_DD_EE_FF"

record_file = open(sys.argv[1], "a", encoding="utf-8")


def record(**entry):
    record_file.write(json.dumps(entry) + "\n")
    record_file.flush()


def plain(value):
    if isinstance(value, dbus.Array) and value.signature == "y":
        return list(bytes(value))
    if isinstance(value, (dbus.Array, list)):
        return [plain(v) for v in value]
    if isinstance(value, dbus.Dictionary):
        return {str(k): plain(v) for k, v in value.items()}
    if isinstance(value, dbus.Boolean):
        return bool(value)
    if isinstance(value, (dbus.String, dbus.ObjectPath)):
        return str(value)
    if isinstance(value, (dbus.Byte, dbus.UInt16, dbus.UInt32, dbus.Int32, dbus.Int16)):
        return int(value)
    return value


class Root(dbus.service.Object):
    @dbus.service.method("org.freedesktop.DBus.ObjectManager", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {
            dbus.ObjectPath(ADAPTER): {
                "org.bluez.Adapter1": {"Powered": dbus.Boolean(True)},
                "org.bluez.GattManager1": {},
                "org.bluez.LEAdvertisingManager1": {},
            }
        }


class AgentManager(dbus.service.Object):
    @dbus.service.method("org.bluez.AgentManager1", in_signature="os")
    def RegisterAgent(self, path, capability):
        record(call="RegisterAgent", path=str(path), capability=str(capability))

    @dbus.service.method("org.bluez.AgentManager1", in_signature="o")
    def RequestDefaultAgent(self, path):
        record(call="RequestDefaultAgent", path=str(path))

    @dbus.service.method("org.bluez.AgentManager1", in_signature="o")
    def UnregisterAgent(self, path):
        record(call="UnregisterAgent", path=str(path))


class Adapter(dbus.service.Object):
    def __init__(self, bus, path):
        super().__init__(bus, path)
        self.bus = bus
        self.app_owner = None
        self.objects = {}

    @dbus.service.method("org.bluez.GattManager1", in_signature="oa{sv}",
                         sender_keyword="sender")
    def RegisterApplication(self, path, options, sender=None):
        self.app_owner = sender
        manager = dbus.Interface(self.bus.get_object(sender, path),
                                 "org.freedesktop.DBus.ObjectManager")
        self.objects = plain(manager.GetManagedObjects())
        services = [p for p, i in self.objects.items()
                    if "org.bluez.GattService1" in i]
        uuids = sorted(self.objects[p]["org.bluez.GattService1"]["UUID"] for p in services)
        record(call="RegisterApplication", path=str(path), services=uuids,
               objects=len(self.objects))

    @dbus.service.method("org.bluez.GattManager1", in_signature="o")
    def UnregisterApplication(self, path):
        record(call="UnregisterApplication", path=str(path))

    @dbus.service.method("org.bluez.LEAdvertisingManager1", in_signature="oa{sv}",
                         sender_keyword="sender")
    def RegisterAdvertisement(self, path, options, sender=None):
        props = dbus.Interface(self.bus.get_object(sender, path),
                               "org.freedesktop.DBus.Properties")
        values = plain(props.GetAll("org.bluez.LEAdvertisement1"))
        record(call="RegisterAdvertisement", properties=values)
        # The phone connects a moment later.
        GLib.timeout_add(100, self.connect_phone)

    @dbus.service.method("org.bluez.LEAdvertisingManager1", in_signature="o")
    def UnregisterAdvertisement(self, path):
        record(call="UnregisterAdvertisement", path=str(path))

    def characteristic(self, uuid, report=None):
        for path, interfaces in self.objects.items():
            c = interfaces.get("org.bluez.GattCharacteristic1")
            if not c or c["UUID"] != uuid:
                continue
            if report is None:
                return path
            for dpath, dinterfaces in self.objects.items():
                d = dinterfaces.get("org.bluez.GattDescriptor1")
                if d and d["Characteristic"] == path and d["UUID"] == REFERENCE:
                    if d["Value"][0] == report:
                        return path
        return None

    def connect_phone(self):
        options = dbus.Dictionary({"device": dbus.ObjectPath(DEVICE),
                                   "offset": dbus.UInt16(0)}, signature="sv")
        reader = dbus.Interface(
            self.bus.get_object(self.app_owner, self.characteristic(REPORT_MAP)),
            "org.bluez.GattCharacteristic1")
        record(call="ReadReportMap", size=len(reader.ReadValue(options)))
        self.bus.add_signal_receiver(
            self.on_changed, signal_name="PropertiesChanged",
            dbus_interface="org.freedesktop.DBus.Properties",
            sender_keyword="sender", path_keyword="path")
        for report in (1, 2, 4, 5, 6):
            path = self.characteristic(REPORT, report)
            dbus.Interface(self.bus.get_object(self.app_owner, path),
                           "org.bluez.GattCharacteristic1").StartNotify()
        record(call="Subscribed")
        return False

    def on_changed(self, interface, changed, invalidated, sender=None, path=None):
        if interface != "org.bluez.GattCharacteristic1" or "Value" not in changed:
            return
        report = None
        for dpath, dinterfaces in self.objects.items():
            d = dinterfaces.get("org.bluez.GattDescriptor1")
            if d and d["Characteristic"] == path and d["UUID"] == REFERENCE:
                report = d["Value"][0]
        record(call="Notify", report=report, value=plain(changed["Value"]))


class Device(dbus.service.Object):
    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ss",
                         out_signature="v")
    def Get(self, interface, name):
        return dbus.String("Test iPhone")


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = dbus.service.BusName("org.bluez", bus)
    Root(bus, "/")
    AgentManager(bus, "/org/bluez")
    Adapter(bus, ADAPTER)
    Device(bus, DEVICE)
    record(call="Ready")
    GLib.MainLoop().run()
    del name


if __name__ == "__main__":
    main()
