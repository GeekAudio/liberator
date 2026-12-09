"""Reports read from macOS 27's volume replace that macOS's account names (short and full, read from its own directory
store) with "user". The app's redaction cannot read that store, so a full name on the macOS 27 volume left in its
kernel log, errors and crash reports before. Runs setup's real gg_m27_names and gg_private."""
import pathlib, plistlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
setup = (ROOT / "Resources/nullmoth-setup.sh").read_text()
fails = []
def arm(name, ok, detail=""):
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else "  " + str(detail)[:300]))
    if not ok:
        fails.append(name)
def func(n):
    i = setup.index(f"\n{n}() {{") + 1; j = setup.index("\n}\n", i); return setup[i:j + 3]
with tempfile.TemporaryDirectory() as td:
    users = pathlib.Path(td, "vol/private/var/db/dslocal/nodes/Default/users"); users.mkdir(parents=True)
    plistlib.dump({"name": ["jqexample"], "realname": ["Jane Quincy Example"]}, open(users / "jqexample.plist", "wb"))
    plistlib.dump({"name": ["_mbsetupuser"], "realname": ["Setup User"]}, open(users / "_mbsetupuser.plist", "wb"))
    plistlib.dump({"name": ["tim"], "realname": ["Tim"]}, open(users / "tim.plist", "wb"))
    h = func("gg_m27_names") + func("gg_private") + 'GG_NAMES_LIST=$(gg_m27_names "$1"); export GG_NAMES_LIST; printf "%s" "$GG_NAMES_LIST" | tr "\\n" "|"; echo; gg_private'
    home = "/" + "Users" + "/jqexample"   # built at run time: no home path is written in this file
    text = (f"kernel: (Sandbox) Jane Quincy Example's file {home}/Documents/x denied\n"
            "kernel: user jqexample logged in; Setup User ran; NVRM: GPU 10de:2d05 ok\n"
            "kernel: tim logged in; IOKit timeout waiting, maximum 30 s; tim.\n"
            "kernel: Jane signed in; QUINCY mounted; Examples stay\n")
    r = subprocess.run(["/bin/bash", "-c", h, "h", str(pathlib.Path(td, "vol")), str(pathlib.Path(td, "names"))], input=text, capture_output=True, text=True)
    names, out = (r.stdout.split("\n", 1) + [""])[:2]
    arm("the 27 account's short and full name are read from its own directory store", "jqexample" in names and "Jane Quincy Example" in names, names + r.stderr)
    arm("system accounts (underscore names) are not treated as personal", "_mbsetupuser" not in names and "Setup User" not in names, names)
    arm("the full name and short name are replaced in what leaves the Mac", "Jane Quincy Example" not in out and "jqexample" not in out and out.count("user") >= 2, out)
    arm("a name is replaced only as a whole word: 'tim' leaves 'timeout' alone", "timeout" in out and "usereout" not in out and "user logged in" in out and "user." in out, out)
    arm("each part of the full name is read and removed alone, in any letter case", all(p in names for p in ("Jane", "Quincy", "Example"))
        and "Jane" not in out and "QUINCY" not in out and "user signed in" in out and "user mounted" in out and "Examples stay" in out, names + out)
    arm("the names never touch a file: no temp file is made", "mktemp" not in func("gg_private") + func("gg_m27_names"), "")
    arm("control: hardware identifiers and other words stay", "10de:2d05" in out and "Setup User ran" in out and "NVRM" in out, out)
print("all passed" if not fails else f"{len(fails)} failed")
sys.exit(1 if fails else 0)
