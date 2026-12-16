#!/usr/bin/env python3
"""The userland layout against what the installer and the Metal plugin do with it. Setup copies the package's gpu-userland to
/Library/NullMoth/gpu-userland and then, flat, into /Library/GPUBundles/nvmtl (and its uninstall removes exactly those files); the plugin opens
the AMD/Intel ICD manifests and libraries at the top of /Library/GPUBundles/nvmtl, and libnmxvt is loaded from /Library/NullMoth/gpu-userland/video.
This simulates both copies into a temporary root and checks that every path the plugin and libnmxvt open exists, that every manifest's
library_path resolves, and that the uninstall leaves NVK's files alone.
With USERLAND_DIR (an output of tools/release_userland.sh) the real files are used, and their dependencies and compiled-in data path are checked too;
without it a stand-in is made from userland/LAYOUT.txt and the manifest template. DRIVER_SRC: the driver tree (plugin/nvmtl_vk.c, plugin/NVMTLDevice.m).
  usage: test_setup_layout.py [--old]    (--old: the revision before userland/LAYOUT.txt existed fails)
"""
import json, os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "5f042c3"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def ditto(src, dst):
    subprocess.run(["ditto", str(src), str(dst)], check=True)


def main():
    if "--old" in sys.argv:
        r = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{BEFORE}:userland/LAYOUT.txt"], capture_output=True)
        check("the userland layout is written down (userland/LAYOUT.txt)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    drv = pathlib.Path(os.environ.get("DRIVER_SRC", str(pathlib.Path.home() / "nvidia-macos-driver")))
    layout = [l.strip() for l in (ROOT / "userland/LAYOUT.txt").read_text().splitlines() if l.strip() and not l.startswith("#")]
    real = os.environ.get("USERLAND_DIR", "")
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        pkg = t / "pkg/Library/NullMoth/gpu-userland"
        if real:
            shutil.copytree(real, pkg, symlinks=True)
        else:
            for f in layout:
                (pkg / f).parent.mkdir(parents=True, exist_ok=True)
                if f.endswith("_icd.json"):
                    v = f.split("_")[0]
                    tpl = (ROOT / "userland/icd.json.in").read_text().replace("@API@", "1.4.363").replace("@LIB@", f"libvulkan_{v}.dylib")
                    (pkg / f).write_text(tpl)
                else:
                    (pkg / f).write_text("x")
        (pkg / "video").mkdir(exist_ok=True)
        (pkg / "video/libnmxvt.dylib").write_text("x")
        # what setup does (mac/Resources/nullmoth-setup.sh): two copies, the second into the directory NVK already uses
        nm, gb = t / "root/Library/NullMoth/gpu-userland", t / "root/Library/GPUBundles/nvmtl"
        gb.mkdir(parents=True)
        (gb / "libvulkan_nouveau.dylib").write_text("nvk")
        (gb / "nvk_icd.json").write_text("{}")
        ditto(pkg, nm)
        ditto(nm, gb)
        # the paths the plugin opens for the AMD and Intel vendors, read from its source when it is at hand
        wanted = {"/Library/GPUBundles/nvmtl/radeon_icd.json", "/Library/GPUBundles/nvmtl/intel_icd.json",
                  "/Library/GPUBundles/nvmtl/libvulkan_radeon.dylib", "/Library/GPUBundles/nvmtl/libvulkan_intel.dylib",
                  "/Library/GPUBundles/nvmtl/libvulkan.dylib", "/Library/NullMoth/gpu-userland/video/libnmxvt.dylib"}
        src_note = "expected list (driver source not found)"
        vk, dm = drv / "plugin/nvmtl_vk.c", drv / "plugin/NVMTLDevice.m"
        if vk.exists() and dm.exists():
            lit = set(re.findall(r'"(/Library/GPUBundles/nvmtl/[^"]+)"', vk.read_text())) | set(re.findall(r'"(/Library/NullMoth/gpu-userland/[^"]+)"', dm.read_text()))
            lit = {p for p in lit if not any(k in p for k in ("nvk_icd", "nouveau", "nvrm610", "failed-air", "nvmtl-"))}
            lit = {p for p in lit if p.endswith((".json", ".dylib"))}
            check("every AMD/Intel path in the plugin source is one the layout provides (nothing the plugin opens is missing from the expected list)", lit <= wanted, str(sorted(lit - wanted)))
            src_note = "paths read from the plugin source"
            wanted |= lit
        for p in sorted(wanted):
            check(f"after setup's two copies, {p} exists ({src_note})", (t / "root" / p.lstrip("/")).exists())
        for j in sorted(gb.glob("*_icd.json")):
            if j.name == "nvk_icd.json":
                continue
            lp = json.loads(j.read_text())["ICD"]["library_path"]
            res = pathlib.Path(lp) if lp.startswith("/") else j.parent / lp
            check(f"{j.name}: library_path {lp} resolves to a file after setup" + (" (relative to the manifest, so it works in both copies)" if not lp.startswith("/") else ""), res.exists())
            nm_res = (nm / j.name).parent / lp if not lp.startswith("/") else None
            check(f"{j.name}: the same manifest also resolves in /Library/NullMoth/gpu-userland", nm_res is None or nm_res.exists())
        if real:
            for l in sorted(gb.glob("*.dylib")):
                if l.is_symlink():
                    continue
                for d in subprocess.run(["otool", "-L", str(l)], capture_output=True, text=True).stdout.splitlines()[1:]:
                    dep = d.split()[0]
                    if dep.startswith("@rpath/"):
                        check(f"{l.name}: {dep} is found beside it", (l.parent / dep[7:]).exists())
            ids = subprocess.run(["strings", "-a", str(gb / "libdrm_amdgpu.1.dylib")], capture_output=True, text=True).stdout
            check("libdrm_amdgpu looks for amdgpu.ids at the path setup installs it to", "/Library/GPUBundles/nvmtl/share/libdrm/amdgpu.ids" in ids and (gb / "share/libdrm/amdgpu.ids").exists())
        # setup's uninstall: remove, from nvmtl, every file the package holds; then the two share directories if empty
        for f in [p for p in nm.rglob("*") if p.is_file() or p.is_symlink()]:
            (gb / f.relative_to(nm)).unlink(missing_ok=True)
        for d in ("share/libdrm", "share/drirc.d", "share"):
            try:
                (gb / d).rmdir()
            except OSError:
                pass
        check("the uninstall leaves NVK's files in place", (gb / "libvulkan_nouveau.dylib").exists() and (gb / "nvk_icd.json").exists())
        check("and removes the AMD/Intel ICD files", not (gb / "radeon_icd.json").exists() and not (gb / "libvulkan_radeon.dylib").exists())
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
