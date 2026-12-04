#!/usr/bin/env python3
"""closure-verdict.py <rounds> | --selftest

rounds = space-separated 'files:compiled' per round (round 0 first, the SOF sources). Prints CLOSED, OPEN or UNKNOWN and why.
CLOSED is only allowed when every file of every round compiled: a file that did not compile contributes no needs, so "nothing new is missing"
would be a statement about the files that happened to compile. A round that compiled nothing cannot say anything: UNKNOWN."""
import sys


def verdict(rounds, no_new_sources):
    for i, (n, ok) in enumerate(rounds):
        if n > 0 and ok == 0:
            return 'UNKNOWN', f'round {i} compiled 0 of {n} files: it cannot find any new need'
    failed = sum(n - ok for n, ok in rounds)
    if failed:
        return 'UNKNOWN', f'{failed} file(s) did not compile ({", ".join(f"round {i}: {n-ok}" for i, (n, ok) in enumerate(rounds) if n-ok)}); their needs are not counted'
    return ('CLOSED', 'every file compiled and no new source file defines a missing symbol') if no_new_sources else ('OPEN', 'every file compiled; more files are still needed')


def selftest():
    assert verdict([(96, 96)], True)[0] == 'CLOSED'
    assert verdict([(96, 96), (12, 0)], True)[0] == 'UNKNOWN', 'a round that compiled nothing is UNKNOWN, not CLOSED'
    assert verdict([(96, 82)], True)[0] == 'UNKNOWN', 'failed files in round 0 make it UNKNOWN'
    assert verdict([(96, 96), (12, 11)], True)[0] == 'UNKNOWN'
    assert verdict([(96, 96), (12, 12)], False)[0] == 'OPEN'
    print('PASS: CLOSED needs every file of every round to compile; zero compiled or any failure is UNKNOWN')
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    final = a[-1] == 'final'
    rounds = [tuple(int(x) for x in t.split(':')) for t in a[:-1] if ':' in t]
    v, why = verdict(rounds, final)
    print(f'{v}: {why}')
    sys.exit(0 if v in ('CLOSED', 'OPEN') else 1)
