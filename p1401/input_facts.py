"""Input and power facts for laptop support: which touchpad / keyboard ids the machine has, which I2C and GPIO
controllers sit beside them, the chassis type and whether there is a battery. The ids are what pick the macOS kext and
the GPIO mode, so a report that says "touchpad(s) 0" can be matched to the hardware that was there.

Windows: `classify` reads the device map the capture already took (ACPI nodes and HID usages); nothing new is queried.
Linux: `linux_facts` reads sysfs and /proc. Both return only ids, usages and counts: no serials, instance ids, GUIDs
or names. A source that could not be read returns {"status": "unavailable"}, never an empty list."""
import os
import re
import sys

TOUCHPAD_PREFIXES = ("PNP0C50", "ACPI0C50", "MSFT0001", "ELAN", "SYNA", "SYN", "ALPS", "DLL", "FTE", "ATML")
I2C_PREFIXES = ("AMDI00", "AMD00", "INT33C", "INT34B", "INT345", "INTC10", "INTC1")
GPIO_PREFIXES = ("AMDI0030", "AMDI0031", "INT33C", "INT34C", "INT3453", "INTC1")
PS2_IDS = ("PNP0303", "PNP0F13", "PNP0F03", "PNP0F0E")
MAX_ITEMS = 32
_ID = re.compile(r"[A-Z0-9]{4,8}")


def _acpi_id(node):
    """The ACPI id of one device-map node, or None. Only ids shaped like ACPI/PNP ids are kept."""
    for raw in [node.get("device_id")] + list(node.get("hardware_ids") or []) + list(node.get("compatible_ids") or []):
        if not isinstance(raw, str):
            continue
        token = raw.upper().replace("ACPI\\", "").split("\\")[0].split("&")[0]
        if _ID.fullmatch(token):
            return token
    return None


def _keep(items, value):
    if value and value not in items and len(items) < MAX_ITEMS:
        items.append(value)


def _usage_class(page, usage):
    if (page, usage) == (13, 5):
        return "ptp"
    if (page, usage) == (1, 2):
        return "mouse"
    if (page, usage) == (1, 6):
        return "keyboard"
    return "other"


def classify(device_map, raw_hardware=None):
    """device_map: the capture's device_map record. Returns the input_facts record. `raw_hardware` is optional extra
    facts {"chassis": int, "battery": bool} taken from the platform; absent keys stay absent."""
    devices = (device_map or {}).get("devices") or {}
    nodes = ((devices.get("value") or {}).get("nodes")) if devices.get("status") in ("measured", "partial") else None
    if not nodes:
        return {"status": "unavailable", "error": "device map not measured"}
    usage_by_node = {}
    hid = ((((device_map.get("peripheral_caps") or {}).get("value") or {}).get("hid") or {}).get("value")) or []
    for row in hid:
        caps = (row.get("capabilities") or {})
        if row.get("pnp_node") and caps.get("status") == "measured":
            value = caps.get("value") or {}
            usage_by_node[row["pnp_node"]] = (value.get("usage_page"), value.get("usage"))
    out = {"status": "measured", "i2c_hid": [], "i2c_controllers": [], "gpio_controllers": [], "ps2": []}
    for node in nodes:
        if node.get("enumerator") != "ACPI":
            continue
        aid = _acpi_id(node)
        if not aid:
            continue
        if aid in PS2_IDS:
            _keep(out["ps2"], aid)
        if aid.startswith(GPIO_PREFIXES):
            _keep(out["gpio_controllers"], aid)
        elif aid.startswith(I2C_PREFIXES):
            _keep(out["i2c_controllers"], aid)
        elif aid.startswith(TOUCHPAD_PREFIXES) and aid not in PS2_IDS:
            page, usage = usage_by_node.get(node.get("node"), (None, None))
            if len(out["i2c_hid"]) < MAX_ITEMS:
                out["i2c_hid"].append({"id": aid, "usage_page": page, "usage": usage,
                                       "class": _usage_class(page, usage) if page is not None else "unknown",
                                       "status_code": node.get("status")})
    for key in ("chassis", "battery"):
        if raw_hardware and key in raw_hardware:
            out[key] = raw_hardware[key]
    return out


def touchpad_unbound(facts, report_text):
    """Support verdict joining the probe's input_facts with a Mac reached-desktop report: the hardware has an I2C or
    PS/2 pointing device but the Mac reports no touchpad and no Voodoo trackpad. Returns the sentence, or None when
    there is nothing to say (no touchpad hardware, a bound touchpad, or either source unreadable)."""
    if not isinstance(facts, dict) or facts.get("status") != "measured" or not isinstance(report_text, str):
        return None
    ids = [r["id"] for r in facts.get("i2c_hid") or []] + [i for i in facts.get("ps2") or [] if i != "PNP0303"]
    m = re.search(r"^input: .*?(\d+) touchpad\(s\)(.*)$", report_text, re.M)
    if not ids or not m:
        return None
    if int(m.group(1)) > 0 or "[voodoo trackpad" in m.group(2):
        return None
    return "touchpad present, driver did not bind: " + ", ".join(ids)


