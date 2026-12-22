"""Plain-language audio notices decided from the hardware scan alone.

DSP-mode audio (Intel Smart Sound / AMD audio coprocessor): many laptops put their audio behind a DSP function instead of
a plain HD Audio function. The speakers and headphones usually still sit on an HD Audio link, which the NMXAudio driver
(macOS 26 and later) can drive; the digital microphone needs the DSP and has no macOS driver. A laptop with only the DSP
function and no HD Audio codec in the scan may have no internal audio at all. The scan carries no PCI class, so the DSP
function is recognised by its name; the wording says "may" and names the ways out (BIOS audio mode, a USB audio adapter,
Bluetooth) instead of promising or refusing.

Codec without a layout (macOS 15): AppleALC needs a layout for the codec. When the engine selects no audio kext for a
machine that has a codec, the build would silently have no audio; the notice says so and names the way out.
"""
import re

_DSP_NAME = re.compile(r"smart sound|\bsst\b|\bsof\b|audio coprocessor|audio processor|\bdsp\b|\bacp\b", re.I)
_AMD_ACP_IDS = ("1022-15E2", "1022-15E4", "1022-15E5", "1022-15E6")   # the ACP function ids; UNVERIFIED against a scan


def _sound(report):
    s = (report or {}).get("Sound") or {}
    return [(name, p) for name, p in s.items() if isinstance(p, dict)] if isinstance(s, dict) else []


def _is_hda(props):
    return str(props.get("Bus Type", "")).upper() == "HDAUDIO" or bool(props.get("Codec ID"))


def _is_dsp(name, props):
    dev = str(props.get("Device ID", "")).upper()
    return bool(_DSP_NAME.search(str(name))) or dev in _AMD_ACP_IDS


def dsp_notice(report):
    """A notice string, or None. DSP function seen: say what works and the ways out; no HD Audio codec seen: say that
    the internal audio may not work at all."""
    sound = _sound(report)
    dsp = [(n, p) for n, p in sound if _is_dsp(n, p) and not _is_hda(p)]
    if not dsp:
        return None
    label = ", ".join(n for n, _ in dsp[:2])
    hda = [p for _, p in sound if _is_hda(p) and not str(p.get("Device ID", "")).upper().startswith("10DE")]
    if hda:
        return (f"Audio: this PC also has a DSP-mode audio function ({label}). Speakers and headphones on the HD Audio "
                "codec work (macOS 15 with AppleALC, macOS 26 with NullMoth's NMXAudio driver); the built-in digital "
                "microphone needs the DSP and may not work.")
    return (f"Audio: this PC's audio is behind a DSP function ({label}) and the scan found no HD Audio codec, so the "
            "internal speakers and microphone may not work. Look in the BIOS for an audio mode option (HD Audio / DSP / "
            "Smart Sound) and choose HD Audio, or use a USB audio adapter, a USB-C headset or Bluetooth audio; those "
            "need no driver. On macOS 26 and later NullMoth's NMXAudio driver tries DSP-mode Intel controllers that "
            "still answer as HD Audio (unproven).")


def codec_without_kext_notice(report, kexts, darwin_major):
    """macOS 15 only: a codec is present but the engine selected no audio kext (AppleALC has no layout for it)."""
    if darwin_major >= 25:
        return None
    codecs = [p.get("Codec ID") for _, p in _sound(report) if p.get("Codec ID") and _is_hda(p)]
    if not codecs:
        return None
    on = {k.name for k in kexts if getattr(k, "checked", False)}
    if on & {"AppleALC", "VoodooHDA", "SimpleHDA"}:
        return None
    if darwin_major == 24:   # audio_fallback.py writes nmxaudio=1 for exactly this case (macOS 15)
        return (f"Audio: AppleALC has no layout for this PC's audio codec ({codecs[0]}), so NullMoth's NMXAudio driver is "
                "used as the fallback on macOS 15 (the build turns it on with nmxaudio=1; the Mac app installs it after "
                "macOS). It is unproven for this codec: if the internal audio does not work, HDMI audio, a USB audio "
                "adapter and Bluetooth audio work.")
    return (f"Audio: AppleALC has no layout for this PC's audio codec ({codecs[0]}), so this build installs no audio "
            "driver and the internal audio will be silent on macOS 15. HDMI audio, a USB audio adapter and Bluetooth "
            "audio work. On macOS 26 and later NullMoth's NMXAudio driver covers HD Audio codecs without a layout.")
