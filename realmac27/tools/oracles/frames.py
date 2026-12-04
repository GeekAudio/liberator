# fa.py <amd-frames.log>: per target size, how many frames, how many cells change between consecutive frames, and
# how many A,B,A flips (a cell that changes and returns one frame later) with where they are and the brightness.
import sys, collections
fr = collections.defaultdict(list)
for l in open(sys.argv[1], errors="replace"):
    p = l.split()
    if len(p) != 5 or len(p[4]) != 6144: continue
    fr[p[2]].append((float(p[0]), p[1], [p[4][i:i+6] for i in range(0, 6144, 6)]))
for size, f in fr.items():
    f.sort(key=lambda x: x[0]); n = len(f)
    if n < 3: print(size, "frames", n); continue
    dur = f[-1][0] - f[0][0]; tex = len(set(x[1] for x in f))
    flips = collections.Counter(); pairs = {}; changed = 0; flipframes = 0
    for i in range(1, n - 1):
        a, b, c = f[i-1][2], f[i][2], f[i+1][2]; k = 0
        for j in range(1024):
            if a[j] != b[j]: changed += 1
            if a[j] != b[j] and a[j] == c[j]: flips[j] += 1; pairs[j] = (int(a[j][4:], 16), int(b[j][4:], 16)); k += 1
        flipframes += k > 0
    print(f"{size}: {n} frames in {dur:.1f} s, {tex} targets, cell changes {changed}, frames with an A,B,A flip {flipframes}, cells that flip {len(flips)}")
    rows = collections.Counter(j // 32 for j in flips.elements()); cols = collections.Counter(j % 32 for j in flips.elements())
    print("  flips by row (0 top .. 31 bottom):", sorted(rows.items())); print("  flips by column:", sorted(cols.items()))
    for j, c in flips.most_common(8): print(f"  cell row {j//32} col {j%32}: {c} flips, brightness {pairs[j][0]} <-> {pairs[j][1]}")
