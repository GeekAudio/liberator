#!/usr/bin/env python3
"""The AuxKC loader wears the kit's own name, and an upgrade removes only the kit's earlier Apple-named files.

Sources kit/driver/auxkcload-job.sh in a sandbox (volume roots are temp folders; chown is stubbed because the test is not
root) and checks: the job text names com.nullmoth.auxkcload and a program under /Library/NullMoth, nothing Apple-owned;
the earlier loader and job are removed only when their content is the kit's (a stand-in file with a different content at
the same path is left alone); a dry run removes nothing; placing writes the program and the job and nothing at the old
paths; both installers no longer place anything at /usr/libexec/auxkcload; and nvload.sh (the other job) never loads a
collection, so exactly one job loads the AuxKC.
Run on the mini: python3 mac/tools/test_auxkcload_job.py [repo root]"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2])
helper = root / "kit/driver/auxkcload-job.sh"
fails = 0


def check(name, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)[:300]))
    fails += not ok


def sh(body, d):
    pre = f'say() {{ echo "$*"; }}\nchown() {{ :; }}\n. "{helper}"\n'
    r = subprocess.run(["/bin/bash", "-c", pre + body], capture_output=True, text=True, cwd=d,
                       env=dict(os.environ, PATH="/usr/bin:/bin:/usr/sbin:/sbin"), timeout=60)
    return r.returncode, r.stdout + r.stderr


with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    # --- the job text
    rc, out = sh("aux_job_text", d)
    check("the job names the kit's own label and a program under /Library/NullMoth",
          rc == 0 and "<string>com.nullmoth.auxkcload</string>" in out
          and "<string>/Library/NullMoth/bringup/auxkcload</string>" in out, out)
    check("the job names nothing under /usr/libexec and no Apple label", "/usr/libexec" not in out and "com.apple" not in out, out)
    if os.path.exists("/usr/bin/plutil"):
        (d / "job.plist").write_text(out)
        check("the job is a valid property list", subprocess.run(["/usr/bin/plutil", "-lint", str(d / "job.plist")],
                                                                capture_output=True).returncode == 0)

    # --- retire: by content, never by name
    def make_tree(name, bin_text, job_text):
        s = d / name
        (s / "usr/libexec").mkdir(parents=True)
        (s / "System/Library/LaunchDaemons").mkdir(parents=True)
        (s / "usr/libexec/auxkcload").write_text(bin_text)
        (s / "System/Library/LaunchDaemons/com.apple.kernelmanagement.auxkcload.plist").write_text(job_text)
        return s

    def md5(p):
        return subprocess.run(["/sbin/md5", "-q", str(p)], capture_output=True, text=True).stdout.strip()

    ours = make_tree("ours", "kit loader build\n", "kit job file\n")
    apple = make_tree("apple", "a different program\n", "a different job\n")
    set_md5 = (f'AUX_OLD_BIN_MD5={md5(ours / "usr/libexec/auxkcload")}\n'
               f'AUX_OLD_JOB_MD5={md5(ours / "System/Library/LaunchDaemons/com.apple.kernelmanagement.auxkcload.plist")}\n')
    old = "usr/libexec/auxkcload", "System/Library/LaunchDaemons/com.apple.kernelmanagement.auxkcload.plist"

    rc, out = sh(set_md5 + f'aux_retire_old "{ours}" 0', d)
    check("a dry run removes nothing and says what it would remove",
          all((ours / p).exists() for p in old) and out.count("would remove") == 2, out)
    rc, out = sh(set_md5 + f'aux_retire_old "{ours}" 1', d)
    check("an apply removes the kit's earlier loader and job", not any((ours / p).exists() for p in old), out)
    rc, out = sh(set_md5 + f'aux_retire_old "{apple}" 1', d)
    check("files of the same names with other content are left alone and said so",
          all((apple / p).exists() for p in old) and out.count("left alone") == 2, out)
    check("the checksums the installers carry are 32 hex digits",
          all(re.search(rf"^{k}=[0-9a-f]{{32}}\b", helper.read_text(), re.M) for k in ("AUX_OLD_BIN_MD5", "AUX_OLD_JOB_MD5")))

    # --- place: the new paths, nothing at the old ones
    sysr, datar = d / "sysvol", d / "datavol"
    sysr.mkdir(); datar.mkdir()
    # a real program signed the way the kit's loader is: ad-hoc, with the kext-collection-management entitlement
    (d / "l.c").write_text("int main(void) { return 0; }\n")
    (d / "ent.plist").write_text('<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>'
                                 '<key>com.apple.private.security.kext-collection-management</key><true/></dict></plist>\n')
    subprocess.run(["/usr/bin/clang", "-o", str(d / "payload-loader"), str(d / "l.c")], check=True)
    subprocess.run(["/bin/cp", str(d / "payload-loader"), str(d / "bare-loader")], check=True)
    subprocess.run(["/usr/bin/codesign", "-f", "-s", "-", "-i", "com.apple.kernelmanagement.auxkcload",
                    "--entitlements", str(d / "ent.plist"), str(d / "payload-loader")], check=True, capture_output=True)
    subprocess.run(["/usr/bin/codesign", "-f", "-s", "-", str(d / "bare-loader")], check=True, capture_output=True)
    rc, out = sh(f'aux_place "{sysr}" "{datar}" "{d / "payload-loader"}"; echo rc=$?', d)
    pb, pj = datar / "Library/NullMoth/bringup/auxkcload", sysr / "System/Library/LaunchDaemons/com.nullmoth.auxkcload.plist"
    check("placing writes the program (executable) and the job under the kit's names",
          "rc=0" in out and pb.is_file() and os.access(pb, os.X_OK) and pj.is_file()
          and "com.nullmoth.auxkcload" in pj.read_text(), out)
    check("placing writes nothing at the Apple-owned paths", not any((sysr / p).exists() for p in old))
    sig = subprocess.run(["/usr/bin/codesign", "-dv", "--entitlements", "-", str(pb)], capture_output=True, text=True)
    check("the placed loader is signed under the kit's name and KEEPS the kext-collection-management entitlement",
          "Identifier=com.nullmoth.auxkcload" in sig.stderr and "kext-collection-management" in sig.stdout + sig.stderr,
          sig.stderr[-300:] + sig.stdout[-300:])
    pb.unlink()
    rc, out = sh(f'aux_place "{sysr}" "{datar}" "{d / "bare-loader"}"; echo rc=$?', d)
    check("a loader without the entitlement is refused with the reason and nothing is placed",
          "rc=1" in out and not pb.exists() and not pb.with_name("auxkcload.ggnew").exists(), out)
    rc, out = sh(f'aux_place "{sysr}" "{datar}" "{d / "missing"}"; echo rc=$?', d)
    check("a missing program is a refusal with a reason", "rc=1" in out, out)

# --- the installers
drv = (root / "kit/driver/install-driver.sh").read_text()
igpu = (root / "kit/driver_test/install-igpu.sh").read_text()
check("install-driver.sh always places the loader in step 2b (a MANIFEST that lists it no longer skips the job)",
      "places it itself" not in drv and 'aux_place "$SYS" "$DATA" "$AUXSRC"' in drv)
check("install-driver.sh leaves the Apple-owned paths and the loader's own paths out of its file loop",
      'case "$path" in "$AUX_OLD_BIN_PATH"|"$AUX_OLD_JOB_PATH"|"$AUX_BIN_PATH"|"$AUX_JOB_PATH") return 0;; esac' in drv and "aux_place" in drv and "aux_retire_old" in drv)
check("install-igpu.sh no longer places anything at /usr/libexec/auxkcload or the Apple label",
      not re.search(r'put\s+"[^"]*"\s+"\$SYS/(usr/libexec|System/Library/LaunchDaemons/com\.apple)', igpu) and "aux_retire_old" in igpu)
planted = 'put "$LOADER" "$SYS/usr/libexec/auxkcload" 755'
check("control: the scan finds a planted placement at the old path",
      re.search(r'put\s+"[^"]*"\s+"\$SYS/(usr/libexec|System/Library/LaunchDaemons/com\.apple)', planted) is not None)

# --- exactly one job loads the collection
nv = (root / "kit/system/bringup/nvload.sh").read_text()
check("nvload.sh (the bringup job) never loads a collection: it only brings up the display",
      not re.search(r"kmutil\s+(load|create|libraries)|kextload|loadfilesetkc|LoadFromKC", nv))
check("control: that scan finds a planted loader call", re.search(r"kmutil\s+(load|create|libraries)", "kmutil load -p x") is not None)
sys.exit(1 if fails else 0)
