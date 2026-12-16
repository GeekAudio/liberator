#!/usr/bin/env python3
"""The OpenCL part of the AMD/Intel package: make_opencl_bundle.sh makes a relocatable directory, package/build.sh ships it
with its licences, and package/check-vulkan.sh proves at install time that the Vulkan loader finds RADV or ANV.
  usage: test_opencl_package.py [--old]     (--old checks the package script of the revision before this change)
"""
import json, os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "4e24721"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


def sh(*a, env=None, cwd=None):
    return subprocess.run(list(map(str, a)), capture_output=True, text=True, env=env, cwd=cwd)


def make_dylib(path, name, deps=(), rpaths=(), src="int f(void){return 1;}"):
    c = path.with_suffix(".c")
    c.write_text(src)
    args = ["cc", "-dynamiclib", "-o", path, c, "-Wl,-install_name,%s" % name]
    for d in deps:
        args += [d]
    for r in rpaths:
        args += ["-Wl,-rpath,%s" % r]
    r = sh(*args)
    assert r.returncode == 0, r.stderr


def main():
    old = "--old" in sys.argv
    build = (sh("git", "-C", ROOT, "show", f"{BEFORE}:package/build.sh").stdout if old else (ROOT / "package/build.sh").read_text())
    check("the package script ships an opencl directory beside the Vulkan userland", 'ditto "$IN/opencl"' in build)
    check("the package script ships the install-time Vulkan check", "check-vulkan.sh" in build)
    check("the package script ships the OpenCL licences", "licenses/opencl" in build)
    check("the package script ships the video decoder library when it is given", "libnmxvt.dylib" in build)
    if old:
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        # the bundle: stand-ins with the same link structure as the real libraries
        (t / "build/lib").mkdir(parents=True); (t / "llvm/lib").mkdir(parents=True); (t / "r/lib").mkdir(parents=True)
        make_dylib(t / "llvm/lib/libLLVM.dylib", "@rpath/libLLVM.dylib")
        make_dylib(t / "build/libdrm.2.dylib", str(t / "build/libdrm.2.dylib"))
        make_dylib(t / "llvm/lib/libclang-cpp.dylib", "@rpath/libclang-cpp.dylib", [t / "llvm/lib/libLLVM.dylib"])
        make_dylib(t / "r/lib/libRusticlOpenCL.1.dylib", "x", [t / "build/libdrm.2.dylib", t / "llvm/lib/libLLVM.dylib"],
                   [str(t / "build/lib"), str(t / "llvm/lib")])
        out = t / "bundle"
        r = sh("bash", ROOT / "tools/make_opencl_bundle.sh", t / "r", t / "llvm", t / "build/libdrm.2.dylib", out)
        check("the bundle is accepted when nothing points outside the system and itself", r.returncode == 0, r.stderr.strip()[:200])
        libs = sorted(p.name for p in (out / "lib").iterdir())
        check("the bundle holds rusticl, LLVM, Clang, libdrm and the plain-name link",
              libs == ["libLLVM.dylib", "libRusticlOpenCL.1.dylib", "libRusticlOpenCL.dylib", "libclang-cpp.dylib", "libdrm.2.dylib"], " ".join(libs))
        deps = sh("otool", "-L", out / "lib/libRusticlOpenCL.1.dylib").stdout.split("\n", 1)[1]
        check("rusticl reaches libdrm and LLVM through @rpath, never a build path", "@rpath/libdrm.2.dylib" in deps and str(t) not in deps, deps.replace("\n"," ")[:300])
        rp = sh("otool", "-l", out / "lib/libRusticlOpenCL.1.dylib").stdout.split("\n", 1)[1]
        check("the rpaths are the library's own directory and the Vulkan loader's (the top of gpu-userland, where Zink looks for @rpath/libvulkan.1.dylib)", rp.count("path @loader_path") == 2 and "@loader_path/../.." in rp and str(t) not in rp, " ".join(l.strip() for l in rp.splitlines() if "path" in l))
        check("the ICD file names the installed library",
              (out / "etc/OpenCL/vendors/rusticl.icd").read_text().strip() == "/Library/NullMoth/gpu-userland/opencl/lib/libRusticlOpenCL.1.dylib")
        # a bundle that still points at a build directory is refused
        bad_r = t / "bad"; (bad_r / "lib").mkdir(parents=True)
        make_dylib(bad_r / "lib/libRusticlOpenCL.1.dylib", "x", [t / "build/libdrm.2.dylib"])
        r2 = sh("bash", "-c", "NMX_OPENCL_PREFIX=/x bash %s %s %s %s %s" % (ROOT / "tools/make_opencl_bundle.sh", bad_r, t / "llvm", t / "nonexistent.dylib", t / "o3"))
        check("a missing input stops the bundle", r2.returncode != 0)
        # the package
        inp = t / "in"
        for f in ["NMXGPU.kext/Contents/MacOS/NMXGPU", "accel/15/NMXAccel.kext/Contents/MacOS/NMXAccel",
                  "accel/26/NMXAccel.kext/Contents/MacOS/NMXAccel", "NMXNPU.kext/Contents/MacOS/NMXNPU",
                  "userland/lib/x", "npu-user/x", "nmxnpu-source.tar.gz"]:
            (inp / f).parent.mkdir(parents=True, exist_ok=True); (inp / f).write_text("x")
        import hashlib, json
        def seal(ud, pins=True):
            fl = {str(p.relative_to(ud)): hashlib.sha256(p.read_bytes()).hexdigest() for p in ud.rglob("*") if p.is_file() and p.name != "MANIFEST.json"}
            (ud / "MANIFEST.json").write_text(json.dumps({"pins": {"NMXPIN_MESA": "x"} if pins else {}, "files": fl}))
        seal(inp / "userland")
        ur = sh("bash", ROOT / "package/build.sh", "amd-intel", "9.9", inp, t / "pku")
        check("a userland directory with an unchanged manifest is accepted", ur.returncode == 0, ur.stderr.strip()[-150:])
        (inp / "userland/lib/x").write_text("changed")
        ur = sh("bash", ROOT / "package/build.sh", "amd-intel", "9.9", inp, t / "pkv")
        check("a userland file changed after the build is refused", ur.returncode != 0 and "release_userland" in ur.stderr)
        (inp / "userland/lib/x").write_text("x")
        (inp / "userland/MANIFEST.json").unlink()
        ur = sh("bash", ROOT / "package/build.sh", "amd-intel", "9.9", inp, t / "pkw")
        check("a userland directory without a manifest (assembled by hand) is refused", ur.returncode != 0 and "release_userland" in ur.stderr)
        seal(inp / "userland")
        for nm, withocl in (("a", False), ("b", True)):
            if withocl:
                subprocess.run(["cp", "-R", str(out), str(inp / "opencl")], check=True)
            r = sh("bash", ROOT / "package/build.sh", "amd-intel", "9.9", inp, t / ("pk" + nm))
            check("package %s builds" % nm, r.returncode == 0, r.stderr.strip()[-200:])
            sh("tar", "-xzf", t / ("pk" + nm) / "nullmoth-amd-intel-9.9.tar.gz", "-C", t / ("pk" + nm))
        pa, pb = t / "pka/pkgroot/Library/NullMoth", t / "pkb/pkgroot/Library/NullMoth"
        check("without an opencl input the package has no OpenCL", not (pa / "gpu-userland/opencl").exists())
        check("with it, the library, the ICD and the licences are in the package",
              (pb / "gpu-userland/opencl/lib/libRusticlOpenCL.1.dylib").exists() and (pb / "gpu-userland/opencl/etc/OpenCL/vendors/rusticl.icd").exists()
              and (pb / "licenses/opencl/LLVM-LICENSE.TXT").exists() and (pb / "licenses/opencl/SPIRV-LLVM-Translator-LICENSE.TXT").exists())
        check("the Vulkan check is installed in both packages", (pa / "bin/check-vulkan.sh").exists() and (pb / "bin/check-vulkan.sh").exists())
        check("without a video input the package has no video decoder", not (pa / "gpu-userland/video").exists())
        (inp / "video").mkdir()
        (inp / "video/libnmxvt.dylib").write_text("x")
        r = sh("bash", ROOT / "package/build.sh", "amd-intel", "9.9", inp, t / "pkc")
        sh("tar", "-xzf", t / "pkc/nullmoth-amd-intel-9.9.tar.gz", "-C", t / "pkc")
        check("with one, libnmxvt.dylib is in gpu-userland/video, executable, and in SHA256SUMS",
              (t / "pkc/pkgroot/Library/NullMoth/gpu-userland/video/libnmxvt.dylib").stat().st_mode & 0o111
              and "gpu-userland/video/libnmxvt.dylib" in (t / "pkc/pkgroot/SHA256SUMS").read_text())
        r = sh("bash", ROOT / "package/build.sh", "amd-intel-extras", "9.9", inp, t / "pkd")
        check("the extras product builds from the OpenCL bundle and the video library alone", r.returncode == 0, r.stderr.strip()[-150:])
        sh("tar", "-xzf", t / "pkd/nullmoth-amd-intel-extras-9.9.tar.gz", "-C", t / "pkd")
        nd = t / "pkd/pkgroot/Library/NullMoth"
        check("the extras package holds OpenCL, the video library, the Vulkan check and both sets of licences, and no kext",
              (nd / "gpu-userland/opencl/lib/libLLVM.dylib").exists() and (nd / "gpu-userland/video/libnmxvt.dylib").exists() and (nd / "bin/check-vulkan.sh").exists()
              and (nd / "licenses/opencl/LLVM-LICENSE.TXT").exists() and (nd / "licenses/video/SOURCE").exists() and not (nd / "kexts").exists())
        check("the extras package carries the launcher that inserts the OpenCL shim, and the ICD loader's licence",
              (nd / "bin/nmx-opencl-run").stat().st_mode & 0o111 and (nd / "licenses/opencl/OpenCL-ICD-Loader-LICENSE").exists())
        (inp / "opencl-shim").mkdir()
        (inp / "opencl-shim/libnmxclshim.dylib").write_text("x")
        sh("bash", ROOT / "package/build.sh", "amd-intel-extras", "9.9", inp, t / "pke")
        sh("tar", "-xzf", t / "pke/nullmoth-amd-intel-extras-9.9.tar.gz", "-C", t / "pke")
        check("given a shim it is installed beside rusticl in the opencl directory", (t / "pke/pkgroot/Library/NullMoth/gpu-userland/opencl/lib/libnmxclshim.dylib").exists())
        lr = sh("bash", "-c", f"NMX_USERLAND={t}/none bash {ROOT}/package/nmx-opencl-run /usr/bin/true")
        check("the launcher refuses when the shim is not installed", lr.returncode == 1 and "not installed" in lr.stderr)
        sums = (t / "pkb/pkgroot/SHA256SUMS").read_text()
        check("the OpenCL files are covered by SHA256SUMS", "gpu-userland/opencl/lib/libLLVM.dylib" in sums)
        chk = sh("shasum", "-a", "256", "--check", "--strict", "SHA256SUMS", cwd=t / "pkb/pkgroot")
        check("the checksums verify", chk.returncode == 0, chk.stderr.strip()[:120])
        # the install-time Vulkan check
        cv = ROOT / "package/check-vulkan.sh"
        U = t / "ud"
        def run(devs=None):
            env = dict(os.environ)
            if devs is not None:
                env["NMX_VKCHECK_DEVICES"] = devs
            return sh("bash", cv, U, env=env)
        check("no userland: refused", run("1002:73bf").returncode != 0)
        U.mkdir(exist_ok=True)
        check("no ICD manifest: refused", run("1002:73bf").returncode != 0)
        (U / "radeon_icd.json").write_text(json.dumps({"ICD": {"library_path": "./libvulkan_radeon.dylib", "api_version": "1.4.0"}}))
        check("an ICD naming a library that is not there: refused", run("1002:73bf").returncode != 0)
        (U / "libvulkan_radeon.dylib").write_text("x")
        r = run("1002:73bf"); check("a RADV device is found", r.returncode == 0 and "RADV device 1002:73bf" in r.stdout, r.stdout.strip()[-60:])
        r = run("8086:9a49"); check("an ANV device is found", r.returncode == 0 and "ANV device" in r.stdout)
        check("only an NVIDIA device: refused (nothing for the AMD/Intel driver to run on)", run("10de:2d05").returncode != 0)
        (U / "intel_icd.json").write_text("not json")
        check("a broken manifest: refused", run("1002:73bf").returncode != 0)
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
