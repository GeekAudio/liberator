#!/usr/bin/env python3
"""Reads the key: value lines of a reached-desktop report for the radio ids (wifi ids=, bluetooth id=), the audio
function list and the input line, so the census can count machines by the real hardware ids rather than by the system
profiler's text. A missing line is None, never an empty list. Self-test: python3 tools/check/report_lines.py --selftest"""
import re
import sys

ID = r"[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}(?:/[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4})?"


def parse(text):
    out = {}
    for key, field, label in (("wifi", "ids", "wifi_ids"), ("bluetooth", "id", "bluetooth_ids")):
        m = re.search(r"^" + key + r": .*? " + field + r"=(\S+)\s*$", text, re.M)
        if m:
            v = m.group(1)
            out[label] = None if v == "unknown" else ([] if v == "none" else re.findall(ID, v))
    m = re.search(r"^audio functions: (.*)$", text, re.M)
    if m:
        v = m.group(1).strip()
        out["audio_functions"] = None if v == "unknown" else ([] if v == "none" else
                                 [tuple(x.split()) for x in v.split(", ")])
    m = re.search(r"^input: .*?(\d+) touchpad\(s\)", text, re.M)
    if m:
        out["touchpads"] = int(m.group(1))
    return out


def selftest():
    t = ("wifi: off (wifi (0x8086, 0x0AAA)) ids=8086:0AAA/8086:0094\nbluetooth: on (X, USB) id=0489:e111\n"
         "audio functions: 8086:51CA 0401, 10DE:228B 0403\ninput: 1 keyboard(s), 0 pointer(s), 1 touchpad(s) (I2C 1)\n")
    r = parse(t)
    ok = (r["wifi_ids"] == ["8086:0AAA/8086:0094"] and r["bluetooth_ids"] == ["0489:e111"]
          and r["audio_functions"] == [("8086:51CA", "0401"), ("10DE:228B", "0403")] and r["touchpads"] == 1)
    ok = ok and parse("wifi: x ids=none\nbluetooth: y id=unknown\naudio functions: unknown\n") == {
        "wifi_ids": [], "bluetooth_ids": None, "audio_functions": None}
    ok = ok and parse("wifi: no Wi-Fi interface\n") == {}
    print(("ok   " if ok else "FAIL ") + "ids, none, unknown and absent lines read as distinct answers")
    return ok


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        sys.exit(0 if selftest() else 1)
