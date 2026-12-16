# nouveausrc.py <linux tree> [CONFIG_NAME ...]: the sources Linux's drivers/gpu/drm/nouveau/Kbuild builds into nouveau.o for
# the CONFIG options named (without the CONFIG_ prefix), the way xesrc.py does for xe. Follows `include $(src)/.../Kbuild`,
# handles `<var>-y` / `<var>-$(CONFIG_X)` += / := object lists and ifdef / ifndef / ifeq / ifneq (CONFIG_X) blocks.
# Prints one absolute .c path per line, in Kbuild order, each once. Objects without a .c next to them are reported on stderr.
import pathlib, re, sys

tree = pathlib.Path(sys.argv[1]) / "drivers/gpu/drm/nouveau"
cfg = set(sys.argv[2:])
out, seen = [], set()


def logical_lines(text):
    buf = ""
    for raw in text.splitlines():
        line = raw.split("#", 1)[0]
        if line.rstrip().endswith("\\"):
            buf += line.rstrip()[:-1] + " "
            continue
        yield buf + line
        buf = ""


def walk(kbuild):
    stack = [True]
    for line in logical_lines(kbuild.read_text()):
        s = line.strip()
        m = re.match(r"ifeq\s*\(\$\(CONFIG_([A-Z0-9_]+)\),\s*y\)", s)
        if m:
            stack.append(stack[-1] and m.group(1) in cfg); continue
        m = re.match(r"ifneq\s*\(\$\(CONFIG_([A-Z0-9_]+)\),\s*y\)", s)
        if m:
            stack.append(stack[-1] and m.group(1) not in cfg); continue
        m = re.match(r"ifdef\s+CONFIG_([A-Z0-9_]+)", s)
        if m:
            stack.append(stack[-1] and m.group(1) in cfg); continue
        m = re.match(r"ifndef\s+CONFIG_([A-Z0-9_]+)", s)
        if m:
            stack.append(stack[-1] and m.group(1) not in cfg); continue
        if re.match(r"(ifeq|ifneq|ifdef|ifndef)\b", s):
            sys.exit(f"{kbuild}: conditional this script does not evaluate: {s}")
        if s.startswith("else"):
            prev = stack.pop(); stack.append(stack[-1] and not prev); continue
        if s.startswith("endif"):
            stack.pop(); continue
        if not all(stack):
            continue
        m = re.match(r"include\s+\$\(src\)/(\S+)", s)
        if m:
            walk(tree / m.group(1)); continue
        m = re.match(r"[A-Za-z0-9_]+-(y|\$\(CONFIG_([A-Z0-9_]+)\))\s*(?:\+=|:=|=)\s*(.*)", s)
        if not m or (m.group(1) != "y" and m.group(2) not in cfg):
            continue
        for w in m.group(3).split():
            if not w.endswith(".o"):
                continue
            c = tree / (w[:-2] + ".c")
            if not c.exists():
                print(f"no source for {w}", file=sys.stderr); continue
            if str(c) not in seen:
                seen.add(str(c)); out.append(str(c))


# dispnv04 TV-out and external-TMDS encoders: drm_i2c_encoder_* with sil164 / ch7006, pre-NV50 hardware only. The targets here
# (Kepler, Maxwell, Pascal) display through dispnv50, so these are dropped from the list. The rest of dispnv04 (disp.c, crtc.c, dac.c)
# still builds and calls their entry points; override/nouveau/nmx_nouveau_nv04_stub.c answers "no such encoder" for those.
# nouveau_ttm.c carries GPL-2.0 OR MIT: replaced by override/nouveau/nmx_nouveau_ttm.c (the build refuses GPL-marked files)
EXCLUDED = ("dispnv04/tvnv04.c", "dispnv04/tvnv17.c", "dispnv04/tvmodesnv17.c", "dispnv04/dfp.c", "nouveau_ttm.c")
walk(tree / "Kbuild")
out = [o for o in out if not o.endswith(EXCLUDED)]
print("\n".join(out))
