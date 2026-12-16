#!/usr/bin/env python3
# Local AI on macOS 27, opt-in: asked by the app, passed by setup and the Golden Gate script as --local-ai, and staged by
# the kit's driver installer from the package that stage-ai.sh pins. The installer's Local AI functions and its step 3c
# are cut out of the script as they stand and run against made-up volumes; chown is stubbed (the test is not root).
import hashlib, os, pathlib, re, subprocess, sys, tempfile, zipfile
import sys as _sys, pathlib as _pl; _sys.path.insert(0, str(_pl.Path(__file__).resolve().parents[2] / "mac" / "tools")); from mac_source import read_swift  # noqa: E402,E401

root = pathlib.Path(__file__).resolve().parents[2]
drv = (root / "kit/driver/install-driver.sh").read_text()
aisrc = (root / "kit/driver/ai_install.sh").read_text()
gg = (root / "mac/Resources/nullmoth-golden-gate.sh").read_text()
setup = (root / "mac/Resources/nullmoth-setup.sh").read_text()
main = read_swift(root / "mac/Sources/main.swift")
run_swift = read_swift(root / "mac/Sources/App+Run.swift")
NAME = "Hackintosh-cuda-v3.3.0"
failed = 0

def arm(name, ok, detail=""):
    global failed
    print(("ok   " if ok else "FAIL ") + name + (f" ({detail})" if detail and not ok else ""))
    failed += 0 if ok else 1

def cut(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]

rline = next(l for l in drv.split("\n") if l.startswith("r() {"))
uline = next(l for l in drv.split("\n") if l.startswith("unquarantine() {"))   # the staging calls it on every file it places
a = drv.index("AIDEST=/Library/NullMoth/ai; AIMARK"); b = drv.index("ai_unstage() {", a); funcs = drv[a:drv.index("\n}\n", b) + 3]
step3c = cut(drv, 'echo "== 3c.', 'echo "== 4.')
PRE = 'set -u\nchown() { :; }\nMODE=$1; AI=$2; PKG=$3; DATA=$4; SYS=$5\nSTATE=$DATA/Library/NullMoth/golden-gate/driver; mkdir -p "$STATE"\n' \
      + rline + "\n" + uline + '\nsay() { echo "$*"; }\n' + funcs + "\n"

def package(d, pin=True, zipbytes=b"the bundled package\n", carry=True):
    pkg = pathlib.Path(d) / "pkg"; (pkg / "ai").mkdir(parents=True)
    if not carry:
        return pkg
    (pkg / "ai" / f"{NAME}.zip").write_bytes(zipbytes)
    sha = hashlib.sha256(b"the bundled package\n").hexdigest()
    (pkg / "ai_install.sh").write_text(aisrc.replace("@AI_ZIP_SHA256@", sha) if pin else aisrc)
    return pkg

def run(mode, ai, tail="", link=False, **kw):
    with tempfile.TemporaryDirectory() as d:
        pkg = package(d, **kw)
        data = pathlib.Path(d) / "data"; (data / "Library").mkdir(parents=True); sysv = pathlib.Path(d) / "sys"; sysv.mkdir()
        away = pathlib.Path(d) / "away"; away.mkdir(); (away / "theirs").write_text("theirs\n")
        if link:
            (data / "Library/NullMoth").mkdir(); (data / "Library/NullMoth/ai").symlink_to(away)
        out = subprocess.run(["/bin/bash", "-c", PRE + (tail or step3c), "x", mode, str(ai), str(pkg), str(data), str(sysv)],
                             capture_output=True, text=True)
        dest = data / "Library/NullMoth/ai"
        have = {} if link or not dest.is_dir() else {p.name: oct(p.stat().st_mode & 0o777) for p in dest.iterdir()}
        mark = (data / "Library/NullMoth/golden-gate/driver/local-ai")
        return out.returncode, out.stdout + out.stderr, have, mark.read_text() if mark.exists() else None, sorted(p.name for p in away.iterdir())

