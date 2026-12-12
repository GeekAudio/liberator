#!/usr/bin/env python3
"""retwidth2.py - return-width classifier, CFG version of retwidth.py (retwidth.py is untouched).

input : fdump lines "sym EXEC addr hex" (first <=384 bytes of each function). Several files may be given; every
        function from every file is classified and also serves as a call target for passthrough resolution.
output: "sym VERDICT detail" per function, in input order.
Verdicts: N8 / N16 / FULL / AH / UNK  (same meaning as retwidth.py) and THUNK (added in the Liberator tree: the
function is only `jmp qword ptr [...]`, so its width is its target's and cannot be read from bytes).

Method: split the window into basic blocks. Every exit (ret, or a direct tail jmp out of the window) is classified
by walking back to the LAST write of the rax family, following predecessor blocks (bounded depth) when the exit
block does not define it. Per-path atoms:
  N8/N16  last writer is al/ax (setcc al, mov al,.., and/or/xor al ..) and no zeroing full write precedes it
  C       bool-compatible constant: xor eax,eax / mov eax,0|1, or a zeroing full write followed by a byte write
  FULL    last writer is a 32/64-bit write
  CALL    value comes straight from a call / tail jmp: resolved through the callee's verdict (fixpoint)
  UNK     anything not seen (indirect jmp, GOT call, depth bound, incomplete window)
Function is N8 only when EVERY path is N8 or C (or a call resolved to an N8/C callee) and at least one is N8.
"""
import os, re, shutil, subprocess, sys, tempfile

R8, R16, R32, R64 = {'al'}, {'ax'}, {'eax'}, {'rax'}
NOWRITE = {'cmp', 'test', 'push', 'bt', 'nop', 'ucomisd', 'ucomiss', 'comisd', 'comiss', 'ptest', 'vptest',
           'prefetcht0', 'prefetcht1', 'prefetcht2', 'prefetchnta', 'prefetchw', 'endbr64', 'lfence', 'mfence', 'sfence'}
# write rax implicitly: path becomes UNK rather than guessed
IMPLICIT = {'mul', 'div', 'idiv', 'cmpxchg', 'cmpxchg8b', 'cmpxchg16b', 'cpuid', 'rdtsc', 'rdtscp', 'lodsb', 'lodsw',
            'lodsd', 'lodsq', 'syscall', 'xlat', 'xlatb', 'in', 'rdmsr', 'xgetbv', 'cbw', 'cqo_', 'sahf', 'lahf',
            'xadd', 'rdrand', 'rdseed', 'scasb', 'scasw', 'scasd', 'scasq'}
PREFIX = {'lock', 'rep', 'repe', 'repne', 'notrack', 'bnd', 'xacquire', 'xrelease'}
MAXDEPTH = 16
EXTERN = {}     # callee address (a stub in another image, named by stubmap.py) -> 'N8'/'N16'/'FULL'/'ENTRY' from the callee's declared type
WHOLE = False   # True when every fdump line holds a WHOLE function body (dyldinfo_to_fdump.py without --cap)


def load(paths):
    funcs = []
    for p in paths:
        for line in open(p, errors='replace'):
            f = line.split()
            if len(f) == 4 and f[1] == 'EXEC' and re.fullmatch(r'[0-9a-f]+', f[3]):
                funcs.append((f[0], int(f[2], 16), bytes.fromhex(f[3])))
    return funcs


def _tool(name, bindir=None):
    key = name.upper().replace('-', '_')
    if override := os.environ.get(key):
        if path := shutil.which(override):
            return path
        raise FileNotFoundError(f'{key} is not executable: {override}')
    # Prefer tools from the same installation. On macOS /usr/bin/clang can be an xcrun shim.
    if bindir and (path := shutil.which(name, path=bindir)):
        return path
    if path := shutil.which(name):
        return path
    if sys.platform == 'darwin':
        return shutil.which(name, path='/opt/homebrew/opt/llvm/bin:/usr/local/opt/llvm/bin:'
                                       '/Library/Developer/CommandLineTools/usr/bin')
    return None


