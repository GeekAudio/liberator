# Plan: expose BAR 0 through the RTW89 bridge (no code changed)

Read-only survey of the rtw89-macos tree (HEAD 199c608 plus compat patch -8). Counts are references and touch points, not time.
The MediaTek mt7921 driver maps BAR 0 (`pcim_iomap_region(pdev, 0, ...)`); the bridge maps only BAR 2, so patch -8's
`pcim_iomap_region` returns `-ENOMEM` for it at probe.

## Where BAR 2 is mapped today

| Layer | Place | What it does |
|---|---|---|
| Kext, match | `Kexts/RTW89Bridge/Info.plist:29-30` | `IOPCIMatch` is the single id `0x892210ec` (Realtek 8922). No MediaTek or other id matches |
| Kext, start | `RTW89Bridge.cpp:131-137` | `fBar2 = getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress2)`; **start is refused** when BAR 2 is absent or shorter than 4 KiB |
| Kext, user client | `RTW89Bridge.cpp:616-626` (`memoryFor`), `:690-694` (`clientMemoryForType`) | memory type `RTWB_MEM_BAR2 = 0` returns `fBar2` with `kIOMapInhibitCache`. DMA buffers use types `0x1001..0x2000` |
| ABI | `rtw89bridge_abi.h:16,38,49` | `RTWB_ABI_VERSION 2`; `RTWB_INFO_BAR2_LEN` is one slot of `rtwb_info` (`RTWB_INFO_N` closes the enum); `RTWB_MEM_BAR2 0u` |
| Host library | `rtwb.c:59-67` | `IOConnectMapMemory64(conn, RTWB_MEM_BAR2, ...)` fills `b->bar2`, `b->bar2_len`; `rtwb.h:22-23,47-77` bound-checks accessors against `bar2_len` (only `Tools/rtwbctl.c` uses these accessors; the daemon does not) |
| Daemon, bridge side | `Daemon/rt/host_pci.c:125-135` | `lkpi_host_bridge_bar2(&len)` returns the mapping |
| Daemon, PCI layer | `Daemon/rt/lkpi_pci.c:571-573` (open), `:304-310` (`pci_resource_len`), `:313-329` (`pci_iomap`), `:640-641` (close) | `g_lkpi.bar2/bar2_len`; `pci_iomap` refuses any `bar != 2` with the log line "only BAR 2 is mapped by the bridge"; it also calls `lkpi_mmio_set_base` (`lkpi_mem.c:315`, used only for the MMIO trace) |
| Driver | `Linux/rtw89/pci.c:3365,3394-3395` | `bar_id = 2` for rtw89 |

References to BAR 2 by file: RTW89Bridge.cpp 15, lkpi_pci.c 18, rtwb.h 9, rtwb.c 7, rtwbctl.c 6, host_pci.c 4, abi header 2. Total 61.

## What exposing BAR 0 takes

1. **New user-client memory type.** `RTWB_MEM_BAR0 = 1u` is free: types `1..0x1000` are unused (DMA starts above `0x1000`).
   `memoryFor` gets one more branch, same options (`kIOMapInhibitCache`). Kext: 1 new member (`fBar0`), 1 new branch, release in
   `free`, 1 new `setProperty` for its length. Refs: about 6 lines in RTW89Bridge.cpp.
2. **BAR 2 becomes optional, BAR 0 optional.** Today `start` refuses when BAR 2 is missing (`:132-134`). A device with only
   BAR 0 would be refused before any mapping. Required change: accept the device if at least the BAR its driver needs is
   present; keep the 4 KiB floor per BAR that is present. This also changes the failure log text that
   `Tools/rtwbctl.c:71-72` and tests may match.
3. **ABI.** One new `rtwb_info` slot `RTWB_INFO_BAR0_LEN` before `RTWB_INFO_N` (so `RTWB_INFO_N` and the name table
   `rtwbctl.c:180` grow by one), and `RTWB_ABI_VERSION` 2 to 3. The daemon and kext must then match exactly: 2 files bump together.