rc, out, have, mark, away = run("--apply", 1)
arm("asked for, a pinned package is staged in /Library/NullMoth/ai on the data volume it was given",
    rc == 0 and have == {f"{NAME}.zip": "0o644", "ai_install.sh": "0o755"}, str(have) + out)
arm("and the record names the package, and the user is told the step to run after the restart",
    mark == NAME + "\n" and "run as yourself: /Library/NullMoth/ai/ai_install.sh" in out, str(mark) + out)
rc, out, have, mark, away = run("dry", 1)
arm("a dry run says it would stage it and writes nothing", rc == 0 and have == {} and mark is None and "would stage Local AI" in out, out)
rc, out, have, mark, away = run("--apply", 0)
arm("not asked for: nothing is staged, and the line says how to ask", rc == 0 and have == {} and mark is None and "--local-ai stages it" in out, out)
rc, out, have, mark, away = run("--apply", 1, pin=False)
arm("an ai_install.sh with no SHA-256 pinned stages nothing, and the driver install goes on",
    rc == 0 and have == {} and "no SHA-256 pinned" in out and "goes on without Local AI" in out, out)
rc, out, have, mark, away = run("--apply", 1, zipbytes=b"another package\n")
arm("a zip that differs from the pin stages nothing", rc == 0 and have == {} and "differs from the SHA-256" in out, out)
rc, out, have, mark, away = run("--apply", 1, carry=False)
arm("a package without Local AI says so and goes on", rc == 0 and have == {} and "does not carry it" in out, out)
rc, out, have, mark, away = run("--apply", 1, link=True)
arm("an ai folder that is a link is not written through", rc == 0 and away == ["theirs"] and mark is None and "is a link" in out, str(away) + out)
rc, out, have, mark, away = run("--apply", 1, tail=step3c + "\nai_unstage\n")
arm("uninstall takes back exactly what was staged", rc == 0 and have == {} and "removed the staged Local AI" in out, str(have) + out)
rc, out, have, mark, away = run("--apply", 0, tail='mkdir -p "$DATA/Library/NullMoth/ai"; echo x > "$DATA/Library/NullMoth/ai/mine"\nai_unstage\n')
arm("control: with no record of a staging, uninstall leaves the folder alone", rc == 0 and have == {"mine": "0o644"}, str(have) + out)

arm("the installer takes --local-ai as an opt-in flag and runs step 3c before step 4",
    "    --local-ai) AI=1;;" in drv and 'MAN=""; AI=0' in drv and drv.index('echo "== 3c.') < drv.index('echo "== 4.'))
arm("uninstall unstages before the state folder (and the record in it) is removed",
    re.search(r'\n  ai_unstage\n  rm -rf "\$STATE"\n', drv) is not None)
arm("ai_install.sh is the NVIDIA driver's own step, unpinned, with no macOS version gate",
    "ZIP_SHA=@AI_ZIP_SHA256@\n" in aisrc and f"NAME={NAME}\n" in aisrc and "DEST=/Library/NullMoth/ai\n" in aisrc
    and not re.search(r"sw_vers|ProductVersion|productVersion", aisrc))

# stage-ai.sh, run on a small zip made here (the real package is about 45 MB).
def stage(zname, files):
    with tempfile.TemporaryDirectory() as d:
        z = pathlib.Path(d) / f"{zname}.zip"
        with zipfile.ZipFile(z, "w") as zf:
            for f in files:
                zf.writestr(f"{zname}/{f}", f"{f}\n")
        pkg = pathlib.Path(d) / "driver"; pkg.mkdir(); (pkg / "install-driver.sh").write_text("#\n")
        out = subprocess.run(["/bin/bash", str(root / "kit/driver/stage-ai.sh"), str(pkg), str(z)], capture_output=True, text=True)
        sha = hashlib.sha256(z.read_bytes()).hexdigest()
        inst = (pkg / "ai_install.sh").read_text() if (pkg / "ai_install.sh").exists() else ""
        return out.returncode, out.stdout + out.stderr, sha, inst, (pkg / "ai" / f"{zname}.zip").exists()
