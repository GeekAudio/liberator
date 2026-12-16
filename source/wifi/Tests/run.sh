#!/bin/bash
# run.sh — every AWDL host gate, one command, from the repo root. Builds nothing into build/.
#   bash Tests/run.sh
# The radio-half suite INCLUDES Daemon/rt/up/lkpi_up_awdl.c and links the daemon's own objects, so
#    `make daemon` must have run first: build/obj is what supplies the compat and host layers.
set -u
cd "$(dirname "$0")/.." || exit 1
SDK=${SDK:-$(ls -d /Library/Developer/CommandLineTools/SDKs/MacOSX15*.sdk 2>/dev/null | head -1)}
SDK=${SDK:-$(xcrun --sdk macosx --show-sdk-path)}
CC=$(xcrun --sdk macosx -f clang)
RES=$($CC -print-resource-dir)
T=${TMPDIR:-/tmp}/awdl-gates
mkdir -p "$T"
rc=0

echo "== engine + frame suite"
$CC -isysroot "$SDK" -O1 -Wall -Wextra -o "$T/awdl_st" Tests/awdl_selftest.c Daemon/awdl/*.c || rc=1
"$T/awdl_st" | tail -1 || rc=1

echo "== bridge DMA park (bridge_policy.h): the policy passes, each mutant must FAIL"
$CC -isysroot "$SDK" -O1 -Wall -Wextra -o "$T/park_st" Tests/bridge_park_selftest.c || rc=1
"$T/park_st" | tail -1 || rc=1
for m in RTWB_MUTANT_PARK_RELEASE_NOW RTWB_MUTANT_PARK_REUSE_ANY; do
	$CC -isysroot "$SDK" -O1 -D$m -o "$T/park_$m" Tests/bridge_park_selftest.c || { rc=1; continue; }
	if "$T/park_$m" >/dev/null; then echo "  FAIL: $m passed - the gate cannot see that rule"; rc=1; else echo "  ok    $m caught"; fi
done

echo "== opaque USB types (lkpi/usb.h): mt76.h's USB helpers compile; the control without the header must FAIL"
UF="-arch x86_64 -isysroot $SDK -mmacosx-version-min=15.0 -std=gnu11 -fsyntax-only -w -nostdinc -IDaemon/compat/include -IDaemon/compat/vendor -isystem $RES/include -isystem $SDK/usr/include -include Daemon/compat/include/generated/lkpi_config.h"
if $CC $UF Tests/usb_opaque_check.c; then echo "  ok    usb helpers compile"; else echo "  FAIL: usb helpers"; rc=1; fi
if $CC $UF -DNO_USB_HEADER Tests/usb_opaque_check.c >/dev/null 2>&1; then echo "  FAIL: the control compiled without the types"; rc=1; else echo "  ok    control without usb types caught"; fi

echo "== netlink types (lkpi/netlink.h): mt76's test-mode policy table compiles; the control without the header must FAIL"
if $CC $UF Tests/netlink_check.c; then echo "  ok    netlink policy table compiles"; else echo "  FAIL: netlink policy table"; rc=1; fi
if $CC $UF -DNO_NETLINK Tests/netlink_check.c >/dev/null 2>&1; then echo "  FAIL: the netlink control compiled without the types"; rc=1; else echo "  ok    netlink control without the types caught"; fi
echo "== mt76 surface (member named jiffies, seq_file, net_device.threaded, WED ids); the control without seq_file must FAIL"
if $CC $UF Tests/mt76_surface_check.c; then echo "  ok    mt76 surface compiles"; else echo "  FAIL: mt76 surface"; rc=1; fi
if $CC $UF -DLKPI_SEQ_FILE_H Tests/mt76_surface_check.c >/dev/null 2>&1; then echo "  FAIL: the seq control compiled"; rc=1; else echo "  ok    seq control caught"; fi
if $CC $UF -DEXPECT_WRONG Tests/mt76_surface_check.c >/dev/null 2>&1; then echo "  FAIL: the NAN iftype control compiled (NAN == NAN_DATA went unnoticed)"; rc=1; else echo "  ok    NAN iftype control caught"; fi

echo "== idr and tasklet compat (Daemon/rt/lkpi_idr.c, lkpi_tasklet.c) against a fake work queue"
$CC -arch x86_64 -isysroot "$SDK" -c Tests/idr_tasklet_fakes.c -o "$T/it_fakes.o" || rc=1
$CC -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -std=gnu11 -O0 -nostdinc -IDaemon/compat/include -IDaemon/compat/vendor \
	-isystem "$RES/include" -isystem "$SDK/usr/include" -include Daemon/compat/include/generated/lkpi_config.h -Wall -Wextra \
	--system-header-prefix=linux/ --system-header-prefix=net/ --system-header-prefix=net80211/ -IDaemon/rt \
	-o "$T/it_st" Tests/idr_tasklet_selftest.c Daemon/rt/lkpi_idr.c Daemon/rt/lkpi_tasklet.c "$T/it_fakes.o" 2>/dev/null || rc=1
"$T/it_st" | tail -1 || rc=1

echo "== jiffies (lazy variable, no thread): fresh after clock reads, sleeps, spins and cpu_relax; timeouts match the old form"
$CC -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -IDaemon/compat/include -o "$T/jiffies_st" Tests/jiffies_selftest.c Daemon/rt/host_time.c || rc=1
"$T/jiffies_st" | grep -E "FAIL|checks and failures" || rc=1
grep -q "define cpu_relax() (__builtin_ia32_pause(), lkpi_jiffies_refresh())" Daemon/compat/include/lkpi/sync.h && echo "  ok    cpu_relax refreshes jiffies" || { echo "  FAIL: cpu_relax does not refresh jiffies"; rc=1; }
echo "== kernel threads, frequency to channel, find_sta_by_ifaddr, tx_status_ext, send_bar (real host and skb layers, fake upper half)"
LK="-arch x86_64 -isysroot $SDK -mmacosx-version-min=15.0 -std=gnu11 -O0 -nostdinc -IDaemon/compat/include -IDaemon/compat/vendor -isystem $RES/include -isystem $SDK/usr/include -include Daemon/compat/include/generated/lkpi_config.h -w -IDaemon/rt"
for h in host_sync host_mem host_time host_io; do
	$CC -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -std=gnu11 -O0 -c -IDaemon/compat/include -IKexts/RTW89Bridge Daemon/rt/$h.c -o "$T/$h.o" || rc=1
done
$CC -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -c Tests/idr_tasklet_fakes.c -o "$T/it_fakes.o" || rc=1
$CC $LK -o "$T/task_st" Tests/task_freq_selftest.c Daemon/rt/lkpi_task.c Daemon/rt/mac80211/lkpi_80211_rate.c "$T/host_sync.o" "$T/it_fakes.o" || rc=1
"$T/task_st" | tail -1 || rc=1
$CC $LK -o "$T/m80_st" Tests/mac80211_ext_selftest.c Daemon/rt/mac80211/lkpi_80211_rxtx.c Daemon/rt/mac80211/lkpi_80211_iter.c Daemon/rt/lkpi_skb.c Daemon/rt/lkpi_page.c \
	Daemon/rt/lkpi_sync.c Daemon/rt/lkpi_mem.c Daemon/rt/lkpi_time.c Daemon/rt/lkpi_printf.c Daemon/rt/lkpi_bits.c \
	"$T/host_sync.o" "$T/host_mem.o" "$T/host_time.o" "$T/host_io.o" "$T/it_fakes.o" || rc=1
"$T/m80_st" | tail -1 || rc=1

echo "== page model, page pool, page-backed skbs (lkpi_page.c, lkpi_skb.c) against a fake DMA arena"
$CC $LK -Wall -Wextra -IDaemon/rt -o "$T/pp_st" Tests/page_pool_selftest.c Daemon/rt/lkpi_page.c Daemon/rt/lkpi_skb.c Daemon/rt/lkpi_sync.c Daemon/rt/lkpi_mem.c \
	Daemon/rt/lkpi_time.c Daemon/rt/lkpi_printf.c Daemon/rt/lkpi_bits.c "$T/host_sync.o" "$T/host_mem.o" "$T/host_time.o" "$T/host_io.o" "$T/it_fakes.o" || rc=1
"$T/pp_st" | tail -1 || rc=1

echo "== linear skb layer: current vs the frozen pre-page-pool copy (the RTL8922AE path), field by field"
$CC $LK -Wall -Wextra -IDaemon/rt -DSKB_PROBE=new_probe -c Tests/skb_regress_probe.c -o "$T/probe_new.o" || rc=1
$CC $LK -Wall -Wextra -IDaemon/rt -ITests/fixtures/skb_old -include Tests/fixtures/skb_old/rename.h -DSKB_PROBE=old_probe -c Tests/skb_regress_probe.c -o "$T/probe_old.o" || rc=1
$CC $LK -Wall -Wextra -IDaemon/rt -ITests/fixtures/skb_old -include Tests/fixtures/skb_old/rename.h -c Tests/fixtures/skb_old/lkpi_skb_old.c -o "$T/skb_old.o" || rc=1
$CC $LK -Wall -Wextra -IDaemon/rt -c Tests/skb_regress_selftest.c -o "$T/skb_reg.o" || rc=1
$CC $LK -o "$T/skb_reg_st" "$T/skb_reg.o" "$T/probe_new.o" "$T/probe_old.o" "$T/skb_old.o" Daemon/rt/lkpi_skb.c Daemon/rt/lkpi_page.c Daemon/rt/lkpi_sync.c \
	Daemon/rt/lkpi_mem.c Daemon/rt/lkpi_time.c Daemon/rt/lkpi_printf.c Daemon/rt/lkpi_bits.c "$T/host_sync.o" "$T/host_mem.o" "$T/host_time.o" "$T/host_io.o" "$T/it_fakes.o" || rc=1
"$T/skb_reg_st" > "$T/skb_reg.out" || rc=1
tail -1 "$T/skb_reg.out"

echo "== worker stop contract (host_service.c): the service passes, the mutant must FAIL"
$CC -isysroot "$SDK" -O1 -Wall -Wextra -IDaemon/compat/include -o "$T/svc_st" Tests/service_selftest.c Daemon/rt/host_service.c || rc=1
"$T/svc_st" | tail -1 || rc=1
$CC -isysroot "$SDK" -O1 -DLKPI_MUTANT_REARM_CLEARS -IDaemon/compat/include -o "$T/svc_mut" Tests/service_selftest.c Daemon/rt/host_service.c || rc=1
if "$T/svc_mut" >/dev/null; then echo "  FAIL: LKPI_MUTANT_REARM_CLEARS passed - the gate cannot see that rule"; rc=1; else echo "  ok    LKPI_MUTANT_REARM_CLEARS caught"; fi

echo "== radio half (lkpi_up_awdl.c)"
# THIS GATE LINKS THE DAEMON'S OBJECTS, SO IT IS ONLY AS HONEST AS build/obj. A daemon once was
#    built, passed these gates (110/0 + 10/0) and then failed in use (23 scans, 0 BSS) -- and a clean rebuild of
#    the very same tree produced a DIFFERENT binary (reproducibly). Stale objects had been
#    relinked: rsync preserves source mtimes, so make saw objects newer than sources it had never compiled.
#    The clean build worked. So this gate builds clean itself; never trust an incremental build to ship.
if [ "${RUN_NO_CLEAN:-0}" != 1 ]; then
	echo "  building clean (RUN_NO_CLEAN=1 to skip, but then do NOT ship the binary)"
	make clean >/dev/null 2>&1
	make daemon >/dev/null 2>&1 || { echo "  FAIL: make daemon"; rc=1; }
fi
OBJS=$(find build/obj -name '*.o' 2>/dev/null | grep -v rtw89d_main.o | grep -v lkpi_up_awdl.o | tr '\n' ' ')
if [ -z "$OBJS" ]; then
	echo "  SKIPPED — no build/obj; run 'make daemon' first"   # a gate that cannot run says so
	rc=1
else
	$CC -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -std=gnu11 -O0 -nostdinc \
	    -IDaemon/compat/include -IDaemon/compat/vendor -ILinux/rtw89 -IDaemon/rt/up -IDaemon/rt/mac80211 \
	    -IDaemon/awdl -isystem "$RES/include" -isystem "$SDK/usr/include" \
	    -include Daemon/compat/include/generated/lkpi_config.h \
	    --system-header-prefix=linux/ --system-header-prefix=net/ --system-header-prefix=net80211/ \
	    -o "$T/up_awdl_st" Tests/up_awdl_selftest.c $OBJS -framework IOKit -framework CoreFoundation || rc=1
	"$T/up_awdl_st" | tail -1 || rc=1
fi

echo "== shipped binary: $(md5 -q build/rtw89d 2>/dev/null) (from a clean build of this tree)"
echo "== rc=$rc"
exit $rc