4. **Host library and daemon.** `rtwb.c` maps type 1 into `b->bar0, b->bar0_len` (a second `IOConnectMapMemory64` call, tolerated
   as absent); `host_pci.c` gets a `lkpi_host_bridge_bar(int bar, uint64_t *len)` beside `lkpi_host_bridge_bar2`; `lkpi_pci.c`
   gets `g_lkpi.bar0/bar0_len`, and `pci_iomap` / `pci_resource_len` accept `bar == 0` when it is mapped. Touched objects:
   `host_pci.o`, `lkpi_pci.o`, `rtwb.o`, `RTW89Bridge` kext, `rtwbctl`. That is 5 existing objects/binaries, which breaks the
   "70 daemon objects byte-identical" rule used for patch -8, so it needs its own patch (-9) and its own object compare.
5. **Matching.** The kext matches one PCI id. The mt7921 ids (MediaTek vendor `14c3`; the ids the compat already names are in
   `lkpi_*`/mt76 tables, `Tests/mt76_surface_check.c` references mt7921 in 9 places) need either extra entries in `IOPCIMatch`
   (space-separated list) or a second personality. A second personality that attaches the same `RTW89Bridge` class is 1 plist block
   per id group; `rtwb-rematch-on-mac` (plist) should be checked for the new personality.

## Size limit

No fixed limit in the code: the user mapping has the length of the `IODeviceMemory`, read from the kext (`getLength`), and
`rtwb.h` bounds accessors by `bar2_len`. The only constants are the 4 KiB floor (`RTW89Bridge.cpp:132`) and the DMA caps
(`RTWB_DMA_MAX_BYTES` 4 MiB, `RTWB_DMA_MAX_TOTAL` 64 MiB, `RTWB_DMA_MAX_BUFS` 4096), which are unrelated to BARs. The actual mt7921
BAR 0 length is not in this tree: UNVERIFIED, measure it on the card (`rtwbctl` prints `bar2_len`; the same report line is needed for
BAR 0). A 64-bit BAR 0 needs `kIOPCIConfigBaseAddress0` only; BAR 0 and BAR 1 are one 64-bit register pair.

## Do other drivers need BAR 0?

In this tree only `Linux/rtw89/pci.c` calls `pci_iomap` (1 caller, BAR 2). `Linux/` holds only `rtw89`; there is no ath, iwlwifi or
mt76 source here, only compat headers (`iwl_kapi.h:131` declares `pcim_iomap`) and `Tests/mt76_surface_check.c`. From upstream Linux
(not read here, UNVERIFIED): mt7921, iwlwifi and ath10k/ath11k/ath12k all map BAR 0. So every driver family planned after rtw89 needs
BAR 0, and none needs BAR 2. That argues for doing BAR 0 once, generally, rather than per driver.

## One alternative, and why it is not recommended

Make `pci_iomap` return the BAR 2 mapping when asked for BAR 0 and let the kext map BAR 0 into the "BAR 2" slot for a MediaTek id.
It needs only the kext (`getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0)` when the match id is MediaTek, plus the matching
entries), and no daemon or ABI change, so 0 daemon objects change. But the name "BAR 2" would then lie in logs and in
`rtwbctl`, and a Realtek 8922 plus a MediaTek card cannot be bound at once (the daemon has one `g_pdev`, so this limit already exists).

## Counts

- Touch points for the general plan: kext 3 files (cpp, abi header, Info.plist), host library 2 (rtwb.c/.h), daemon 2 (host_pci.c,
  lkpi_pci.c), tool 1 (rtwbctl.c) = 8 files, 5 rebuilt binaries/objects.
- Tests to add: 1 for the ABI constants, 1 for `pci_iomap(bar 0)` on a fake bridge, and the existing `rtwbctl` arms updated (2 arms
  reference BAR 2 length).
- Not verified: mt7921 BAR sizes and whether the card exposes a BAR 2 at all; both need the real card or its datasheet.

## Patch -9 (docs/rtw89-compat-ath-wifi-9.patch): what it does and what it changes

Applies on top of -8 (rtw89-macos `b8/compat-ath-wifi` 17e627f). Not compiled on the laptop.