rc, out, sha, inst, placed = stage(NAME, ["LICENSE", "install.sh"])
arm("stage-ai.sh pins the zip's SHA-256 and changes nothing else in ai_install.sh",
    rc == 0 and placed and inst == aisrc.replace("@AI_ZIP_SHA256@", sha), out)
rc, out, sha, inst, placed = stage(NAME, ["install.sh"])
arm("stage-ai.sh refuses a zip without its LICENSE", rc != 0 and not placed and "no LICENSE" in out, out)
rc, out, sha, inst, placed = stage("Hackintosh-cuda-v9.9.9", ["LICENSE"])
arm("stage-ai.sh refuses a package ai_install.sh does not name", rc != 0 and not placed and "expects" in out, out)

# Golden Gate: --local-ai yes reaches the driver installer, and only the NVIDIA driver package's.
fa = gg.index("ai_args() {"); aifn = gg[fa:gg.index("\n}\n", fa) + 3]
def ai_args(answer, dkey):
    s = 'note() { echo "NOTE $*"; }\n' + aifn + f'LOCALAI="{answer}"; dkey={dkey}; ai_args; echo "ARGS ${{AIARGS[@]+${{AIARGS[@]}}}}"\n'
    o = subprocess.run(["/bin/bash", "-c", "set -u\n" + s], capture_output=True, text=True)
    return o.stdout
arm("yes on the NVIDIA driver package passes --local-ai", "ARGS --local-ai" in ai_args("yes", "driver"))
arm("yes on another graphics package passes nothing and says why", "ARGS \n" in ai_args("yes", "driver_test") + "\n"
    and "left out" in ai_args("yes", "driver_test"))
arm("control: only the exact word yes asks", ai_args("YES", "driver").strip() == "ARGS" and ai_args("no", "driver").strip() == "ARGS")
arm("the script takes --local-ai and every driver run (finish and local, dry and real) carries it",
    "  --local-ai) LOCALAI=${2:-}; shift;;" in gg and gg.count('${AIARGS[@]+"${AIARGS[@]}"}') == 4
    and gg.count("\n  packages_or_stop; ai_args\n") == 2
    # a PC whose drivers do not link picks its package again for the test drivers: the choice is made again with it
    and gg.count("LINKFALLBACK=1; packages_or_stop; ai_args\n") == 1 and gg.count("packages_or_stop; ai_args\n") == 3)
arm("setup passes the answer on the finish step and on a macOS 27 install",
    "--local-ai) GGAI=1;;" in setup and '--local-ai $([ -n "${GGAI:-}" ] && echo yes || echo no)' in setup
    and setup.count("${GGAI:+--local-ai yes}") == 2)
ask = run_swift.find("func askLocalAI() -> Bool {")
body = run_swift[ask:ask + 1800]
arm("the app asks only on a machine with a card the macOS 27 driver runs (Golden Gate's id list), and a yes is the first button",
    ask > 0 and 'guard let ids = table["ids"] as? [String: Any],' in body
    and 'pciIds().contains(where: { $0.vendor == 0x10de && ids[String(format: "%04X", $0.device)] != nil }) else { return false }' in body
    and "guard pciIds().contains(where: { $0.vendor == 0x10de }) else" not in body
    and 'a.addButton(withTitle: "Set up Local AI"); a.addButton(withTitle: "Not now")' in body
    and "return a.runModal() == .alertFirstButtonReturn" in body)
arm("the app asks before the one-button run and for an install on macOS 27, and passes --local-ai only on a yes",
    'if askLocalAI() { extra.append("--local-ai") }' in main
    and 'let localAI = kitInstall && mode == "install" && askLocalAI()' in run_swift
    and 'args = OSGate.kitArguments(mode: mode, kit: kit) + (localAI ? ["--local-ai"] : [])' in run_swift)
print(f"{failed} failed"); sys.exit(1 if failed else 0)