def _read(path, limit=65536):
    try:
        with open(path, errors="replace") as fh:
            return fh.read(limit)
    except OSError:
        return None


def linux_facts(root="/"):
    """The same fields from sysfs/procfs under `root` (a test passes a fake tree). Missing sources stay absent; if
    neither the ACPI nor the input tree is readable at all the answer is unavailable."""
    def p(*parts):
        return os.path.join(root, *parts)
    acpi_dir = p("sys", "bus", "acpi", "devices")
    ids = []
    try:
        for name in sorted(os.listdir(acpi_dir)):
            hid = (_read(os.path.join(acpi_dir, name, "hid")) or name.split(":")[0]).strip().upper()
            if _ID.fullmatch(hid):
                ids.append(hid)
    except OSError:
        pass
    inputs = _read(p("proc", "bus", "input", "devices"))
    if not ids and inputs is None:
        return {"status": "unavailable", "error": "no ACPI or input tree readable"}
    out = {"status": "measured", "i2c_hid": [], "i2c_controllers": [], "gpio_controllers": [], "ps2": []}
    for aid in ids:
        if aid in PS2_IDS:
            _keep(out["ps2"], aid)
        elif aid.startswith(GPIO_PREFIXES):
            _keep(out["gpio_controllers"], aid)
        elif aid.startswith(I2C_PREFIXES):
            _keep(out["i2c_controllers"], aid)
        elif aid.startswith(TOUCHPAD_PREFIXES):
            if not any(r["id"] == aid for r in out["i2c_hid"]) and len(out["i2c_hid"]) < MAX_ITEMS:
                out["i2c_hid"].append({"id": aid, "usage_page": None, "usage": None, "class": "unknown", "status_code": None})
    if inputs is not None:
        buses = {"0018": "i2c", "0011": "ps2", "0003": "usb"}
        out["input_buses"] = {}
        for block in inputs.split("\n\n"):
            m = re.search(r"Bus=([0-9a-fA-F]{4})", block)
            h = re.search(r"Handlers=(.*)", block)
            if not m:
                continue
            kind = "touchpad-or-mouse" if h and "mouse" in h.group(1) else ("keyboard" if h and "kbd" in h.group(1) else "other")
            key = buses.get(m.group(1).lower(), m.group(1).lower()) + " " + kind
            out["input_buses"][key] = out["input_buses"].get(key, 0) + 1
    chassis = _read(p("sys", "class", "dmi", "id", "chassis_type"))
    if chassis and chassis.strip().isdigit():
        out["chassis"] = int(chassis.strip())
    ps = p("sys", "class", "power_supply")
    try:
        out["battery"] = any(n.startswith("BAT") for n in os.listdir(ps))
    except OSError:
        pass
    return out


