#!/usr/bin/env python3
"""A choice or counter that cannot be saved is reported where it matters (CLL-L7). The writer itself is run by
tests/state_file; these arms check that each caller reacts to a false from it, and that nothing writes state around it."""
import pathlib
import re
import sys

SRC = pathlib.Path(__file__).resolve().parents[1] / "Sources"
fails = 0


def arm(name, ok):
    global fails
    print(("  ok   " if ok else "  FAIL ") + name)
    fails += 0 if ok else 1


def text(n):
    return (SRC / n).read_text()


rd, tl, uc, aa, arm_ui, main = (text(n) for n in ("ReachedDesktop.swift", "TesterLane.swift", "UpdateChannel.swift",
                                                  "ArmApps.swift", "App+Arm.swift", "main.swift"))
arm("every state writer goes through StateFile.write", all("StateFile.write(" in t for t in (rd, tl, uc, aa)))
arm("none of them still writes its state with a silent try?",
    not re.search(r"try\? d\.write\(to: (stateFile|decisionFile)", rd + tl + uc + aa))
arm("arming the reached-desktop report removes the login item when its state cannot be saved",
    re.search(r'guard save\(\["consent": true.*?\) else \{\s*remove\(\)\s*return "could not save', rd, re.S) is not None)
arm("an unsavable retry counter stops the report instead of looping at every login",
    re.search(r"if !save\(s\) \{ remove\(\);.*?return 1 \}", rd) is not None)
arm("turning the tester lane on removes its login item when the setting cannot be saved",
    re.search(r'guard save\(s\) else \{\s*SoftFail\.value\("remove the login item file"\) \{ try fm\.removeItem\(at: agentFile\) \}\s*return "could not save', tl, re.S) is not None)
arm("turning it off reports a failed save", 'return save(s) ? nil : "could not save the setting"' in tl)
arm("the early-updates reply carries whether the choice was saved", '"saved": saved' in main)
arm("the ARM install note says 1401 may ask again when the decision was not saved",
    "remembered ? \"\" : \" 1401 could not save this choice" in arm_ui)
arm("the writer file is in the app's build list", "Sources/StateFile.swift" in (SRC.parent / "build.sh").read_text())
sys.exit(1 if fails else 0)
