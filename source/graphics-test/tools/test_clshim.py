#!/usr/bin/env python3
"""The OpenCL shim (tools/gen_clshim.py, tools/build_clshim.sh): the generated renaming and interposing files on a synthetic loader, and,
with CL_LOADER_DIR and CL_HEADERS_DIR (the Khronos ICD loader and OpenCL headers), a build and an end-to-end run: an application that
links OpenCL.framework sees the platform of a fake ICD vendor instead of Apple's when the shim is inserted, and Apple's without it.
  usage: test_clshim.py [--old]     (--old: the revision before the shim existed fails)
"""
import os, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BEFORE = "b41cd41"
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


TBD = """--- !tapi-tbd
tbd-version: 4
targets: [ x86_64-macos ]
install-name: '/System/Library/Frameworks/OpenCL.framework/Versions/A/OpenCL'
exports:
  - targets: [ x86_64-macos ]
    symbols: [ _clGetPlatformIDs, _clGetPlatformInfo, _clCreateBuffer, _clLogMessagesToStderrAPPLE ]
  - targets: [ x86_64-macos ]
    symbols: [ _clCreateImage2D ]
...
"""
LOADER = """
CL_API_ENTRY cl_int CL_API_CALL
clGetPlatformIDs(cl_uint n, cl_platform_id *p, cl_uint *c) { return 0; }
CL_API_ENTRY cl_int CL_API_CALL clGetPlatformInfo(cl_platform_id p, cl_platform_info i, size_t s, void *v, size_t *r) { return 0; }
CL_API_ENTRY cl_mem CL_API_CALL
clCreateBuffer(cl_context c, cl_mem_flags f, size_t s, void *h, cl_int *e) { return 0; }
CL_API_ENTRY cl_int CL_API_CALL
clIcdOnlyThing(void) { return 0; }
"""

FAKE = r'''
#include <CL/cl.h>
#include <CL/cl_icd.h>
#include <string.h>
#include <stdlib.h>
static cl_int CL_API_CALL pinfo(cl_platform_id p, cl_platform_info i, size_t sz, void *v, size_t *r) {
    const char *s = i == CL_PLATFORM_NAME ? "NMXFake" : i == CL_PLATFORM_VENDOR ? "NullMoth" : i == CL_PLATFORM_VERSION ? "OpenCL 3.0 fake" :
                    i == CL_PLATFORM_PROFILE ? "FULL_PROFILE" : i == CL_PLATFORM_EXTENSIONS ? "cl_khr_icd" : i == CL_PLATFORM_ICD_SUFFIX_KHR ? "NMX" : 0;
    if (!s) return CL_INVALID_VALUE;
    if (r) *r = strlen(s) + 1;
    if (v) { if (sz < strlen(s) + 1) return CL_INVALID_VALUE; strcpy(v, s); }
    return CL_SUCCESS;
}
static struct _cl_icd_dispatch disp;
struct _cl_platform_id { struct _cl_icd_dispatch *dispatch; };
static struct _cl_platform_id plat = { &disp };
CL_API_ENTRY void *CL_API_CALL clGetExtensionFunctionAddress(const char *name);
CL_API_ENTRY cl_int CL_API_CALL clIcdGetPlatformIDsKHR(cl_uint n, cl_platform_id *p, cl_uint *c);
CL_API_ENTRY void *CL_API_CALL clGetExtensionFunctionAddress(const char *name) { return strcmp(name, "clIcdGetPlatformIDsKHR") ? 0 : (void *)clIcdGetPlatformIDsKHR; }
CL_API_ENTRY cl_int CL_API_CALL clIcdGetPlatformIDsKHR(cl_uint n, cl_platform_id *p, cl_uint *c) {
    disp.clGetPlatformInfo = pinfo;
    if (c) *c = 1;
    if (p && n) p[0] = &plat;
    return CL_SUCCESS;
}
'''
APP = r'''
#include <OpenCL/opencl.h>
#include <stdio.h>
int main(void) {
    cl_uint n = 0; cl_platform_id p[8];
    cl_int e = clGetPlatformIDs(8, p, &n);
    printf("rc=%d n=%u", e, n);
    for (cl_uint i = 0; i < n; i++) { char name[128] = ""; clGetPlatformInfo(p[i], CL_PLATFORM_NAME, sizeof name, name, 0); printf(" [%s]", name); }
    printf("\n");
    return 0;
}
'''


