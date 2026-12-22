#!/usr/bin/env python3
"""Writes mac/Resources/nullmoth-nvidia-legacy-firmware.txt from p1401/legacy_nvidia_firmware.json: the signed firmware the
Maxwell 2, Pascal and Volta cards load, in the same "<sha256> <path>" form as nullmoth-gpu-firmware.txt, plus NVIDIA's
licence file. Tegra chips (gk20a, gm20b) are left out: no PC has them. The setup script fetches only the folders of the
card family present, on the user's Mac, from the pinned commit (owner 12-03)."""
import json
import os

HERE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DESKTOP = ("gm200", "gm204", "gm206", "gp100", "gp102", "gp104", "gp106", "gp107", "gp108", "gv100")
LICENCE = ("LICENSES/LICENCE.nvidia", "bc5225a57f49c5249dcf238e4ae6437811677a2a8a7f579c3d839e058653ee44")


def main():
    m = json.load(open(os.path.join(HERE, "p1401", "legacy_nvidia_firmware.json")))
    lines = [f"# linux-firmware {m['commit']} ({m['tag']}): NVIDIA's signed firmware for Maxwell 2, Pascal and Volta cards "
             "(redistributable binary-only; see LICENSES/LICENCE.nvidia)",
             f"# <sha256> <path>; fetched from https://gitlab.com/kernel-firmware/linux-firmware/-/raw/{m['commit']}/<path>",
             f"{LICENCE[1]} {LICENCE[0]}"]
    for chip in DESKTOP:
        for f in sorted(m["chips"][chip], key=lambda f: f["path"]):
            lines.append(f"{f['sha256']} {f['path']}")
    out = os.path.join(HERE, "mac", "Resources", "nullmoth-nvidia-legacy-firmware.txt")
    open(out, "w").write("\n".join(lines) + "\n")
    print(out, len(lines) - 2, "files")


if __name__ == "__main__":
    main()
