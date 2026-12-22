"""macOS 15: a PC whose HD Audio codec the upstream builder gave no audio kext falls back to NMXAudio.

The upstream builder selects AppleALC only for a codec in its layout table, so a codec outside it leaves the build with
no audio driver (audio_notice.codec_without_kext_notice tells the user). NMXAudio, the NullMoth HD Audio driver, is
switched on by the boot-arg nmxaudio=1 on macOS 15 (on 26 and later it is on by default). The boot-arg is written only
when no audio kext (AppleALC, VoodooHDA, SimpleHDA) is enabled: with a layout present both drivers would bind the
controller. The NMXAudio package itself is installed by the Mac app after macOS; this module only decides and writes
the boot-arg.
"""
from . import audio_notice

BOOT = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
ARG = "nmxaudio=1"
AUDIO_KEXTS = ("AppleALC.kext", "VoodooHDA.kext", "SimpleHDA.kext")
SEQUOIA_DARWIN = 24


def wants_fallback(hardware, enabled_kexts, darwin_major):
    """True on macOS 15 when the scan holds an HD Audio codec and no audio kext is enabled."""
    if darwin_major != SEQUOIA_DARWIN:
        return False
    if any(k in enabled_kexts for k in AUDIO_KEXTS):
        return False
    return any(p.get("Codec ID") and audio_notice._is_hda(p)
               and not str(p.get("Device ID", "")).upper().startswith("10DE")      # the graphics card's HDMI audio
               for _, p in audio_notice._sound(hardware))


def apply(cfg, hardware, enabled_kexts, darwin_major, change):
    """Policy-pass rule: nmxaudio=1 into boot-args when wants_fallback. Returns True when it was added."""
    if not wants_fallback(hardware, enabled_kexts, darwin_major):
        return False
    nv = cfg["NVRAM"]["Add"].setdefault(BOOT, {})
    args = (nv.get("boot-args") or "").split()
    if any(a.startswith("nmxaudio=") for a in args):
        return False   # an explicit choice (nmxaudio=0 turns it off) is left as it is
    nv["boot-args"] = " ".join(args + [ARG])
    change("nmxaudio-fallback", "", ARG,
           "no AppleALC layout for this PC's audio codec on macOS 15; the NullMoth HD Audio driver is the fallback")
    return True