def main():
    old = "--old" in sys.argv
    if old:
        r = subprocess.run(["git", "-C", str(ROOT), "cat-file", "-e", f"{BEFORE}:tools/gen_clshim.py"], capture_output=True)
        check("the OpenCL shim generator exists (tools/gen_clshim.py)", r.returncode == 0)
        print(f"old revision: {'FAILED' if bad else 'all passed'} ({bad} failing)")
        sys.exit(1 if bad else 0)
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "loader/loader").mkdir(parents=True)
        (d / "loader/loader/icd_dispatch_generated.c").write_text(LOADER)
        (d / "f.tbd").write_text(TBD)
        r = subprocess.run([sys.executable, str(ROOT / "tools/gen_clshim.py"), str(d / "loader"), str(d / "f.tbd"), str(d / "out")], capture_output=True, text=True)
        check("the generator runs on a loader and a framework description", r.returncode == 0, r.stderr.strip()[-200:])
        ren = (d / "out/rename.h").read_text()
        shim = (d / "out/shim.c").read_text()
        check("every function the loader defines is renamed, including one the framework does not have",
              all(f"#define {n} nmxcl_{n}\n" in ren for n in ("clGetPlatformIDs", "clGetPlatformInfo", "clCreateBuffer", "clIcdOnlyThing")))
        check("only functions in both the loader and the framework are interposed (three of the framework's four; clCreateImage2D and the APPLE-only one are left to it)",
              shim.count("NMX_INTERPOSE(nmxcl_") == 3 and "nmxcl_clGetPlatformIDs, clGetPlatformIDs" in shim and "clIcdOnlyThing" not in shim.replace("NMX_INTERPOSE", "")
              and "nmxcl_clCreateImage2D" not in shim and "clLogMessagesToStderrAPPLE" not in shim, str(shim.count("NMX_INTERPOSE(nmxcl_")))
        check("the shim points the loader at the NullMoth ICD directory unless the user set OCL_ICD_VENDORS", "OCL_ICD_VENDORS" in shim and "NMX_ICD_VENDORS_DEFAULT" in shim)
        check("the interposing tuples go in the section dyld reads", '"__DATA,__interpose"' in shim)
        ld, hd = os.environ.get("CL_LOADER_DIR", ""), os.environ.get("CL_HEADERS_DIR", "")
        if not (ld and hd):
            print("note: CL_LOADER_DIR / CL_HEADERS_DIR not set: the build and the end-to-end run were not done")
        else:
            arch = subprocess.run(["uname", "-m"], capture_output=True, text=True).stdout.strip()
            env = dict(os.environ, ARCH=arch, NMX_ICD_VENDORS=str(d / "vendors"))
            r = subprocess.run(["bash", str(ROOT / "tools/build_clshim.sh"), ld, hd, str(d / "shim")], capture_output=True, text=True, env=env)
            check("the shim builds from the Khronos ICD loader", r.returncode == 0 and (d / "shim/libnmxclshim.dylib").exists(), r.stdout[-200:] + r.stderr[-300:])
            exports = subprocess.run(["nm", "-gU", str(d / "shim/libnmxclshim.dylib")], capture_output=True, text=True).stdout.strip()
            check("it exports nothing (the renamed loader is private to it)", exports == "", exports[:100])
            (d / "vendors").mkdir()
            (d / "fake.c").write_text(FAKE)
            (d / "app.c").write_text(APP)
            inc = [f"-I{hd}", f"-I{ld}/include", "-DCL_TARGET_OPENCL_VERSION=300"]
            subprocess.run(["cc", "-dynamiclib", "-w", *inc, str(d / "fake.c"), "-o", str(d / "libfake.dylib")], check=True)
            (d / "vendors/fake.icd").write_text(str(d / "libfake.dylib") + "\n")
            subprocess.run(["cc", "-w", "-Wno-deprecated-declarations", str(d / "app.c"), "-framework", "OpenCL", "-o", str(d / "app")], check=True)
            plain = subprocess.run([str(d / "app")], capture_output=True, text=True).stdout.strip()
            shimmed = subprocess.run([str(d / "app")], capture_output=True, text=True,
                                     env=dict(os.environ, DYLD_INSERT_LIBRARIES=str(d / "shim/libnmxclshim.dylib"))).stdout.strip()
            check("without the shim the application sees Apple's platform and not the fake vendor's", "NMXFake" not in plain and plain.startswith("rc=0"), plain)
            tr = subprocess.run([str(d / "app")], capture_output=True, text=True,
                                env=dict(os.environ, OCL_ICD_ENABLE_TRACE="1", DYLD_INSERT_LIBRARIES=str(d / "shim/libnmxclshim.dylib"))).stderr
            check("with the shim inserted the same application sees the ICD vendor's platform (and only it)", shimmed == "rc=0 n=1 [NMXFake]", shimmed + " " + " | ".join(l.split(": ", 1)[-1] for l in tr.splitlines()[:4]))
    if bad:
        print(f"{bad} failing"); sys.exit(1)
    print("all passed")


main()
