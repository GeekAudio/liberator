# flips.py <capture>: displayed frames per format; frames where an area differs from both neighbours while the neighbours agree there
import sys, struct, numpy as np
from PIL import Image
b = open(sys.argv[1], "rb").read(); i = 0; fr = []
while i + 52 <= len(b) and b[i:i+4] == b"AMDF":
    sec, ms, tgt, w, h, fmt = struct.unpack_from("<6Q", b, i + 4)
    if i + 52 + w * h * 4 > len(b): break
    fr.append((sec + ms / 1000.0, tgt, w, h, fmt, i + 52)); i += 52 + w * h * 4
def px(f): return np.frombuffer(b, dtype="<u4", count=f[2] * f[3], offset=f[5]).reshape(f[3], f[2])
def rgb(f):
    v = px(f)
    return (np.dstack([((v >> s) & 1023) >> 2 for s in (20, 10, 0)]) if f[4] == 94 else np.dstack([(v >> s) & 255 for s in (16, 8, 0)])).astype("uint8")
for fmt in sorted(set(f[4] for f in fr)):
    g = [f for f in fr if f[4] == fmt]
    d = [f for k, f in enumerate(g) if k == len(g) - 1 or g[k + 1][1] != f[1]]
    print(f"format {fmt}: records {len(g)}, displayed {len(d)}, targets {len(set(f[1] for f in d))}, span {d[-1][0] - d[0][0]:.1f} s")
    n = 0
    for k in range(1, len(d) - 1):
        a, c, e = px(d[k - 1]), px(d[k]), px(d[k + 1])
        m = (a != c) & (a == e)
        cnt = int(m.sum())
        if cnt > 40:
            ys, xs = np.where(m); n += 1
            if n <= 8: print(f"  flip at frame {k} t+{d[k][0] - d[0][0]:.2f}: {cnt} px, box x {xs.min()*2}-{xs.max()*2} y {ys.min()*2}-{ys.max()*2}, also changing elsewhere {int(((a != c) & (a != e)).sum())} px")
            if n <= 3:
                x0, x1, y0, y1 = max(xs.min() - 20, 0), min(xs.max() + 20, c.shape[1]), max(ys.min() - 20, 0), min(ys.max() + 20, c.shape[0])
                tri = np.hstack([rgb(d[j])[y0:y1, x0:x1] for j in (k - 1, k, k + 1)]); Image.fromarray(tri).save(f"flip-{fmt}-{n}.png")
    print(f"  frames with a one-frame flip: {n} of {len(d) - 2}")
