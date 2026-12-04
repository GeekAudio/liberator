"""PCs whose analog audio is not an HD Audio controller (AUD-A4): tell the user before the build, never promise.

Many 11th-gen and newer Intel laptops, and AMD laptops with the audio co-processor, route the speakers through a DSP
(Intel Smart Sound, AMD ACP) that macOS has no driver for. The BIOS often has an HD Audio option that exposes a normal
class 0x0403 controller instead. This module classifies the audio-related PCI functions of the scan:

- Intel function of class 0x0401 (multimedia audio, the DSP / SOF-mode controller) with no Intel class 0x0403 controller.
- AMD audio co-processor (ACP_IDS) with no AMD class 0x0403 controller.

The scan must carry the audio functions: entries of report["Sound"] with "Bus Type" "PCI", "Device ID" "VVVV-DDDD" and
"PCI Class" as four hex digits ("0401" or "0403"). A report without a "PCI Class" on any entry returns no notice, since
absence of the field is not evidence that the PC has no HD Audio controller (UNKNOWN, not "clean").

Wording is "may not work": the DSP-mode controller can coexist with a working path on some machines."""

HDA_CLASS = "0403"
DSP_CLASS = "0401"
INTEL, AMD = "8086", "1022"
# AMD audio co-processor device ids. UNVERIFIED beyond 15E2 (Linux sound/soc/amd lists ACP revisions under 1022:15E2);
# add an id here only with the report that shows it.
ACP_IDS = ("15E2",)

NOTE_DSP = ("Audio: this PC's speakers may be driven by an Intel Smart Sound (DSP) controller, which macOS has no driver "
            "for. A BIOS option for HD Audio (sometimes called 'DSP' or 'Audio mode') may expose a controller that works; "
            "otherwise use a USB audio adapter, HDMI audio or Bluetooth. Sound may not work on this PC.")
NOTE_ACP = ("Audio: this PC's speakers may be driven by the AMD audio co-processor, which macOS has no driver for. Use a "
            "USB audio adapter, HDMI audio or Bluetooth, or check the BIOS for an HD Audio option. Sound may not work on "
            "this PC.")


def _entries(section):
    """The entries of a report section as a list of dicts: the Windows scan writes {name: props}, the probe a list."""
    if isinstance(section, dict):
        return [e for e in section.values() if isinstance(e, dict)]
    return [e for e in section or [] if isinstance(e, dict)]


def _functions(report):
    """[(vendor, device, class)] for every PCI sound entry that names its class; None when none does."""
    out = []
    for e in _entries((report or {}).get("Audio Functions")) + _entries((report or {}).get("Sound")):
        if str(e.get("Bus Type", "")).upper() != "PCI":
            continue
        did = (e.get("Device ID") or "").upper().split("-")
        cls = (e.get("PCI Class") or "").upper().replace("0X", "")[:4]
        if len(did) == 2 and len(cls) == 4:
            out.append((did[0], did[1], cls))
    return out or None


def _buses(report):
    """The set of upper-case Bus Type values on the Sound entries. The Windows scan (Hardware Sniffer) writes the first
    segment of each media device's PnP id there: HDAUDIO when the Microsoft HD Audio driver owns the codec, INTELAUDIO
    when Intel's Smart Sound driver does, ACP for the AMD audio co-processor. It carries no PCI class."""
    return {str(e.get("Bus Type", "")).upper() for e in _entries((report or {}).get("Sound"))}


def notes(report):
    out = []
    fns = _functions(report)
    if fns is not None:
        intel_hda = any(v == INTEL and c == HDA_CLASS for v, _d, c in fns)
        if any(v == INTEL and c == DSP_CLASS for v, _d, c in fns) and not intel_hda:
            out.append(NOTE_DSP)
        amd_hda = any(v == AMD and c == HDA_CLASS for v, _d, c in fns)
        if any(v == AMD and d in ACP_IDS for v, d, _c in fns) and not amd_hda:
            out.append(NOTE_ACP)
        return out
    # No class on any entry: the Windows scan. Smart Sound or the co-processor driver is the only owner of the audio,
    # and nothing on the Microsoft HD Audio bus, is the same evidence as the macOS reading above.
    buses = _buses(report)
    if "HDAUDIO" not in buses:
        if "INTELAUDIO" in buses:
            out.append(NOTE_DSP)
        if "ACP" in buses:
            out.append(NOTE_ACP)
    return out
