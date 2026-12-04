# full.py <amd-full.bin> <outdir>: split a whole-picture capture into PNG files, and report frame-to-frame change
import sys, struct, os
from PIL import Image, ImageChops
b = open(sys.argv[1], "rb").read(); out = sys.argv[2]; os.makedirs(out, exist_ok=True)
i = 0; fr = []
while i + 52 <= len(b) and b[i:i+4] == b"AMDF":
    sec, ms, tgt, w, h, fmt = struct.unpack_from("<6Q", b, i + 4); n = w * h * 4
    if i + 52 + n > len(b): break
    fr.append((sec + ms / 1000.0, tgt, w, h, fmt, i + 52)); i += 52 + n
# the displayed picture of a run on one target is the run's last record
disp = [f for k, f in enumerate(fr) if k == len(fr) - 1 or fr[k + 1][1] != f[1]]
print("records", len(fr), "displayed", len(disp), "formats", sorted(set(f[4] for f in fr)))
prev = None
for k, (t, tgt, w, h, fmt, off) in enumerate(disp):
    mode = "BGRX" if fmt in (80, 81) else "RGBX"
    im = Image.frombuffer("RGB", (w, h), b[off:off + w * h * 4], "raw", mode, 0, 1) if fmt in (70, 71, 80, 81) else None
    if fmt in (90, 94):      # 10 bits per colour: 94 keeps blue in the low bits, 90 keeps red there
        import numpy as np
        v = np.frombuffer(b, dtype="<u4", count=w * h, offset=off).reshape(h, w)
        lo, mid, hi = [((v >> s_) & 1023) >> 2 for s_ in (0, 10, 20)]
        im = Image.fromarray(np.dstack((hi, mid, lo) if fmt == 94 else (lo, mid, hi)).astype("uint8"), "RGB")
    if im is None: continue
    im.save(f"{out}/f{k:04d}.png")
    if prev is not None:
        bb = ImageChops.difference(im, prev).getbbox()
        print(f"f{k:04d} t+{t - disp[0][0]:.2f} target {tgt & 0xfffff:05x} changed {bb}")
    prev = im
