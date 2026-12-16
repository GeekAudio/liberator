#!/usr/bin/env python3
"""Summarise the Tile4 measurement (docs/TILE4-MEASUREMENT.md): per content, mean package power, kernel_task CPU and the copy cost
for A (linear) and B (tiled), with the spread over the runs.
  usage: tile4_measure.py <dir with run-*.txt, cpu-*.txt and copy-B-*.txt files>   (--selftest to run the parsers on samples)"""
import pathlib, re, statistics, sys


def package_watts(text):
    """mean of 'Combined Power (CPU + GPU + ANE)' / 'Package Power' / 'CPU Power' lines, in W (mW lines are converted)"""
    vals = []
    for m in re.finditer(r"(?:Package Power|Combined Power[^:]*|CPU Power)\s*:\s*([\d.]+)\s*(mW|W)", text):
        v = float(m.group(1))
        vals.append(v / 1000.0 if m.group(2) == "mW" else v)
    return statistics.mean(vals) if vals else None


def kernel_cpu(text):
    vals = [float(m.group(1)) for m in re.finditer(r"kernel_task\s+([\d.]+)", text)]
    return statistics.mean(vals) if vals else None


def copy_cost(text, seconds=120.0):
    """cumulative nullmoth-tile-copy-ns twice (start, end) -> CPU ms per second; bands per sync"""
    ns = [int(x) for x in re.findall(r'"nullmoth-tile-copy-ns"\s*=\s*(\d+)', text)]
    syncs = [int(x) for x in re.findall(r'"nullmoth-tile-syncs"\s*=\s*(\d+)', text)]
    bands = [int(x) for x in re.findall(r'"nullmoth-tile-bands"\s*=\s*(\d+)', text)]
    if len(ns) < 2 or len(syncs) < 2 or len(bands) < 2 or syncs[-1] == syncs[0]:
        return None
    return ((ns[-1] - ns[0]) / 1e6 / seconds, (bands[-1] - bands[0]) / (syncs[-1] - syncs[0]))


def selftest():
    p = package_watts("Package Power: 4500 mW\nPackage Power: 5.5 W\n")
    assert abs(p - 5.0) < 1e-9, p
    assert kernel_cpu("1 kernel_task 12.5\n2 kernel_task 7.5\n") == 10.0
    c = copy_cost('"nullmoth-tile-copy-ns" = 1000000\n"nullmoth-tile-syncs" = 10\n"nullmoth-tile-bands" = 0\n'
                  '"nullmoth-tile-copy-ns" = 241000000\n"nullmoth-tile-syncs" = 7210\n"nullmoth-tile-bands" = 36000\n')
    assert c and abs(c[0] - 2.0) < 1e-6 and abs(c[1] - 5.0) < 1e-6, c
    assert copy_cost("nothing") is None
    print("ok")


def main(d):
    d = pathlib.Path(d)
    groups = {}
    for f in sorted(d.glob("run-*.txt")):
        m = re.match(r"run-([AB])-(\w+)-(\d+)\.txt", f.name)
        if not m:
            continue
        ab, content, n = m.groups()
        cpu = d / f"cpu-{ab}-{content}-{n}.txt"
        copy = d / f"copy-{ab}-{content}-{n}.txt"
        groups.setdefault(content, {}).setdefault(ab, []).append((
            package_watts(f.read_text()), kernel_cpu(cpu.read_text()) if cpu.exists() else None,
            copy_cost(copy.read_text()) if copy.exists() else None))
    for content, ab in groups.items():
        print(f"== {content}")
        for k in "AB":
            runs = ab.get(k, [])
            w = [r[0] for r in runs if r[0] is not None]
            c = [r[1] for r in runs if r[1] is not None]
            line = f"  {k}: {len(runs)} runs"
            if w:
                line += f"  package {statistics.mean(w):.2f} W (spread {max(w) - min(w):.2f})"
            if c:
                line += f"  kernel_task {statistics.mean(c):.1f} %"
            cc = [r[2] for r in runs if r[2]]
            if cc:
                line += f"  copy {statistics.mean(x[0] for x in cc):.2f} ms/s, {statistics.mean(x[1] for x in cc):.1f} bands/sync"
            print(line)
        a = [r[0] for r in ab.get("A", []) if r[0] is not None]
        b = [r[0] for r in ab.get("B", []) if r[0] is not None]
        if len(a) >= 2 and b:
            gain, noise = statistics.mean(a) - statistics.mean(b), 2 * (max(a) - min(a))
            print(f"  B saves {gain:.2f} W; twice A's spread is {noise:.2f} W -> {'measurably lower' if gain > noise else 'not measurably lower'}")


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        selftest()
    else:
        main(sys.argv[1])
