#!/usr/bin/env python3
"""test_nmx_pin_policy.py: override/src/nmx_pin_policy.h compiled on the host and driven both ways.

16 GiB of RAM: one ordinary process pins 1 GiB maps until refused and must stop at 8 GiB (half); a second process then
stops where all ordinary processes reach 12 GiB (three quarters); root and the window server are never refused; a
freed mapping makes room again; a single map larger than the cap and an overflowing add are refused; with 1.5 GiB of RAM
a process may still pin 1 GiB (the floor), with 1 GiB the all-process cap (768 MiB) refuses it. A mutant without the per-process test must fail the first arm."""
import pathlib, subprocess, tempfile
HDR = (pathlib.Path(__file__).parent / 'override/src/nmx_pin_policy.h').read_text()
TEST = r'''
#include <stdio.h>
#include <assert.h>
#define GIB ((uint64_t)1 << 30)
int main(void) {
    const uint64_t ram = 16 * GIB;
    uint64_t a = 0, total = 0;
    while (nmx_pin_admit(a, total, GIB, ram, 0)) { a += GIB; total += GIB; }
    printf("process-a %llu\n", (unsigned long long)(a / GIB));
    uint64_t b = 0;
    while (nmx_pin_admit(b, total, GIB, ram, 0)) { b += GIB; total += GIB; }
    printf("process-b %llu total %llu\n", (unsigned long long)(b / GIB), (unsigned long long)(total / GIB));
    printf("unlimited %d\n", nmx_pin_admit(a, total, GIB, ram, 1));
    a -= GIB; total -= GIB;
    printf("after-free %d\n", nmx_pin_admit(a, total, GIB, ram, 0));
    printf("huge %d overflow %d\n", nmx_pin_admit(0, 0, 9 * GIB, ram, 0), nmx_pin_admit(~(uint64_t)0 - 5, 0, 100, ram, 0));
    printf("floor %d\n", nmx_pin_admit(0, 0, GIB, 3 * GIB / 2, 0));
    printf("small-ram-total %d\n", nmx_pin_admit(0, 0, GIB, GIB, 0));
    return 0;
}
'''
WANT = ['process-a 8\n', 'process-b 4 total 12\n', 'unlimited 1\n', 'after-free 1\n', 'huge 0 overflow 0\n', 'floor 1\n',
        'small-ram-total 0\n']


def run(hdr):
    d = pathlib.Path(tempfile.mkdtemp(prefix='nmxpin.'))
    (d / 't.c').write_text(hdr + TEST)
    r = subprocess.run(['clang', '-Wall', '-Werror', '-o', str(d / 't'), str(d / 't.c')], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return subprocess.run([str(d / 't')], capture_output=True, text=True, check=True).stdout


out = run(HDR)
for w in WANT:
    assert w in out, (w, out)
print('PASS: an ordinary process stops at half of RAM, all of them at three quarters; root and the window server never')
anchor = '    if (add > cp || held > cp - add)\n        return 0;\n'
assert HDR.count(anchor) == 1
mut = run(HDR.replace(anchor, '    (void)cp;\n'))
assert 'process-a 8\n' not in mut, mut
print('PASS: the mutant without the per-process cap is caught (' + mut.splitlines()[0] + ')')