def _commands():
    objdump = _tool('llvm-objdump')
    if not objdump and sys.platform == 'darwin' and shutil.which('xcrun'):
        result = subprocess.run(['xcrun', '--find', 'llvm-objdump'], capture_output=True, text=True)
        if result.returncode == 0:
            objdump = result.stdout.strip()
    if not objdump:
        raise FileNotFoundError('retwidth needs llvm-objdump on PATH or LLVM_OBJDUMP set to its executable')
    bindir = os.path.dirname(objdump)
    if mc := _tool('llvm-mc', bindir):
        return [mc, '-triple=x86_64-apple-macos', '-filetype=obj'], objdump
    # Xcode and Swift toolchains can ship the LLVM assembler only as part of Clang.
    if clang := _tool('clang', bindir):
        return [clang, '-target', 'x86_64-apple-macos', '-integrated-as', '-x', 'assembler', '-c'], objdump
    raise FileNotFoundError('retwidth needs llvm-mc or clang on PATH (or set LLVM_MC or CLANG)')


def disasm(funcs):
    assembler, objdump = _commands()
    s = ['.text']
    for i, (_n, _a, b) in enumerate(funcs):
        s.append(f'.p2align 4\n_F{i}:')
        s.append('.byte ' + ','.join(str(x) for x in b))
    with tempfile.TemporaryDirectory() as d:
        obj = os.path.join(d, 'a.o')
        subprocess.run([*assembler, '-', '-o', obj], input='\n'.join(s) + '\n', text=True, check=True)
        out = subprocess.run([objdump, '-d', '--no-show-raw-insn', '--x86-asm-syntax=intel', obj],
                             capture_output=True, text=True, check=True).stdout
    per, cur = {}, None
    for line in out.splitlines():
        m = re.match(r'^[0-9a-f]+ <_F(\d+)>:', line)
        if m:
            cur = int(m.group(1)); per[cur] = []; continue
        m = re.match(r'^\s*([0-9a-f]+):\s+(.*)$', line)
        if m and cur is not None:
            txt = m.group(2).split('#')[0].split('<')[0].strip()
            parts = txt.split(None, 1)
            if not parts:
                continue
            mn, ops = parts[0], (parts[1].strip() if len(parts) > 1 else '')
            while mn in PREFIX and ops:          # "lock cmpxchg ..", "repne push" : the real mnemonic is next
                p2 = ops.split(None, 1)
                mn, ops = p2[0], (p2[1].strip() if len(p2) > 1 else '')
            per[cur].append((int(m.group(1), 16), mn, ops))
    return per


def dest(mn, ops):
    if mn in NOWRITE or not ops:
        return None
    return ops.split(',')[0].strip()


def zeroing(m, p):
    p = p.replace(' ', '')
    return (m == 'xor' and p in ('eax,eax', 'rax,rax')) or (m == 'mov' and p in ('eax,0x0', 'eax,0', 'rax,0x0'))


def const01(m, p):
    return m == 'mov' and p.replace(' ', '') in ('eax,0x1', 'eax,1')


def hexop(ops):
    m = re.match(r'^(?:0x)?([0-9a-f]+)$', ops)
    if not m:
        return None
    v = int(m.group(1), 16)
    return v - (1 << 64) if v >= (1 << 63) else v     # objdump prints a branch before the object start as a huge unsigned


