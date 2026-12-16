#!/usr/bin/env python3
"""The accel device number (fork_npu.py's edit of drm_accel.c): MKDEV(ACCEL_MAJOR, index) shifted 261 into a signed
int, which overflows. The fork writes the same 32-bit number with an unsigned 64-bit shift. Compiled on the host with
UBSan: the old expression must trap (the control), the new one must not, and both must give the same device number."""
import pathlib, re, subprocess, sys, tempfile
root = pathlib.Path(__file__).resolve().parents[1]
fork = (root / 'xkpi/fork_npu.py').read_text()
m = re.search(r'"\\tkdev->devt = (\(dev_t\)[^"]*);\\n"\)', fork)
bad = 0
def arm(name, ok):
    global bad
    bad += not ok
    print(('ok   ' if ok else 'FAIL ') + name)
arm('fork_npu.py replaces MKDEV(ACCEL_MAJOR, index)', m is not None and '"\\tkdev->devt = MKDEV(ACCEL_MAJOR, index);\\n"' in fork)
if m:
    c = r'''
#include <stdint.h>
#include <stdio.h>
typedef int32_t dev_t_;
#define dev_t dev_t_
#define makedev(x, y) ((dev_t)(((x) << 24) | (y)))   /* the SDK's sys/types.h */
#define MKDEV(ma, mi) makedev(ma, mi)
int main(int argc, char **argv)
{
    volatile int major = 261, index = 3;      /* run time, so UBSan sees the shift */
    int ACCEL_MAJOR = major;
    (void)argv;
    if (argc > 1) { dev_t old = MKDEV(major, index); printf("old=%08x\n", (unsigned)old); return 0; }
    dev_t devt = NEW;
    printf("new=%08x\n", (unsigned)devt);
    return 0;
}
'''.replace('NEW', m.group(1))
    with tempfile.TemporaryDirectory() as t:
        src = pathlib.Path(t) / 'd.c'; src.write_text(c)
        r = subprocess.run(['cc', '-O0', '-fsanitize=shift', '-fno-sanitize-recover=all', '-o', f'{t}/d', str(src)], capture_output=True, text=True)
        arm('the harness compiles', r.returncode == 0)
        if r.returncode == 0:
            o = subprocess.run([f'{t}/d', 'old'], capture_output=True, text=True)
            arm('control: the old MKDEV traps under UBSan (left shift of 261 by 24)', o.returncode != 0 and 'shift' in o.stderr)
            n = subprocess.run([f'{t}/d'], capture_output=True, text=True)
            arm('the new expression runs clean under UBSan', n.returncode == 0 and not n.stderr)
            arm('it gives the 32-bit device number the old one wrapped to (0x05000003)', 'new=05000003' in n.stdout)
print('PASS' if not bad else f'FAILED {bad}')
sys.exit(1 if bad else 0)
