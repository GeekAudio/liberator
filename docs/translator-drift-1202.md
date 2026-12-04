# Translator drift: repo source/translator vs the shipped copy (12-02)

Compared `arm2x86.py`, `xlat.py`, `xlat2.py` and `ops/abigen/abi_gen.py` (repo `source/translator`) with the mini copy `candidate/` of the same names. Read-only. Tool: `~/Work/apple/b8/patches/translator-sync/classify.py`.

## Result: there is nothing to port from the copy, so the series is empty

The earlier line counts (arm2x86.py 2,526, xlat2.py 414, xlat.py 172, abi_gen.py 10) were comment and marker text. Compared as syntax trees (docstrings removed, comments gone by construction, marker glyphs and spacing in strings ignored):

| file | real hunks | after ignoring date prefixes and the middle dot in strings | direction |
|---|---|---|---|
| arm2x86.py | 21 | 2 | repo ahead; the rest are selftest labels and IR text with a date or a dot added in the copy |
| xlat.py | 1 | 0 | text inside the generated C only |
| xlat2.py | 4 | 2 | repo ahead |
| abi_gen.py | 0 | 0 | identical code |

The 4 remaining hunks, and which side is newer:

1. xlat2.py@745, the host-route dict: the repo has `_SIPersistentIDStoreCheckAccessAndScopesForOIDs -> __arm2x86_abi_spi_...`; the copy lacks it (the copy binds that symbol through `abi_siaccess.c` instead, outside the tree I was given). Repo ahead, nothing to take.
2. xlat2.py@1111, one `llc` call: the repo passes `-mattr=+aes,+pclmul`; the copy omits it. The copy fails its own R17 rule ("every llc call site passes -mattr=+aes"). Repo ahead.
3. arm2x86.py@9718, the R17 selftest: the repo scans every `.py`/`.sh` next to it and has a negative control; the copy checks three named shell files. Repo ahead.
4. arm2x86.py@9434: label text only ("10-21 " prefix); the date-stripping step in the tool misses it, so it counts as real there but it is not.

## Checks run (laptop load 8.5 at start, under the 12 guard)

- Syntax (ast parse) of all four files on both sides: ok.
- `arm2x86.py --selftest` on the repo tree: PASS, 0 failed.
- `arm2x86.py --selftest` on the copy: 1 failed, the R17 arm, which reads `mko.sh`, `run_r4.sh` and `run_r5.sh` beside it; they are not in the copy I was given (MISSING), so this is the copy being incomplete, not a regression. It would run clean on the mini where those files sit beside the script.
- `abi_scan --selftest`: no `abi_scan` exists in the repo or the copy, so not run. `py_compile` could not write to its cache path from my harness (I used `ast.parse`); the command for the mini is `python3 -m py_compile source/translator/arm2x86.py source/translator/xlat.py source/translator/xlat2.py source/translator/ops/abigen/abi_gen.py`.

Consequence for the earlier "kit cannot be rebuilt from the repo" line in `engine-drift-1202.md`: the translator side does not block it; the engine sources (interp, patches 01 to 09) were the gap. The copy's `abi_siaccess.c` route is still not settled (see that doc).
