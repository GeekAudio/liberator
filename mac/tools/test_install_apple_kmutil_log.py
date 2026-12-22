#!/usr/bin/env python3
"""install-apple.sh: when kmutil refuses, its exit code and output are saved for the support-log collector, bounded, with
the work folder and home folder not shown; a refusal that names a droppable driver does not leave a failure log."""
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_install_apple_pc as base  # noqa: E402

arm = base.arm
HOME_FAKE = "/" + "Users" + "/" + "someone"
LOG = "Library/NullMoth/golden-gate/apple-kmutil-failure.log"


def failing(td, body):
    pay, sysv, data, ext, km = base.world(td)
    base.touch(km, '#!/bin/bash\nif [ "$1" = create ]; then ' + body + ' fi\nexit 0\n')
    os.chmod(km, 0o755)
    base.kext(ext, "AppleIntelCFLGraphicsFramebuffer.kext", base.CFL)
    import subprocess
    env = dict(os.environ, GG_EFIKIND="mac")
    a = ["/bin/bash", base.SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--apply", "--kmutil", km,
         "--tahoe-ext", ext, "--gfx-ids", f"{base.CFL} {base.CPUPM}", "--model", "iMac19,1"]
    r = subprocess.run(a, capture_output=True, text=True, env=env)
    p = os.path.join(data, LOG)
    return r.returncode, r.stdout + r.stderr, open(p).read() if os.path.exists(p) else None


def facts(td, forced=True, no_codec=False):
    import subprocess
    pay, sysv, data, ext, km = base.world(td)
    bins = os.path.join(td, "fakebin")
    os.makedirs(bins)
    base.touch(os.path.join(bins, "ioreg"), '#!/bin/bash\ncase "$*" in *IOPCIDevice*) echo "+-o GFX0@2  <class IOPCIDevice>"; echo \'    "vendor-id" = <02100000>\'; echo \'    "device-id" = <ff6a0000>\';;'
               ' *IO80211Controller*) echo "+-o AirPort_BrcmNIC  <class AirPort_BrcmNIC>";; *IOFramebuffer*) echo "+-o NVRMNVDAFramebuffer@0  <class NVRMNVDAFramebuffer>";; *IOAudioDevice*) echo "+-o NMXAudioDevice  <class NMXAudioDevice>";; *AppleHDAController*) echo "+-o HDEF@1b  <class AppleHDAController>"; echo \'    "subsystem-id" = <00780610>\';;'
               ' *IOHDACodecDevice*) [ -n "$NO_CODEC" ] || echo \'    "IOHDACodecVendorID" = 0x10134208\';; *IONVMeController*) echo "+-o AppleNVMe  ' + HOME_FAKE + '/x";; esac\n')
    os.chmod(os.path.join(bins, "ioreg"), 0o755)
    base.touch(os.path.join(bins, "diskutil"), '#!/bin/bash\necho "/dev/disk0 internal"\n')
    os.chmod(os.path.join(bins, "diskutil"), 0o755)
    env = dict(os.environ, GG_EFIKIND="mac", GG_IOREG=os.path.join(bins, "ioreg"), GG_DISKUTIL=os.path.join(bins, "diskutil"))
    if no_codec:
        env["NO_CODEC"] = "1"
    if forced:
        env["GG_HWFACTS_FORCE"] = "1"
    a = ["/bin/bash", base.SCRIPT, "--payload", pay, "--system", sysv, "--data", data, "--apply", "--kmutil", km,
         "--tahoe-ext", ext, "--gfx-ids", f"{base.CFL} {base.CPUPM}", "--model", "Macmini8,1"]
    r = subprocess.run(a, capture_output=True, text=True, env=env)
    p = os.path.join(data, "Library/NullMoth/golden-gate/apple-hardware-facts.log")
    # "done": the install ran to its end as far as this user can take it (base.finished)
    return base.finished(r.returncode, r.stdout + r.stderr), open(p).read() if os.path.exists(p) else None


def main():
    with tempfile.TemporaryDirectory() as td:
        rc, out, log = failing(os.path.join(td, "a"),
                               'echo "kmutil: Data/Stack execution not permitted at ' + HOME_FAKE + '/x"; echo "work $PWD"; exit 7;')
        arm("a kmutil that fails with nothing nameable stops the install", rc == 1 and "did not link" in out, out)
        arm("its exit code and output are saved for the support log",
            log is not None and "kmutil exit code: 7" in log and "Data/Stack execution not permitted" in log, str(log))
        arm("the home folder is not shown in the saved log", log is not None and HOME_FAKE not in log and "~/x" in log, str(log))
        rc, out, log = failing(os.path.join(td, "b"), 'yes "line of output" | head -n 5000; exit 3;')
        arm("the saved output is bounded", log is not None and len(log) < 30000 and "kmutil exit code: 3" in log, str(len(log or "")))
        rc, out, log = failing(os.path.join(td, "c"), 'exit 0;')
        arm("kmutil exiting 0 but writing no collection is saved too",
            rc == 1 and log is not None and "kmutil exit code: 0" in log and "no collection file was written" in log, out + str(log))
        done, log = facts(os.path.join(td, "d"))
        arm("on a Mac the hardware facts (PCI ids, audio codec, storage) are saved before linking",
            done and log is not None and "vendor-id" in log and "00780610" in log and "10134208" in log and "T2=1" in log
            and "/dev/disk0" in log, str(log))
        arm("the home folder is not shown in the hardware facts", log is not None and HOME_FAKE not in log, str(log))
        arm("the Wi-Fi controller macOS published (or none) is in the hardware facts", log is not None and "AirPort_BrcmNIC" in log, str(log))
        arm("a framebuffer that is only a subclass of IOFramebuffer is listed (matched with -c, not by a class-name string)",
            log is not None and "NVRMNVDAFramebuffer" in log, str(log))
        with open(base.SCRIPT) as fh:
            src = fh.read()
        arm("the collector never greps for a literal 'class IOFramebuffer' or 'class IOHDACodecDevice' string",
            "class IOFramebuffer" not in src and "class IOHDACodecDevice" not in src, "literal class string found")
        done, log2 = facts(os.path.join(td, "f"), no_codec=True)
        arm("with no HDA codec objects the audio devices are listed instead",
            done and log2 is not None and "no HDA codec objects" in log2 and "NMXAudioDevice" in log2, str(log2))
        arm("control: with codec objects present the fallback is not used", "no HDA codec objects" not in log and "10134208" in log, log)
        done, log = facts(os.path.join(td, "e"), forced=False)
        arm("control: a model given by hand (a test run) saves nothing", done and log is None, str(log))
    print("all passed" if not base.FAILS else f"{len(base.FAILS)} failed")
    return 1 if base.FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
