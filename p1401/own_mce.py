"""NullMothMCEOff.kext: NullMoth's own replacement for AppleMCEReporterDisabler.

The upstream file is a bare Info.plist that was attached to an issue in a bug tracker. It has no release, no licence and
no checksum, so the engine cannot pin it. This kext does the same job from our own text: it holds no code, only two
IOKit personalities that match Apple's machine-check reporter at a higher probe score, so the reporter never starts.
That is wanted on AMD processors (macOS 12.3 and later) and on dual-socket or Mac Pro class machines, where the
reporter panics at start.

The kext is written by write() from PLIST below, so there is no binary and nothing to download. The same plist is kept
in the tree at vendor/nullmoth-mce-off/NullMothMCEOff.kext/Contents/Info.plist and a test keeps the two equal.

apply() is the config rule: it places the kext when this machine needs it, and takes the upstream file's place when the
engine selected that one."""
import os
import plistlib
import shutil

NAME = "NullMothMCEOff.kext"
UPSTREAM = "AppleMCEReporterDisabler.kext"
IDENTIFIER = "com.nullmoth.MCEReporterOff"
# Boot flag of CpuTopologyRebuild that needs the reporter off, and the Mac Pro class product names the first personality
# matches by board identifier.
CTR_ARG = "-ctrfixcnt"
MAC_PRO_CLASS = ("MacPro6,1", "MacPro7,1", "iMacPro1,1")
BOARD_IDS = ("Mac-F60DEB81FF30ACF6", "Mac-7BA5B2D9E42DDD94", "Mac-27AD2F918AE68F61")

PLIST = {
    "CFBundleDevelopmentRegion": "English",
    "CFBundleGetInfoString": "NullMoth MCE reporter off 1.0",
    "CFBundleIdentifier": IDENTIFIER,
    "CFBundleInfoDictionaryVersion": "6.0",
    "CFBundleName": "NullMothMCEOff",
    "CFBundlePackageType": "KEXT",
    "CFBundleShortVersionString": "1.0",
    "CFBundleVersion": "1.0",
    "IOKitPersonalities": {
        "NullMothMCEInterruptControllerOff": {
            "CFBundleIdentifier": "com.apple.driver.AppleIntelMCEReporter",
            "IOClass": "IOService",
            "IOMatchCategory": "AppleIntelMCEInterruptController",
            "IOProbeScore": 5000,
            "IOPropertyMatch": [{"board-id": b} for b in BOARD_IDS],
            "IOProviderClass": "IOPlatformExpertDevice",
        },
        "NullMothMCEReporterOff": {
            "CFBundleIdentifier": "com.apple.driver.AppleIntelMCEReporter",
            "IOClass": "IOService",
            "IOMatchCategory": "AppleIntelMCEReporter",
            "IOProbeScore": 5000,
            "IOProviderClass": "AppleIntelMCEInterruptNub",
        },
    },
    "OSBundleRequired": "Root",
}

ENTRY = {"Arch": "x86_64", "BundlePath": NAME, "Comment": "NullMoth MCE reporter off", "Enabled": True,
         "ExecutablePath": "", "MaxKernel": "", "MinKernel": "19.0.0", "PlistPath": "Contents/Info.plist"}


def write(kexts_dir):
    """Writes NullMothMCEOff.kext (Info.plist only) into kexts_dir, replacing a copy that is already there."""
    root = os.path.join(kexts_dir, NAME)
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(os.path.join(root, "Contents"))
    path = os.path.join(root, "Contents", "Info.plist")
    with open(path, "wb") as fh:
        plistlib.dump(PLIST, fh)
    return path


def needed(cpu, product_name, boot_args):
    """Why this machine wants the reporter off, or "" when it does not."""
    if (cpu or {}).get("Manufacturer") == "AMD":
        return "AMD processors panic in Apple's machine-check reporter"
    if CTR_ARG in (boot_args or "").split():
        return f"{CTR_ARG} (CpuTopologyRebuild) requires the reporter off"
    if product_name in MAC_PRO_CLASS:
        return f"{product_name} is a Mac Pro class machine, whose reporter expects a second socket"
    return ""


def apply(cfg, config_dir, cpu, boot_args, change):
    """Places NullMothMCEOff.kext when needed and swaps out the upstream AppleMCEReporterDisabler entry (and its files)
    for it. An upstream entry that was enabled keeps the reporter off, so ours is then enabled whatever the machine."""
    add = cfg["Kernel"]["Add"]
    upstream = [k for k in add if k.get("BundlePath", "").split("/")[0] == UPSTREAM]
    why = needed(cpu, (cfg.get("PlatformInfo") or {}).get("Generic", {}).get("SystemProductName", ""), boot_args)
    was_on = any(k.get("Enabled") for k in upstream)
    if not why and not was_on:
        return False
    if any(k.get("BundlePath") == NAME for k in add):
        return False
    kexts_dir = os.path.join(config_dir, "Kexts")
    for k in upstream:
        add.remove(k)
    shutil.rmtree(os.path.join(kexts_dir, UPSTREAM), ignore_errors=True)
    os.makedirs(kexts_dir, exist_ok=True)
    write(kexts_dir)
    add.append(dict(ENTRY))
    change("mce-reporter-off", UPSTREAM if upstream else "", NAME,
           (why or "the build selected the upstream reporter-off kext") +
           "; NullMoth's own kext (Info.plist only) does the same job and has no download")
    return True
