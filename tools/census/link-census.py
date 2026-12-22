#!/usr/bin/env python3
"""link-census.py --objs DIR --mode sof|wifi [--provide PATH ...] [--syms FILE ...] [--tbd SDK_TBD ...] [--imports BIN ...] [--out DIR] | --selftest

Which symbols the compiled driver objects need that nothing the port provides. Same method as n1_linkdiff.py.
  needed   = undefined symbols (nm -u) of every .o in --objs
  provided = symbols the driver objects define themselves
           + symbols defined (nm -gU) by every object / archive / dylib under each --provide path (LinuxKPI + xkpi objects, or the rtw89 daemon's runtime objects)
           + names in each --syms file (one per line, with or without the Mach-O leading underscore: the kernel export list)
           + symbols exported by macOS SDK text stubs (--tbd: libSystem.B.tbd and usr/lib/system/*.tbd; what a userspace daemon gets from libc)
           + symbols a built binary imports (--imports: what libSystem already supplies to a binary that links today)
  missing  = needed - provided, grouped by subsystem; the full list with the files that need each goes to <out>/missing.tsv.
Controls (both must hold or it stops): a planted object needing nmx_planted_undefined_symbol is reported; one needing a symbol the
provided set defines is seen and not reported. An empty provided set is an error."""
import collections, os, pathlib, re, subprocess, sys, tempfile

GROUPS = {
    'sof': [  # (name, symbol regex) first match wins; a symbol that matches none falls back to the file that needs it
        ('regmap', r'^_(devm_)?(__)?regmap'),
        ('soundwire', r'^__?(sdw_|devm_sdw|sdw)'),
        ('ASoC core / PCM / control / DAPM / topology',
         r'^_(snd_|_snd|devm_snd|soc_|dapm_|snd_soc|asoc)'),
        ('IPC / mailbox / firmware loading', r'^_(request_firmware|release_firmware|firmware_|mbox_|ipc_|sof_ipc|devm_ipc|pm_runtime|mutex_|wait_|complete)'),
        ('PCI / DMA / IRQ / iomem', r'^_(pci_|pcim_|dma_|devm_ioremap|ioremap|iounmap|request_irq|free_irq|devm_request|irq_|enable_irq|disable_irq|synchronize_irq|iowrite|ioread|readl|writel|memcpy_(to|from)io|__ioread|__iowrite|dmam_)'),
        ('ACPI / OF / platform / device model', r'^_(acpi_|of_|platform_|device_|devm_|dev_|driver_|bus_|auxiliary_|__auxiliary|__platform|class_|get_device|put_device)'),
        ('debugfs / trace / printk', r'^_(debugfs_|trace_|__trace|tracepoint|_dev_|dev_printk|__dev|printk|snprintf|vsnprintf|_printk)'),
    ],
    'wifi': [
        ('mt76 / mt792x (the driver itself or its helpers)', r'^_(mt76|mt792|mt7925|mt7921|__mt76|mt79)'),
        ('mac80211 / cfg80211 / nl80211', r'^_(linuxkpi_ieee80211|linuxkpi_cfg80211|ieee80211_|__ieee80211|cfg80211_|wiphy_|__cfg80211|regulatory_|reg_|nl80211_|rfc1042|ieee80211)'),
        ('net core: skb / napi / netdev / page_pool / WED', r'^_(skb_|__skb|netif_|napi_|__napi|alloc_netdev|free_netdev|dev_kfree|__dev_kfree|page_pool|__page_pool|netdev_|net_|__netif|dev_queue|dev_set|ether_|eth_|wed_|mtk_wed|airoha_|__alloc_skb|kfree_skb|consume_skb|dev_alloc|alloc_skb|pskb|__pskb|__netdev|__napi|netif)'),
        ('PCI / DMA / IRQ / iomem', r'^_(pci_|pcim_|dma_|dmam_|devm_request|request_irq|free_irq|irq_|enable_irq|disable_irq|synchronize_irq|ioremap|iounmap|devm_ioremap|iowrite|ioread|pcie_)'),
        ('firmware / ACPI / OF / device model', r'^_(request_firmware|release_firmware|firmware_|acpi_|of_|device_|devm_|dev_|driver_|platform_|class_)'),
        ('locks / workqueue / timers / completion', r'^_(mutex_|__mutex|spin_|_raw_spin|__spin|queue_|__queue|cancel_|flush_|schedule_|wait_|complete|mod_timer|del_timer|timer_|init_timer|hrtimer_|ktime_|msecs_|usecs_|jiffies|__init_waitqueue|init_waitqueue|add_wait|remove_wait|rcu_|synchronize_rcu|call_rcu|kfree_rcu|__wake|wake_up|up_|down_|rwlock|read_lock|write_lock)'),
    ],
}


