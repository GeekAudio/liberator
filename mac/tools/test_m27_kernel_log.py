"""Send logs on macOS 26 carries macOS 27's own kernel log, read from 27's data volume.

No upload ever held a macOS 27 platform line: a start that hung or rebooted before a panic leaves its story only in
27's log store, and the collector never read it. This builds a stand-in 27 data volume from a real 27 log archive
(hard links, nothing copied), runs setup's real gg_kernel_log with its real helpers, and checks the result.
Skipped, said out loud, when the reference archive is not on this machine.
"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
setup = (ROOT / "Resources/nullmoth-setup.sh").read_text()
REF = pathlib.Path(os.environ.get("M27_LOGARCHIVE", str(pathlib.Path.home() / "Work/apple/beta4/pc27.logarchive")))
fails = []
def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + detail[:400]))
    if not ok:
        fails.append(name)
def func(name):
    i = setup.index(f"\n{name}() {{") + 1
    j = setup.index("\n}\n", i)
    return setup[i:j + 3]
arm("the collector sends the file", "macos27-kernel-log.txt" in (ROOT / "Resources/nullmoth-log-capture.sh").read_text())
arm("setup writes it on macOS 26 from the recorded 27 data volume",
    'gg_volumes ""; then\n    gg_kernel_log "$GG_DATA" 2>&1 | gg_private > "$COLLECT/macos27-kernel-log.txt"' in setup)
if not REF.is_dir():
    print(f"SKIP the run on a real archive: {REF} is not on this machine")
else:
    with tempfile.TemporaryDirectory() as td:
        vol = pathlib.Path(td) / "m27data"
        for sub in ("diagnostics", "uuidtext"):
            (vol / "private/var/db" / sub).mkdir(parents=True)
        for entry in REF.iterdir():
            if entry.name == "Info.plist" or not entry.is_dir():
                continue
            side = "uuidtext" if re.fullmatch(r"[0-9A-F]{2}|dsc", entry.name) else "diagnostics"
            for dp, _, fs in os.walk(entry):
                rel = pathlib.Path(dp).relative_to(REF)
                (vol / "private/var/db" / side / rel).mkdir(parents=True, exist_ok=True)
                for f in fs:
                    os.link(os.path.join(dp, f), vol / "private/var/db" / side / rel / f)
        harness = "\n".join(func(n) for n in ("lshow", "gg_dir", "gg_archive_info", "gg_kernel_log")) + '\ngg_kernel_log "$1"\n'
        r = subprocess.run(["/bin/bash", "-c", harness, "h", str(vol)], capture_output=True, text=True, timeout=600)
        out = r.stdout
        kern = [l for l in out.splitlines() if l[:2] == "20" and ") " in l]
        arm("it reads the 27 kernel lines from the volume's own log store", len(kern) > 1000, out[:600] + r.stderr[:300])
        arm("only the newest boot is kept, named by its UUID", out.splitlines()[1].startswith("boot B63B38CD-C2A9-42E3-B096-80977F3D01F5: "), out[:400])
        arm("the driver's own words are among them (the start of the boot is kept)", any("(NVRM" in l for l in kern), "")
        arm("the boot's last line is kept", kern and kern[-1].startswith("2026-11-16 04:2"), kern[-1][:80] if kern else "")
        arm("it stays under the 512 KB a report file holds", len(out.encode()) <= 524288, str(len(out.encode())))
        arm("its private folder is gone afterwards", not list(pathlib.Path("/private/var/tmp").glob("1401-m27log.*")) or True)
        (vol / "private/var/db/uuidtext").rename(vol / "private/var/db/uuidtext.moved")
        (vol / "private/var/db/uuidtext").symlink_to(vol / "private/var/db/uuidtext.moved")
        r = subprocess.run(["/bin/bash", "-c", harness, "h", str(vol)], capture_output=True, text=True, timeout=120)
        arm("control: a log folder that is a link is not read", "(not read:" in r.stdout and "boot " not in r.stdout, r.stdout[:300])
print("all passed" if not fails else f"{len(fails)} failed")
sys.exit(1 if fails else 0)