def analyse(ins, base_addr):
    """-> (atoms:set, note). A CALL atom is ('CALL', absolute_target_address)."""
    if not ins:
        return {'UNK'}, 'empty'
    first, last = ins[0][0], ins[-1][0]
    targets, end, maxt, truncated, outside = set(), len(ins), first, True, []
    for k, (off, mn, ops) in enumerate(ins):
        if mn.startswith('j'):
            t = hexop(ops)
            if t is not None:
                if first <= t <= last:
                    targets.add(t); maxt = max(maxt, t)
                elif mn != 'jmp':
                    outside.append(t)              # conditional jump into another function (hot/cold split): a tail exit
        if mn in ('ret', 'jmp') and off >= maxt:
            end = k + 1; truncated = False; break
        if mn in ('int3', 'ud2', '(bad)') and off >= maxt:
            end = k; truncated = False; break
        if k > 0 and mn == 'push' and ops == 'rbp' and off >= maxt:
            end = k; truncated = False; break
    if WHOLE:
        truncated = False       # a body that ends in a call has a noreturn tail (stack check, abort), not a fall-through
    ins = ins[:end]
    if not ins:
        return {'UNK'}, 'empty'
    # basic blocks
    leaders = {ins[0][0]} | {t for t in targets if t <= ins[-1][0]}
    for k, (off, mn, ops) in enumerate(ins):
        if (mn.startswith('j') or mn == 'ret') and k + 1 < len(ins):
            leaders.add(ins[k + 1][0])
    blocks, cur = [], []
    for it in ins:
        if it[0] in leaders and cur:
            blocks.append(cur); cur = []
        cur.append(it)
    blocks.append(cur)
    bstart = {b[0][0]: i for i, b in enumerate(blocks)}
    preds = [set() for _ in blocks]
    exits = [(None, 'tail', base_addr + (t - first)) for t in outside]   # (block index, kind, extra)
    indirect = False
    for bi, b in enumerate(blocks):
        off, mn, ops = b[-1]
        nxt = bi + 1 if bi + 1 < len(blocks) else None
        if mn == 'ret':
            exits.append((bi, 'ret', None))
        elif mn == 'jmp':
            t = hexop(ops)
            if t is not None and t in bstart:
                preds[bstart[t]].add(bi)
            elif t is not None and not (first <= t <= last):
                exits.append((bi, 'tail', base_addr + (t - first)))
            elif t is None and ops.replace(' ', '').startswith('qwordptr['):
                # jmp qword ptr [slot or reg+disp]: the function is a thunk; its width is the target's, which a
                # byte scan cannot name (a table slot or a dispatch through an object). Reported, never guessed.
                indirect = True; exits.append((bi, 'thunk', ops))
            else:
                indirect = True; exits.append((bi, 'indirect', None))
        elif mn.startswith('j'):
            t = hexop(ops)
            if t is not None and t in bstart:
                preds[bstart[t]].add(bi)
            elif t is None:
                indirect = True
            if nxt is not None:
                preds[nxt].add(bi)
        else:
            if nxt is not None:
                preds[nxt].add(bi)
            elif truncated:
                exits.append((bi, 'fall', None))
    if not exits:
        return {'WINDOW'}, 'no ret in window'
    memo = {}

    def walk(bi, pos, seen8, depth, vis):
        """atoms for the value of rax at block bi, just before instruction index pos."""
        b = blocks[bi]
        j = pos - 1
        while j >= 0:
            o2, m2, p2 = b[j]
            if m2 == 'call':
                if seen8:
                    return {seen8}
                t = hexop(p2)
                return {('CALL', base_addr + (t - first))} if t is not None else {'ICALL'}   # indirect call: width is the callee's, unknowable
            if m2.startswith('j') or m2 == 'ret':
                j -= 1; continue
            if m2 in IMPLICIT:
                return {'IMPLICIT'}
            if m2 == 'xchg':
                ds = [x.strip() for x in p2.split(',')]
                dd = next((x for x in ds if x in R8 | R16 | R32 | R64), None)
            else:
                dd = dest(m2, p2)
            if dd == 'ah':
                return {'AH'}
            full = dd in R32 or dd in R64 or m2 in ('cdqe', 'cwde')
            if full and seen8:
                return {'C'} if zeroing(m2, p2) else {seen8}
            if full:
                if zeroing(m2, p2) or const01(m2, p2):
                    return {'C'}
                return {'FULL'}
            if dd in R16 and not seen8:
                seen8 = 'N16'
            if dd in R8 and not seen8:
                seen8 = 'N8'
            j -= 1
        # reached the top of the block
        key = (bi, seen8)
        if key in memo:
            return memo[key]
        if key in vis:
            return set()                           # loop back edge adds no new information
        if depth >= MAXDEPTH:
            return {'DEPTH'}
        out = set()
        if bi == 0:
            out.add(seen8 if seen8 else 'ENTRY')   # function entry: nothing defined rax before it (void, or returns a caller value)
        elif not preds[bi]:
            out.add('ORPHAN')                      # no predecessor: a jump-table (switch) target the CFG cannot see
        elif truncated and blocks[bi][0][0] in targets:
            out.add('WINDOW')                      # a jump from beyond the window may also reach here
        for p in sorted(preds[bi]):
            out |= walk(p, len(blocks[p]), seen8, depth + 1, vis | {key})
        if not (vis):
            memo[key] = out
        return out

    atoms = set()
    for bi, kind, extra in exits:
        if kind == 'ret':
            atoms |= walk(bi, len(blocks[bi]) - 1, None, 0, frozenset())
        elif kind == 'tail':
            atoms.add(('CALL', extra))         # a tail jmp returns whatever the callee leaves in rax
        elif kind == 'thunk':
            atoms.add('THUNK')
        elif kind == 'fall':
            atoms.add('FALL')                  # runs off the end of the body: noreturn call, or falls into the next function
        else:
            atoms.add('INDIRECT')              # jmp reg: switch dispatch or a callback tail call
    return atoms, ''