def nm(args, path):
    r = subprocess.run(['nm', '-arch', 'x86_64'] + args + [str(path)], capture_output=True, text=True)
    if r.returncode != 0:
        # an archive or dylib may hold only another arch; report and treat as empty rather than guessing
        sys.stderr.write(f'warning: nm {path}: {r.stderr.strip().splitlines()[-1] if r.stderr.strip() else r.returncode}\n')
        return []
    return [l.split()[-1] for l in r.stdout.splitlines() if l.split() and not l.rstrip().endswith(':')]


def files_under(p):
    p = pathlib.Path(p)
    if p.is_file():
        return [p]
    return sorted(q for q in p.rglob('*') if q.is_file() and q.suffix in ('.o', '.a', '.dylib', '.kext'))


def defined(paths):
    out = set()
    for p in paths:
        for f in files_under(p):
            out.update(nm(['-gU'], f))
    return out


def diff(objs, provided, extra_names=()):
    own, need = set(), collections.defaultdict(set)
    for o in objs:
        own.update(nm(['-gU'], o))
        for s in nm(['-u'], o):
            need[s].add(pathlib.Path(o).name)
    names = set(extra_names) | {'_' + n for n in extra_names if not n.startswith('_')}
    prov = own | set(provided) | names
    return {s: sorted(f) for s, f in need.items() if s not in prov}, need


def group_of(sym, files, mode):
    for name, rx in GROUPS[mode]:
        if re.match(rx, sym):
            return name
    return 'other (first file that needs it: ' + re.sub(r'^drivers_net_wireless_|^sound_soc_sof_|\\.o$', '', files[0]) + ')' if files else 'other'


