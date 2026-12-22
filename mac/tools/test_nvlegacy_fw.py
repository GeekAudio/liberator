"""RNV-N7: the setup fetches NVIDIA's signed firmware only for a Maxwell 2 / Pascal / Volta card, checks every file, and
leaves the card display-only when a file is missing or wrong. The two functions are cut out of nullmoth-setup.sh and run
with a stand-in ioreg (the card) and a stand-in curl that serves files from a local folder (no network)."""
import hashlib
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
SETUP = (ROOT / "Resources/nullmoth-setup.sh").read_text()
LIST = (ROOT / "Resources/nullmoth-nvidia-legacy-firmware.txt").read_text()
start = SETUP.index("# nvlegacy_chips:")
end = SETUP.index('  rm -f "$sel"\n}\n', start) + len('  rm -f "$sel"\n}\n')
FUNCS = SETUP[start:end]
failed = 0


def arm(name, cond, detail=""):
    global failed
    print(("ok   " if cond else "FAIL ") + name + (f" ({detail})" if detail else ""))
    failed += 0 if cond else 1


def ioreg_for(device_id):
    le = device_id[2:4] + device_id[0:2]
    return (f'+-o display@0  <class IOPCIDevice>\n  "vendor-id" = <de100000>\n  "device-id" = <{le}0000>\n'
            '  "class-code" = <00000300>\n')


def run(device_id, corrupt=None):
    d = pathlib.Path(tempfile.mkdtemp())
    repo, ft = d / "repo", d / "ft"
    ft.mkdir()
    sums = {}
    for line in LIST.splitlines():
        if line.startswith("#") or not line.strip():
            continue
        sha, path = line.split(" ", 1)
        body = b"firmware " + path.encode()
        sums[path] = sha
        f = repo / path
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(body)
    # the stand-in list carries the stand-in files' real sums, so only the corrupted file can fail
    lst = d / "list.txt"
    head = "\n".join(LIST.splitlines()[:2])
    rows = [f"{hashlib.sha256((repo / p).read_bytes()).hexdigest()} {p}" for p in sums]
    lst.write_text(head + "\n" + "\n".join(rows) + "\n")
    if corrupt:
        (repo / corrupt).write_bytes(b"not the pinned file")
    (d / "ioreg.txt").write_text(ioreg_for(device_id))
    log = d / "curl.log"
    prog = f'''set -u
ioreg() {{ cat "{d}/ioreg.txt"; }}
curl() {{ local out="" url=""; while [ $# -gt 0 ]; do case "$1" in -o) out=$2; shift;; https://*) url=$1;; esac; shift; done
  echo "$url" >> "{log}"; p=${{url#*/raw/*/}}; [ -f "{repo}/$p" ] && cp "{repo}/$p" "$out"; }}
ok() {{ echo "OK $*"; }}
note() {{ echo "NOTE $*"; }}
{FUNCS}
nvlegacy_fw "{ft}" "{lst}"
'''
    r = subprocess.run(["bash", "-c", prog], capture_output=True, text=True, timeout=60)
    got = sorted(str(p.relative_to(ft)) for p in ft.rglob("*") if p.is_file())
    calls = log.read_text().splitlines() if log.exists() else []
    return r.stdout + r.stderr, got, calls


out, got, calls = run("1b80")   # GTX 1080, GP104
arm("a Pascal card fetches the Pascal folders and the licence, every file checked", "OK NVIDIA signed firmware for gp100" in out
    and got and all(p.startswith(("nvidia/gp1", "LICENSES/")) for p in got) and "LICENSES/LICENCE.nvidia" in got, out.strip()[:160])
arm("each fetch names the pinned commit", calls and all("/raw/c46910a4cbd8332ac45205424c5383dfbcb99ac5/" in u for u in calls), calls[:1])
out, got, calls = run("13c2")   # GTX 970, GM204
arm("a Maxwell 2 card fetches gm200, gm204 and gm206 only", "OK" in out and {p.split("/")[1] for p in got if p.startswith("nvidia/")} == {"gm200", "gm204", "gm206"}, out.strip()[:120])
out, got, calls = run("1381")   # GTX 750 Ti, GM107: needs no signed firmware
body = FUNCS[FUNCS.index("nvlegacy_fw() {"):]
body = body[:body.index("\n}\n")]
arm("NVIDIA firmware never comes from NullMoth's mirror (its licence allows hosting only for open source systems)",
    "mirror_fw" not in body and "nullmothsystems" not in body, body[:80])
arm("a Maxwell 1 card downloads nothing", calls == [] and got == [] and out.strip() == "", (out.strip(), calls[:1]))
out, got, calls = run("1e84")   # RTX 2070 Super, Turing: the NVIDIA driver's own firmware path, not this one
arm("a Turing card downloads nothing here", calls == [] and got == [], calls[:1])
bad = next(l.split(" ", 1)[1] for l in LIST.splitlines() if " nvidia/gp104/" in l)
out, got, calls = run("1b80", corrupt=bad)
arm("one wrong file leaves the card display-only and removes the fetched firmware", "stays display-only" in out
    and not any(p.startswith("nvidia/") for p in got), out.strip()[:160])
print(f"{failed} failed")
sys.exit(1 if failed else 0)