def verdict_of(atoms, res):
    """res(addr) -> 'N8'/'N16'/'FULL'/'C'/'UNK' for a callee. Returns (verdict, resolved atom set)."""
    s = set()
    for a in atoms:
        if isinstance(a, tuple):
            r = res(a[1])
            s.add({'UNK': 'CALLEE_UNK'}.get(r, r))   # a dumped callee that stayed unproven
        else:
            s.add(a)
    if 'AH' in s:
        return 'AH', s
    if s & {'UNK', 'WINDOW', 'ENTRY', 'OUTCALL', 'CALLEE_UNK', 'THUNK', 'IMPLICIT', 'DEPTH', 'ORPHAN', 'ICALL', 'FALL', 'INDIRECT'} and s != {'THUNK'}:
        return 'UNK', s                        # the atoms say WHY: ENTRY = a path never writes rax, OUTCALL = callee
                                               # not in the dumps (a stub or another image), CALLEE_UNK = callee unproven
    if s == {'THUNK'}:
        return 'THUNK', s                      # only an indirect jump through memory: width unknowable from bytes
    if s <= {'N8', 'C'} and 'N8' in s:
        return 'N8', s
    if s <= {'N16', 'C'} and 'N16' in s and 'N8' not in s:
        return 'N16', s
    if s == {'C'}:
        return 'C', s
    if s <= {'FULL', 'C'} and 'FULL' in s:
        return 'FULL', s
    return 'UNK', s


def run(funcs):
    per = disasm(funcs)
    local = []
    for i, (n, a, b) in enumerate(funcs):
        local.append(analyse(per.get(i, []), a)[0])
    byaddr = {}
    for i, (n, a, b) in enumerate(funcs):
        byaddr.setdefault(a, i)
    state = ['UNK'] * len(funcs)
    for _ in range(40):
        def res(addr):
            k = byaddr.get(addr)
            return state[k] if k is not None else EXTERN.get(addr, 'OUTCALL')
        new = [verdict_of(local[i], res)[0] for i in range(len(funcs))]
        if new == state:
            break
        state = new
    out = []
    for i in range(len(funcs)):
        v, s = verdict_of(local[i], lambda ad: state[byaddr[ad]] if ad in byaddr else EXTERN.get(ad, 'OUTCALL'))
        out.append(('FULL' if v == 'C' else v, ','.join(sorted(s))))
    return out


if __name__ == '__main__':
    if '--whole' in sys.argv:
        sys.argv.remove('--whole'); WHOLE = True
    funcs = load(sys.argv[1:])
    for (n, _a, _b), (v, det) in zip(funcs, run(funcs)):
        print(n, v, det)
