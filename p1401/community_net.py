"""Wired network adapters the engine has no driver for, where the only driver is the author's own DriverKit release.

A DriverKit driver (dext) is not a kext: it cannot go into the EFI kext list, it ships inside an app that asks the user to
approve a system extension in System Settings, and 1401 has no install path for that. So the build notice names the author's
release pinned by URL, size and SHA-256, and the user's machine fetches and installs it from the author. 1401 never hosts,
bundles or merges it. The notice appears only on a machine whose scan shows the adapter, and only for macOS 26, the one
system its author shows it running on.
"""
from .community import TAHOE, _darwin, _ids

DRIVERS = [
    {   # Motorcomm YT6801 PCIe Gigabit Ethernet (built-in on several 2024-2026 laptops); no macOS driver exists besides this one
        "name": "YT6801", "repo": "MiniYv/yt6801-for-macOS", "ids": ["1F0A-6801"], "section": "Network",
        "licence": "GPL-2.0", "tag": "v1.0.13", "macos": TAHOE,
        "file": ("https://github.com/MiniYv/yt6801-for-macOS/releases/download/v1.0.13/YT6801-Installer-1.0.13.zip",
                 96841, "55ffb4b6886c64f0b0e01700ef7b9e02a48cd789f8b99741ab0c47dbe4344a1f"),
        "what": "Motorcomm YT6801 Gigabit Ethernet",
    },
]

_NOTE = ("{what} ({id}): macOS has no driver for this wired network adapter. Its author, MiniYv, publishes a DriverKit driver "
         "({licence}, release {tag}) that they show working on macOS 26 only; the author calls it usable but not yet proven. "
         "NullMoth does not host or install it. After macOS is installed, download {url} (size {size} bytes, SHA-256 {sha}) "
         "from the author's page https://github.com/{repo}/releases, check that SHA-256, open the installer and approve the "
         "system extension in System Settings. It does not apply to other macOS versions. Until then use Wi-Fi or a USB Ethernet adapter.")


def notes(report, macos_version):
    """Build notices for the adapters this scan shows. Nothing for any macOS other than the one the author built for."""
    out = []
    for d in DRIVERS:
        if _darwin(macos_version) != d["macos"]:
            continue
        found = set(d["ids"]) & _ids(report, d["section"])
        if not found:
            continue
        url, size, sha = d["file"]
        out.append(_NOTE.format(what=d["what"], id=sorted(found)[0], licence=d["licence"], tag=d["tag"], url=url, size=size,
                                sha=sha, repo=d["repo"]))
    return out