def selftest():
    res = []

    def arm(name, ok, shown=""):
        res.append(bool(ok))
        print(("ok   " if ok else "FAIL ") + name + (f"  [{shown}]" if shown else ""))

    nodes = [{"node": "n1", "enumerator": "ACPI", "device_id": "ELAN0412", "hardware_ids": ["ACPI\\ELAN0412"], "status": 0},
             {"node": "n2", "enumerator": "ACPI", "device_id": "AMDI0010", "hardware_ids": ["ACPI\\AMDI0010"]},
             {"node": "n3", "enumerator": "ACPI", "device_id": "AMDI0030", "hardware_ids": ["ACPI\\AMDI0030"]},
             {"node": "n4", "enumerator": "ACPI", "device_id": "PNP0303", "hardware_ids": ["ACPI\\PNP0303"]},
             {"node": "n5", "enumerator": "PCI", "device_id": "VEN_8086&DEV_51C5", "hardware_ids": []}]
    dm = {"devices": {"status": "measured", "value": {"nodes": nodes}},
          "peripheral_caps": {"value": {"hid": {"value": [
              {"pnp_node": "n1", "capabilities": {"status": "measured", "value": {"usage_page": 13, "usage": 5}}}]}}}}
    f = classify(dm, {"chassis": 10, "battery": True})
    arm("an ELAN I2C touchpad is listed with its HID usage",
        f["i2c_hid"] == [{"id": "ELAN0412", "usage_page": 13, "usage": 5, "class": "ptp", "status_code": 0}], f["i2c_hid"])
    arm("the AMD I2C and GPIO controllers and the PS/2 id are listed apart",
        f["i2c_controllers"] == ["AMDI0010"] and f["gpio_controllers"] == ["AMDI0030"] and f["ps2"] == ["PNP0303"], f)
    arm("chassis and battery pass through", f.get("chassis") == 10 and f.get("battery") is True)
    arm("a PCI node is not read as an input device", all(r["id"] != "VEN_8086" for r in f["i2c_hid"]))
    arm("no measured nodes -> unavailable, not an empty list",
        classify({"devices": {"status": "unavailable"}})["status"] == "unavailable" and classify({})["status"] == "unavailable")
    del dm["peripheral_caps"]
    arm("a missing HID usage stays null, never guessed",
        classify(dm)["i2c_hid"][0]["usage_page"] is None and classify(dm)["i2c_hid"][0]["class"] == "unknown")
    import tempfile
    with tempfile.TemporaryDirectory() as root:
        for name, hid in (("ELAN0412:00", "ELAN0412"), ("AMDI0010:00", "AMDI0010"), ("AMDI0030:00", "AMDI0030")):
            os.makedirs(os.path.join(root, "sys/bus/acpi/devices", name))
            open(os.path.join(root, "sys/bus/acpi/devices", name, "hid"), "w").write(hid + "\n")
        os.makedirs(os.path.join(root, "proc/bus/input"))
        open(os.path.join(root, "proc/bus/input/devices"), "w").write(
            "I: Bus=0018 Vendor=04f3 Product=0412 Version=0100\nN: Name=\"ELAN0412:00 04F3:3162 Touchpad\"\nH: Handlers=mouse1 event5\n\n"
            "I: Bus=0011 Vendor=0001 Product=0001 Version=ab41\nH: Handlers=sysrq kbd event3\n")
        os.makedirs(os.path.join(root, "sys/class/dmi/id")); open(os.path.join(root, "sys/class/dmi/id/chassis_type"), "w").write("10\n")
        os.makedirs(os.path.join(root, "sys/class/power_supply/BAT0"))
        lf = linux_facts(root)
        arm("Linux: sysfs gives the touchpad id, controllers, I2C and PS/2 buses, chassis and battery",
            lf["i2c_hid"][0]["id"] == "ELAN0412" and lf["i2c_controllers"] == ["AMDI0010"] and lf["gpio_controllers"] == ["AMDI0030"]
            and lf["input_buses"] == {"i2c touchpad-or-mouse": 1, "ps2 keyboard": 1} and lf["chassis"] == 10 and lf["battery"] is True, lf)
        arm("Linux: no device name leaves the machine", "Touchpad" not in repr(lf) and "04F3" not in repr(lf))
    big = classify({"devices": {"status": "measured", "value": {"nodes": [
        {"node": "n%d" % i, "enumerator": "ACPI", "device_id": "ELAN%04X" % i, "hardware_ids": []} for i in range(5000)]}}})
    arm("the record stays small however many nodes there are (capture size cap)",
        len(repr(big)) < 16 * 1024 and len(big["i2c_hid"]) == MAX_ITEMS, len(repr(big)))
    ok_f = {"status": "measured", "i2c_hid": [{"id": "ELAN0412"}], "ps2": []}
    arm("a touchpad id with 'touchpad(s) 0' and no Voodoo trackpad is called out",
        touchpad_unbound(ok_f, "input: 1 keyboard(s), 0 pointer(s), 0 touchpad(s) (PS2 1)\n") == "touchpad present, driver did not bind: ELAN0412")
    arm("a bound touchpad, a Voodoo trackpad, no hardware, or unreadable sources say nothing",
        touchpad_unbound(ok_f, "input: 1 keyboard(s), 0 pointer(s), 1 touchpad(s) (I2C 1)\n") is None
        and touchpad_unbound(ok_f, "input: 0 keyboard(s), 0 pointer(s), 0 touchpad(s) [voodoo trackpad 1]\n") is None
        and touchpad_unbound({"status": "measured", "i2c_hid": [], "ps2": []}, "input: 0 keyboard(s), 0 pointer(s), 0 touchpad(s)\n") is None
        and touchpad_unbound({"status": "unavailable"}, "input: 0 touchpad(s)\n") is None and touchpad_unbound(ok_f, "input: unknown\n") is None)
    with tempfile.TemporaryDirectory() as empty:
        arm("Linux: nothing readable -> unavailable, not an empty record", linux_facts(empty)["status"] == "unavailable")
    print(f"\n{sum(res)}/{len(res)} passed")
    return all(res)


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        sys.exit(0 if selftest() else 1)