def controls(objs, provided, extra):
    if not provided and not extra:
        raise SystemExit('the provided-symbol set is empty (nothing to compare against); stopping')
    known = sorted(s for s in provided if s.startswith('_') and re.fullmatch(r'_[A-Za-z0-9_]+', s))
    if not known:
        raise SystemExit('no plain C symbol in the provided set to use as a control; stopping')
    known = known[len(known) // 2]
    d = pathlib.Path(tempfile.mkdtemp(prefix='linkctl.'))
    for name, body in (('a', 'extern int nmx_planted_undefined_symbol(void);\nint nmx_ctl_a(void){return nmx_planted_undefined_symbol();}\n'),
                       ('b', f'extern int {known[1:]}(void);\nint nmx_ctl_b(void){{return {known[1:]}();}}\n')):
        (d / f'{name}.c').write_text(body)
        subprocess.run(['clang', '-arch', 'x86_64', '-c', str(d / f'{name}.c'), '-o', str(d / f'nmx_ctl_{name}.o')], check=True, capture_output=True)
    miss, need = diff(list(objs) + [d / 'nmx_ctl_a.o', d / 'nmx_ctl_b.o'], provided, extra)
    planted = '_nmx_planted_undefined_symbol' in miss
    seen = known in need and known not in miss
    print(f'CONTROL planted undefined symbol reported: {planted} (want True)   provided symbol {known} seen and not reported: {seen} (want True)')
    if not planted or not seen:
        print('control failed; the census would be blind. stopping.')
        sys.exit(3)


def tbd_symbols(paths):
    # text-based stubs: 'symbols: [ _a, _b ]' blocks (also weak-symbols); names keep their leading underscore
    names = set()
    for p in paths:
        for f in ([pathlib.Path(p)] if pathlib.Path(p).is_file() else sorted(pathlib.Path(p).rglob('*.tbd'))):
            for blk in re.findall(r'symbols:\s*\[(.*?)\]', f.read_text(errors='replace'), re.S):
                names.update(x.strip().strip("'\"") for x in blk.replace('\n', ' ').split(',') if x.strip())
    return names


def run(objdir, mode, provide, syms, imports, out, tbd=()):
    objs = sorted(pathlib.Path(objdir).glob('*.o'))
    if not objs:
        raise SystemExit(f'no .o in {objdir} (run the compile census with OBJ_OUT first)')
    provided = defined(provide)
    for b in imports:
        provided.update(nm(['-u'], b))
    provided.update(tbd_symbols(tbd))
    extra = []
    for f in syms:
        extra += [l.strip() for l in open(f) if l.strip()]
    print(f'objects: {len(objs)}   provided: {len(provided)} defined/imported symbols from {len(provide)} path(s) + {len(imports)} binary import list(s), {len(tbd)} SDK stub path(s), {len(extra)} kernel names')
    controls(objs, provided, extra)
    miss, need = diff(objs, provided, extra)
    print(f'distinct undefined symbols: {len(need)}   missing: {len(miss)}')
    by = collections.defaultdict(dict)
    for s, f in miss.items():
        by[group_of(s, f, mode)][s] = f
    for g, items in sorted(by.items(), key=lambda kv: -len(kv[1])):
        print(f'\n== {g}: {len(items)} missing')
        for s, f in sorted(items.items(), key=lambda kv: (-len(kv[1]), kv[0]))[:200]:
            print(f'  {len(f):3d}  {s[1:]}  <- {",".join(f[:3])}')
    if out:
        os.makedirs(out, exist_ok=True)
        with open(os.path.join(out, 'missing.tsv'), 'w') as fh:
            for g, items in sorted(by.items()):
                for s, f in sorted(items.items()):
                    fh.write(f'{s[1:]}\t{g}\t{len(f)}\t{",".join(f)}\n')
        print(f'\nfull list: {out}/missing.tsv')


def selftest():
    d = pathlib.Path(tempfile.mkdtemp(prefix='linkcensus.'))
    (d / 'o').mkdir(); (d / 'p').mkdir()
    def obj(dirn, name, src):
        (d / f'{name}.c').write_text(src)
        subprocess.run(['clang', '-arch', 'x86_64', '-c', str(d / f'{name}.c'), '-o', str(d / dirn / f'{name}.o')], check=True, capture_output=True)
    obj('o', 'a', 'extern int from_kpi(void); extern int from_kernel(void); extern int snd_soc_nobody(void); extern int regmap_nobody(void);\n'
                  'int a(void){return from_kpi()+from_kernel()+snd_soc_nobody()+regmap_nobody();}')
    obj('p', 'kpi', 'int from_kpi(void){return 1;}')
    miss, _ = diff([d / 'o' / 'a.o'], defined([d / 'p']), ['from_kernel'])
    assert sorted(miss) == ['_regmap_nobody', '_snd_soc_nobody'], miss
    print('PASS: only symbols nobody provides are missing; a kernel name without the underscore matches')
    assert group_of('_snd_soc_nobody', ['a.o'], 'sof').startswith('ASoC') and group_of('_regmap_nobody', ['a.o'], 'sof') == 'regmap'
    print('PASS: grouping by subsystem')
    try:
        controls([d / 'o' / 'a.o'], set(), [])
    except SystemExit as e:
        assert 'empty' in str(e)
        print('PASS: an empty provided set stops')
    controls([d / 'o' / 'a.o'], defined([d / 'p']), [])
    print('PASS: selftest')


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['--selftest']:
        selftest(); sys.exit(0)
    opt = {'--objs': [], '--mode': [], '--provide': [], '--syms': [], '--imports': [], '--tbd': [], '--out': []}
    i = 0
    while i < len(a):
        if a[i] not in opt or i + 1 >= len(a):
            raise SystemExit(__doc__)
        opt[a[i]].append(a[i + 1]); i += 2
    if len(opt['--objs']) != 1 or len(opt['--mode']) != 1 or opt['--mode'][0] not in GROUPS:
        raise SystemExit(__doc__)
    run(opt['--objs'][0], opt['--mode'][0], opt['--provide'], opt['--syms'], opt['--imports'], (opt['--out'] or [None])[0], opt['--tbd'])
