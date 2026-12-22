"""Thunderbolt / USB4 controllers: macOS 27 on a PC has no driver for them, so the USB-C ports that sit behind one work
only as ordinary USB (through the USB map), and Thunderbolt devices and docks that need the controller do not appear.
The scan lists these controllers among the USB controllers, so a build can say so before the user relies on them.

Reads the raw scan (not the compatibility-cleaned copy). Matches the controller's name and its ACPI path, in English and
in the Chinese Windows builds that were in the uploaded reports ("USB4(TM) 主机路由器")."""
import re

_NAME = re.compile(r"thunderbolt|usb4|host router|\bjhl\d|maple ridge|titan ridge|alpine ridge|主机路由器|雷电", re.I)
# ACPI device names the firmware gives these controllers (NHI0, TDM0, TBDH, TXHC is the plain USB-C xHCI and is NOT one)
_PATH = re.compile(r"\.(?:NHI\d|TDM\d|TBDH|UBTC)\b", re.I)


def _entries(section):
    if isinstance(section, dict):
        for name, props in section.items():
            yield str(name), (props if isinstance(props, dict) else {})
    elif isinstance(section, list):
        for props in section:
            if isinstance(props, dict):
                yield str(props.get("name") or props.get("Name") or ""), props


def controllers(raw_hardware):
    """Names of the Thunderbolt/USB4 controllers the scan found, in order, without duplicates."""
    found = []
    hw = raw_hardware or {}
    for section in ("USB Controllers", "System Devices", "Other"):
        for name, props in _entries(hw.get(section)):
            path = str(props.get("ACPI Path") or "")
            if _NAME.search(name) or _PATH.search(path):
                label = re.sub(r"_#\d+$", "", name) or "Thunderbolt/USB4 controller"
                if label not in found:
                    found.append(label)
    return found


def note(raw_hardware):
    """One plain sentence for the build's change list, or '' when the PC has no such controller."""
    names = controllers(raw_hardware)
    if not names:
        return ""
    return (f"This PC has a Thunderbolt/USB4 controller ({', '.join(names)}). macOS has no driver for it in this build: "
            "the USB-C ports work as ordinary USB when the USB map is applied, and Thunderbolt-only devices and docks "
            "will not appear.")