**Deviation from the first plan, on purpose: the old info selector keeps ABI 2.** The daemon refuses a bridge whose
`RTWB_SEL_INFO` ABI word differs from its own (`lkpi_pci.c` probe, "bridge ABI %llu, this build expects %u"), and the kernel rejects a
call whose output count differs from its table (`nout[selector]`). Bumping that word or growing `RTWB_INFO_N` would therefore break an
ABI 2 daemon on an ABI 3 kext. So `RTWB_SEL_INFO` and `RTWB_INFO_N` are untouched, and ABI 3 is a new selector `RTWB_SEL_INFO2`
(`{abi 3, bar0 length, flags}`), appended before `RTWB_SEL_COUNT`.

| Pair | Result | Why |
|---|---|---|
| ABI 2 daemon on ABI 3 kext | works, unchanged | it never calls selector 8; INFO still says ABI 2 with 10 outputs; BAR 2 is memory type 0 as before |
| ABI 3 daemon on ABI 3 kext, Realtek | same as before plus one INFO2 call | the Realtek personality sets no new key: BAR 2 required (4 KiB floor, same refusal text), BAR 0 not exposed (INFO2 length 0) |
| ABI 3 daemon on ABI 2 kext | refused, one log line: "bridge kext speaks ABI 2 (no BAR 0 support), this build needs ABI 3 ... install the matching RTW89Bridge kext" | INFO2 answers "bad argument" on an old kext |

**Kext keys** (read from the matched personality, absent means false): `rtwb-bar0` exposes BAR 0 (memory type 1, `RTWB_MEM_BAR0`),
`rtwb-bar2-optional` lets the kext start without BAR 2. If BAR 2 is optional and neither BAR is usable, start is refused. Each BAR
that is exposed must be at least 4 KiB.

**Objects expected to change** (everything else byte-identical, except that edits to `host.h` add declarations and defines only,
so objects that include it should not change; any that do are worth a look):
- `Daemon/rt/lkpi_pci.o`, `Daemon/rt/host_pci.o` (daemon)
- `Kexts/RTW89Bridge/rtwb.o` (host library, linked into the daemon and `rtwbctl`)
- `Tools/rtwbctl.o` (it includes `rtwb.h`, whose `rtwb_t` grew by 3 fields and 1 int at the end)
- `RTW89Bridge.cpp` object and the RTW89Bridge kext binary (kext)
- no new object. New symbols: `rtwb_info2`, `lkpi_host_bridge_bar0`, `lkpi_host_bridge_abi3`, `RTW89Bridge::info2`.

**Realtek path proof without hardware**: a static diff of `start()` before and after (BAR 2 required, 4 KiB floor, same log text and
`fBar2 = nullptr; goto fail` when it is short or missing; the new `fBar2 ? ... : 0` guards and `&& fBar2` in `memoryFor` are only
reachable with `rtwb-bar2-optional`), the disassembly of `pci_iomap(2)` (only a leading `bar == 0` test is new), plus the existing
selftests.

### MediaTek personality (NOT applied: a shipped kext claiming new cards is an owner decision)

Would be one more block in `Kexts/RTW89Bridge/Info.plist` beside the Realtek one. The ids are the MediaTek mt7921 PCI ids
(vendor 14c3) the compat already lists; confirm them against the mt76 id table before use.

```
<!--
<key>RTW89BridgeMediaTek</key>
<dict>
	<key>CFBundleIdentifier</key>
	<string>com.nullmoth.RTW89Bridge</string>
	<key>IOClass</key>
	<string>RTW89Bridge</string>
	<key>IOPCIMatch</key>
	<string>0x796114c3 0x792214c3 0x060814c3 0x061614c3</string>
	<key>IOProviderClass</key>
	<string>IOPCIDevice</string>
	<key>IOUserClientClass</key>
	<string>RTW89BridgeClient</string>
	<key>rtwb-bar0</key>
	<true/>
	<key>rtwb-bar2-optional</key>
	<true/>
</dict>
-->
```
