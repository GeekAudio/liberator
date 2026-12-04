#!/bin/bash
# Wi-Fi driver compile census against the rtw89 daemon's port layer (Daemon/compat + Daemon/rt of the rtw89-macos tree).
# Question it answers: what does a new Linux/<driver>/ directory (ath10k, ath11k, ath12k, mt7921, mt7925) need that the port layer
# does not have yet? Syntax-only: nothing is linked, nothing is written outside the scratch dir, the rtw89 tree and the Linux tree are
# only read. Same method as n0-census.sh: every missing header gets an empty stub in a scratch dir and the failing files are
# recompiled until no new missing header shows up (10 rounds at most), then a full error pass with every stub in place.
#
# usage (from <scratch>/b8-wifi or a per-driver <scratch>/b8-wifi-<driver>):
#   wifi-census.sh <rtw89-macos tree> <linux tree> <ath10k|ath11k|ath12k|mt7921|mt7925>
#   Use the Linux tag the rtw89-macos port layer was written against: its ieee80211_ops signatures (radio_idx in config, set_rts_threshold,
#   set_antenna, set_coverage_class) are that kernel's. Measured 12-02: Linux/rtw89/rtw8922a.c is byte-identical to tag v7.3, so fetch
#   https://github.com/torvalds/linux (tag v7.3, drivers/net/wireless/mediatek/mt76 + include) and not v6.14.
#   FINAL_ONLY=1 reuses the stubs of an earlier run; EXCLUDE='regex' drops source files (matched on the path under the Linux tree).
set -u
RT=${1:?rtw89-macos tree (has Makefile, Daemon/compat, Linux/rtw89)}; LX=${2:?linux tree}; DRV=${3:?driver: ath10k ath11k ath12k mt7921 mt7925 rtw89}
W=$PWD; case "$W" in */scratch/b8-wifi*) ;; *) echo "refusing: run from .../scratch/b8-wifi or .../scratch/b8-wifi-<driver> (in $W)"; exit 2;; esac
[ -f "$RT/Makefile" ] && [ -f "$RT/Daemon/compat/include/generated/lkpi_config.h" ] && [ -d "$RT/Linux/rtw89" ] || { echo "$RT is not the rtw89-macos tree"; exit 2; }
WL=$LX/drivers/net/wireless
case "$DRV" in
  ath10k)               DIRS="$WL/ath/ath10k $WL/ath"; INC="-I$WL/ath/ath10k -I$WL/ath";;
  ath11k)               DIRS="$WL/ath/ath11k $WL/ath"; INC="-I$WL/ath/ath11k -I$WL/ath";;
  ath12k)               DIRS="$WL/ath/ath12k $WL/ath/ath12k/wifi7 $WL/ath"; INC="-I$WL/ath/ath12k -I$WL/ath/ath12k/wifi7 -I$WL/ath";;
  mt7921|mt7925)        DIRS="$WL/mediatek/mt76 $WL/mediatek/mt76/$DRV"; INC="-I$WL/mediatek/mt76 -I$WL/mediatek/mt76/$DRV";;
  rtw89)                DIRS="$RT/Linux/rtw89"; INC="-I$RT/Linux/rtw89"; LX_RTW=$WL/realtek/rtw89;;
  brcmfmac)             BR=$WL/broadcom/brcm80211   # PCIe parts (Macs): core + pcie + cfg80211 glue + the wcc vendor ops + brcmutil
                        DIRS="$BR/brcmfmac $BR/brcmfmac/wcc $BR/brcmutil"; INC="-I$BR/brcmfmac -I$BR/include -DCONFIG_BRCMFMAC_PCIE=1 -DCONFIG_BRCMFMAC_PROTO_MSGBUF=1 -DNMX_CENSUS_BRCMFMAC=1 -DCONFIG_DMI=1";;   # the Kconfig choices a PCIe-only build makes (msgbuf is the PCIe protocol)
  iwl-mvm|iwl-mld)      IW=$WL/intel/iwlwifi; GRP=${DRV#iwl-}   # one op mode per run (mvm: AX200/AX210/AX211 and older; mld: BE200); the shared core is counted in both
                        DIRS="$IW $IW/fw $IW/pcie $IW/pcie/gen1_2 $IW/cfg $IW/$GRP"; INC="-I$IW";;
  *) echo "unknown driver $DRV"; exit 2;;
esac
if [ "$DRV" = rtw89 ]; then
  # the port's own driver, every file, with the same flags: proves a change to the compat layer did not break what already built.
  # Linux/rtw89 is the Linux tag's driver unchanged; say how far that holds for the tree given.
  if [ -d "$LX_RTW" ]; then echo "rtw89 vs $LX_RTW: $(diff -rq "$LX_RTW" "$RT/Linux/rtw89" 2>/dev/null | grep -cE '\.(c|h)( |$)') .c/.h files differ or are missing on one side (0 = byte-identical to that Linux tag)"
  else echo "rtw89: no $LX_RTW in the given Linux tree, so the tag is not compared"; fi
fi
for d in $DIRS; do [ -d "$d" ] || { echo "no $d in the Linux tree (is it a full tree with drivers/net/wireless?)"; exit 2; }; done
# ath10k needs the census-side pre-include (tracepoint macros in Linux form, ether_addr_equal_64bits); see the file for why.
ERR_LIMIT=""; case "$DRV" in ath10k|ath11k|ath12k|brcmfmac|iwl-*) ERR_LIMIT=${ERR_LIMIT_ATH:-0};; esac   # clang stops at 20 errors per file by default, which hid the later causes in the big drivers; 0 = no limit
FIRST_INC=""; PRE_INCLUDE=""; case "$DRV" in ath10k|ath11k|ath12k|iwl-mvm|iwl-mld|brcmfmac) FIRST_INC="$(cd "$(dirname "$0")" && pwd)/wifi-overlay/ath10k/include"; PRE_INCLUDE=$(cd "$(dirname "$0")" && pwd)/wifi-overlay/ath10k/nmx_ath_pre.h;; esac
[ -z "$PRE_INCLUDE" ] || [ -f "$PRE_INCLUDE" ] || { echo "UNKNOWN: $PRE_INCLUDE missing"; exit 2; }
# iwlwifi: the files that would ship in place of the GPL-only ones (iwl-debug.h, iwl-devtrace*.h, mvm/rs.h) are mapped over the real paths
# (a quoted include resolves in the including file's own directory first, so -I cannot shadow them).
VFS=""; SHIPDIR="$(cd "$(dirname "$0")" && pwd)/wifi-overlay/iwl"
case "$DRV" in iwl-mvm|iwl-mld) [ -d "$SHIPDIR" ] || { echo "UNKNOWN: $SHIPDIR missing"; exit 2; }; VFS=$W/ship-overlay.yaml
  for rel in iwl-debug.h iwl-devtrace.h iwl-devtrace-data.h iwl-devtrace-io.h iwl-devtrace-iwlwifi.h iwl-devtrace-msg.h iwl-devtrace-ucode.h mvm/rs.h; do
    [ -f "$SHIPDIR/$rel" ] || { echo "UNKNOWN: replacement $rel missing"; exit 2; }; done
  python3 - "$IW" "$SHIPDIR" > "$VFS" <<'PYV'
import json,sys
iw,sd=sys.argv[1:3]
def ent(rels): return [{"name":r.split("/")[-1],"type":"file","external-contents":sd+"/"+r} for r in rels]
print(json.dumps({"version":0,"roots":[
 {"name":iw,"type":"directory","contents":ent(["iwl-debug.h","iwl-devtrace.h","iwl-devtrace-data.h","iwl-devtrace-io.h","iwl-devtrace-iwlwifi.h","iwl-devtrace-msg.h","iwl-devtrace-ucode.h"])},
 {"name":iw+"/mvm","type":"directory","contents":ent(["mvm/rs.h"])}]}))
PYV
  ;; esac
CC=/Library/Developer/CommandLineTools/usr/bin/clang; [ -x "$CC" ] || CC=$(xcrun --sdk macosx -f clang)
SDK=$(ls -d /Library/Developer/CommandLineTools/SDKs/MacOSX15*.sdk 2>/dev/null | head -1); [ -n "$SDK" ] || SDK=$(xcrun --sdk macosx --show-sdk-path)
RES=$($CC -print-resource-dir)
# iwlwifi needs struct members and one macro form that the shipped rtw89 daemon must not get (they change struct layouts / its objects). They are applied to a
# private copy of the compat headers here, for the census only; the real Intel port will need them (docs/iwlwifi-sizing.md lists each).
CMP=$RT/Daemon/compat
case "$DRV" in iwl-*)
  CMP=$W/compat-shadow; rm -rf "$CMP"; mkdir -p "$CMP"; cp -R "$RT/Daemon/compat/include" "$RT/Daemon/compat/vendor" "$CMP/"
  python3 - "$CMP/include/lkpi" <<'PYS' || { echo "UNKNOWN: could not apply the census-only header edits"; exit 3; }
import sys
d=sys.argv[1]+'/'
def edit(f,a,b):
    s=open(d+f).read()
    if b in s: return
    assert s.count(a)==1,(f,a); open(d+f,'w').write(s.replace(a,b))
edit('bits.h','#define roundup_pow_of_two(n) ((n) <= 1 ? 1UL : 1UL << fls64((u64)(n) - 1))','#define roundup_pow_of_two(n) ((n) <= 1 ? 1UL : 1UL << (64 - __builtin_clzll((unsigned long long)(n) - 1)))')
edit('pci.h','struct pci_bus {\n','struct pci_bus {\n\tstruct pci_bus *parent;\n')
edit('skb.h','struct sk_buff {\n','struct sk_buff {\n\tunsigned int csum;\n')
edit('device.h','\tstruct module *owner;\n\tconst struct bus_type *bus;\n};','\tstruct module *owner;\n\tconst struct bus_type *bus;\n\tvoid (*coredump)(struct device *dev);\n};')
PYS
  ;;
esac
# brcmfmac: a FullMAC driver owns a net_device. The members it reads and writes go into a private copy of lkpi/net.h (the shipped daemon's struct must not
# change); the function and constant declarations are in the overlay (lkpi/brcm_kapi.h). docs/brcmfmac-netdev-plan.md lists each member.
case "$DRV" in brcmfmac)
  CMP=$W/compat-shadow; rm -rf "$CMP"; mkdir -p "$CMP"; cp -R "$RT/Daemon/compat/include" "$RT/Daemon/compat/vendor" "$CMP/"
  python3 - "$CMP/include/lkpi" <<'PYS' || { echo "UNKNOWN: could not apply the census-only header edits"; exit 3; }
import sys
d=sys.argv[1]+'/'
def edit(f,a,b):
    s=open(d+f).read()
    if b in s: return
    assert s.count(a)==1,(f,a); open(d+f,'w').write(s.replace(a,b))
edit('device.h','\tstruct module *owner;\n\tconst struct bus_type *bus;\n};','\tstruct module *owner;\n\tconst struct bus_type *bus;\n\tvoid (*coredump)(struct device *dev);\n};')
edit('net.h','struct net_device {\n','''struct net_device_ops;
struct ethtool_ops;
struct wireless_dev;
struct net_device_stats { unsigned long rx_packets, tx_packets, rx_bytes, tx_bytes, rx_errors, tx_errors, rx_dropped, tx_dropped, multicast; };
struct net_device {
	const struct net_device_ops *netdev_ops;
	const struct ethtool_ops *ethtool_ops;
	struct wireless_dev *ieee80211_ptr;
	unsigned int flags;
	unsigned short type;
	unsigned short needed_headroom;
	unsigned char reg_state, name_assign_type, addr_assign_type;
	bool needs_free_netdev;
	void (*priv_destructor)(struct net_device *dev);
	const unsigned char *dev_addr;
	struct net_device_stats stats;
''')
PYS
  ;;
esac
STUBS=$W/stubs
if [ "${FINAL_ONLY:-0}" = 1 ]; then [ -d "$STUBS" ] || { echo "FINAL_ONLY needs $STUBS from an earlier run"; exit 2; }; mkdir -p census.d
else rm -rf "$STUBS" census.d; mkdir -p "$STUBS" census.d; fi
# the port layer's own compile line (Makefile LINUX_BASE), output replaced by -fsyntax-only, stub dir last on the path.
# $1 = source, $2... = extra flags. A 60 s alarm bounds every compile (macOS has no timeout).
cc_syntax() {
  local src=$1; shift
  local mode=(-fsyntax-only); [ -n "${NMX_OBJ:-}" ] && mode=(-c -o "$NMX_OBJ")   # NMX_OBJ set: compile an object (link census) instead of a syntax pass
  perl -e 'alarm 240; exec @ARGV' "$CC" -arch x86_64 -isysroot "$SDK" -mmacosx-version-min=15.0 -std=gnu11 -w -nostdinc \
    ${VFS:+-ivfsoverlay "$VFS"} ${FIRST_INC:+-I"$FIRST_INC"} -I"$CMP/include" -I"$CMP/vendor" "$@" \
    -isystem "$RES/include" -isystem "$SDK/usr/include" \
    -include "$CMP/include/generated/lkpi_config.h" ${PRE_INCLUDE:+-include "$PRE_INCLUDE"} ${ERR_LIMIT:+-ferror-limit=$ERR_LIMIT} "${mode[@]}" -isystem "$STUBS" "$src"
}
# controls. (1) a planted missing header must be counted. (2) the port's own rtw89 driver, with the real flags, must hit no missing
# header. (3) once stubbed, the planted header must stop being reported (the stub mechanism works).
printf '#include <linux/nmx_planted_missing.h>\n' > control-missing.c
c1=$(cc_syntax control-missing.c 2>&1 | grep -c "fatal error: 'linux/nmx_planted_missing.h' file not found")
c2=$(cc_syntax "$RT/Linux/rtw89/core.c" -I"$RT/Linux/rtw89" > control-rtw89.log 2>&1; grep -c "fatal error: .* file not found" control-rtw89.log)
mkdir -p "$STUBS/linux"; : > "$STUBS/linux/nmx_planted_missing.h"
c3=$(cc_syntax control-missing.c 2>&1 | grep -c "fatal error: .* file not found"); rm -f "$STUBS/linux/nmx_planted_missing.h"
echo "controls: planted header counted $c1 (want 1); rtw89 core.c with the port flags, file-not-found $c2 (want 0); planted header after stubbing, file-not-found $c3 (want 0)"
# (4) EHT capability values: a file that _Static_asserts spec values must compile, and one assertion of a known-wrong old value (CAP6 DUP_6GHZ 0x01) must FAIL
cat > control-eht.c <<'EOC'
#include <net/cfg80211.h>
_Static_assert(IEEE80211_EHT_PHY_CAP6_EHT_DUP_6GHZ_SUPP == 0x80, "cap6 dup 6ghz");
_Static_assert(IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_MASK == 0x78, "cap6 mcs15 mask");
_Static_assert(IEEE80211_EHT_PHY_CAP6_MAX_NUM_SUPP_EHT_LTF_MASK == 0x07, "cap6 ltf mask");
_Static_assert(IEEE80211_EHT_PHY_CAP4_PSR_SR_SUPP == 0x02, "cap4 psr");
_Static_assert(IEEE80211_EHT_PHY_CAP4_PART_BW_DL_MU_MIMO == 0x01, "cap4 part bw");
_Static_assert(IEEE80211_EHT_PHY_CAP4_EHT_MU_PPDU_4_EHT_LTF_08_GI == 0x08, "cap4 ltf 08 gi");
_Static_assert(IEEE80211_EHT_PHY_CAP4_POWER_BOOST_FACT_SUPP == 0x04, "cap4 power boost");
_Static_assert(IEEE80211_EHT_PHY_CAP0_SU_BEAMFORMEE == 0x40, "cap0 su bfee");
_Static_assert(IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_320MHZ == 0x40, "cap7 mu bfer 320");
_Static_assert(IEEE80211_EHT_MAC_CAP1_EHT_LINK_ADAPT_MASK == 0x30, "mac cap1 link adapt");
_Static_assert(IEEE80211_EHT_MCS_NSS_TX == 0xf0, "mcs nss tx");
_Static_assert(IEEE80211_EHT_PPE_THRES_RU_INDEX_BITMASK_MASK == 0x1f0, "ppe ru mask");
EOC
printf '#include <net/cfg80211.h>\n_Static_assert(IEEE80211_EHT_PHY_CAP6_EHT_DUP_6GHZ_SUPP == 0x01, "old wrong value");\n' > control-eht-bad.c
e1=$(cc_syntax control-eht.c 2>&1 | grep -c "error:"); e2=$(cc_syntax control-eht-bad.c 2>&1 | grep -c "static assertion failed\|static_assert failed")
echo "EHT value control: spec asserts, errors $e1 (want 0); old wrong value asserted, failures $e2 (want 1)"
if [ "$e1" != 0 ] || [ "$e2" != 1 ]; then echo "EHT value control failed: the compat capability values are wrong or the control cannot see them. stopping."; exit 3; fi
if [ "$c1" != 1 ] || [ "$c2" != 0 ] || [ "$c3" != 0 ]; then echo "control failed (see $W/control-rtw89.log); the census would read clean or wrong while blind. stopping."; head -12 control-rtw89.log; exit 3; fi
# mt7921/mt7925 (PCIe parts): the mt76 directory also holds the old-chip code (mt76x0/x2, hrtimer-based) and the USB, SDIO and SoC-WED
# front ends, none of which a PCIe mt7921e/mt7925e uses. Only the core, the connac/mt792x shared code and the chip dir's PCIe files are
# censused; FULL_DIR=1 takes every file. The files left out are printed with a reason, never silently dropped.
KEEP=""
case "$DRV" in mt7921|mt7925)
  KEEP="/mt76/(agg-rx|channel|debugfs|dma|eeprom|mac80211|mcu|mmio|pci|scan|trace|tx|util|wed|mt76_connac_mac|mt76_connac_mcu|mt76_connac3_mac|mt792x_(core|debugfs|dma|mac|trace))\\.c\$|/mt76/$DRV/(debugfs|init|mac|main|mcu|nan|pci|pci_mac|pci_mcu|regd)\\.c\$";;
esac
# ath10k (PCIe QCA6174/QCA9377): the ath10k directory also holds the AHB, SDIO, USB and SNOC (WCN3990 SoC, QMI) front ends; ath/*.c is the
# common layer (regd, key, DFS, hw tables, main). All of ath10k's PCI-path files are kept; the front ends are listed with a reason.
case "$DRV" in ath10k)
  KEEP="/ath/ath10k/(bmi|ce|core|debug|htc|htt|htt_rx|htt_tx|hw|mac|p2p|pci|swap|txrx|wmi-tlv|wmi)\\.c\$|/ath/(dfs_pattern_detector|dfs_pri_detector|hw|key|main|regd)\\.c\$"
esac
# iwlwifi (PCIe only): the shared core (iwl-*.c, fw/, pcie/, gen1_2/) plus the cfg/ chip tables and ONE op mode. mvm = AX200/AX201/AX210/AX211 and the
# 7000/8000/9000 parts; mld = BE200/BE201 and later (MLD firmware API). dvm (pre-2013 Centrino-N chips), iwlegacy (3945/4965), mei, tests, tracing, ACPI, EFI,
# debugfs, LEDs and wowlan (d3) are left out with reasons, printed below.
CORE_RE="/iwlwifi/iwl-(dbg-tlv|debug|drv|io|nvm-parse|nvm-utils|phy-db|trans|utils)\\.c\$|/iwlwifi/fw/(img|notif-wait|rs|dbg|dbg-old|pnvm|dump|regulatory|smem|init)\\.c\$|/iwlwifi/pcie/(ctxt-info|ctxt-info-v2|drv|utils)\\.c\$|/iwlwifi/pcie/gen1_2/(rx|tx|trans|trans-gen2|tx-gen2)\\.c\$"
case "$DRV" in
iwl-mvm) KEEP="$CORE_RE|/iwlwifi/fw/paging\\.c\$|/iwlwifi/cfg/(7000|8000|9000|22000|ax210|bz|sc|rf-jf|rf-hr|rf-gf)\\.c\$|/iwlwifi/mvm/(fw|mac80211|nvm|ops|phy-ctxt|mac-ctxt|utils|rx|rxmq|tx|binding|quota|sta|sf|scan|time-event|rs-fw|power|coex|tt|offloading|tdls|ftm-responder|ftm-initiator|rfi|mld-key|mld-mac|link|mld-sta|mld-mac80211|ptp|time-sync)\\.c\$";;
iwl-mld) KEEP="$CORE_RE|/iwlwifi/cfg/(bz|sc|dr|rf-fm|rf-wh|rf-pe)\\.c\$|/iwlwifi/mld/(mld|notif|mac80211|fw|power|iface|link|rx|mcc|session-protect|phy|scan|sta|tx|coex|tlc|agg|key|regulatory|ap|thermal|roc|stats|low_latency|mlo|ptp|time_sync|ftm-initiator|nan)\\.c\$";;
esac
# brcmfmac (Mac Wi-Fi): PCIe with the msgbuf protocol. Left out: the SDIO and USB front ends, the BCDC firmware-signalling protocol that only SDIO/USB use,
# and the Makefile-conditional files for CONFIG options the port lacks (BRCMDBG, tracing, OF, ACPI); cyw/ and bca/ vendor ops are other chip families.
case "$DRV" in brcmfmac)
  KEEP="/brcmfmac/(btcoex|cfg80211|chip|common|commonring|core|dmi|feature|firmware|flowring|fweh|fwil|fwvid|msgbuf|p2p|pcie|pno|proto|vendor|xtlv)\\.c\$|/brcmfmac/wcc/core\\.c\$|/brcmutil/(d11|utils)\\.c\$";;
esac
# ath11k (WCN6855 / QCNFA765) and ath12k (WCN7850; since 7.x its chip code lives in ath12k/wifi7/): PCIe + MHI only. The AHB/SoC front ends and the
# Makefile-conditional files that need a CONFIG the port does not have (tracing, CFR, ACPI) are left out with reasons. The ath/ common layer is
# included as for ath10k. EXTRA = the MHI host core and the QMI helpers, which the firmware handshake needs and which ath10k PCI did not: they are
# compiled with the driver but counted and listed separately, so their real cost shows.
EXTRA=""
case "$DRV" in
ath11k) KEEP="/ath/ath11k/(ce|core|dbring|debug|dp_rx|dp_tx|dp|fw|hal_rx|hal_tx|hal|htc|hw|mac|mhi|p2p|pci|pcic|peer|qmi|reg|wmi)\\.c\$|/ath/(dfs_pattern_detector|dfs_pri_detector|hw|key|main|regd)\\.c\$";;
ath12k) KEEP="/ath/ath12k/(ce|core|dbring|debug|dp_htt|dp_mon|dp_peer|dp_rx|dp_tx|dp|fw|hal|htc|mac|mhi|p2p|pci|peer|qmi|reg|wmi)\\.c\$|/ath12k/wifi7/(ce|core|dp_mon|dp_rx|dp_tx|dp|hal_qcc2072|hal_qcn9274|hal_rx|hal_tx|hal_wcn7850|hal|hw|mhi|pci|wmi)\\.c\$|/ath/(dfs_pattern_detector|dfs_pri_detector|hw|key|main|regd)\\.c\$";;
esac
case "$DRV" in ath11k|ath12k)
  EXTRA="drivers/bus/mhi/host/init.c drivers/bus/mhi/host/main.c drivers/bus/mhi/host/pm.c drivers/bus/mhi/host/boot.c drivers/soc/qcom/qmi_encdec.c drivers/soc/qcom/qmi_interface.c"
  for e in $EXTRA; do [ -f "$LX/$e" ] || { echo "UNKNOWN: extra source $e missing in $LX"; exit 2; }; done
  # the real Linux headers that are the MHI / QMI / QRTR interface itself (the port has none of them); everything else they include comes from the
  # port layer or is stubbed, so what is missing for them shows up as errors. -I order puts the port's own headers first.
  REALINC=$W/realinc; rm -rf "$REALINC"; mkdir -p "$REALINC"
  # "<name> <path under include/>": linux/qrtr.h only exists as include/uapi/linux/qrtr.h (the kernel build has include/uapi on its path)
  for pair in "linux/mhi.h linux/mhi.h" "linux/soc/qcom/qmi.h linux/soc/qcom/qmi.h" "linux/qrtr.h uapi/linux/qrtr.h"; do
    h=${pair%% *}; src=${pair##* }
    if [ -f "$LX/include/$src" ]; then mkdir -p "$REALINC/$(dirname "$h")"; ln -s "$LX/include/$src" "$REALINC/$h"; echo "real header linked: $h (include/$src)"
    else echo "real header not in the Linux tree: include/$src"; fi
  done
  INC="$INC -I$REALINC";;
esac
# brcmfmac: linux/platform_data/brcmfmac.h is the driver's own interface header (bus type enum, SDIO platform data); linked from the Linux tree like the MHI ones.
case "$DRV" in brcmfmac)
  REALINC=$W/realinc; rm -rf "$REALINC"; mkdir -p "$REALINC/linux/platform_data"
  [ -f "$LX/include/linux/platform_data/brcmfmac.h" ] || { echo "UNKNOWN: include/linux/platform_data/brcmfmac.h missing in $LX"; exit 2; }
  ln -s "$LX/include/linux/platform_data/brcmfmac.h" "$REALINC/linux/platform_data/brcmfmac.h"; echo "real header linked: linux/platform_data/brcmfmac.h"
  INC="$INC -I$REALINC";;
esac
[ "${FULL_DIR:-0}" = 1 ] && KEEP=""
all_sources() { for d in $DIRS; do find "$d" -maxdepth 1 -name '*.c'; done | grep -Ev "${EXCLUDE:-^$}" | sort; }
list_sources() { if [ -n "$KEEP" ]; then all_sources | grep -E "$KEEP"; else all_sources; fi; for e in $EXTRA; do echo "$LX/$e"; done; }
if [ -n "$KEEP" ]; then
  echo "left out of the $DRV list (FULL_DIR=1 takes them):"
  all_sources | grep -Ev "$KEEP" | while read -r f; do case "${f#$LX/}" in
    drivers/net/wireless/broadcom/*) case "${f##*/}" in
      sdio.c|bcmsdh.c) r="SDIO front end; the PCIe part has no SDIO";;
      usb.c) r="USB front end; the PCIe part has no USB";;
      bcdc.c|fwsignal.c) r="BCDC protocol (CONFIG_BRCMFMAC_PROTO_BCDC): used by the SDIO and USB buses only; PCIe uses msgbuf";;
      debug.c) r="built only with CONFIG_BRCMDBG";;
      tracepoint.c) r="built only with CONFIG_BRCM_TRACING (tracepoints)";;
      of.c) r="built only with CONFIG_OF (device tree); Macs have no device tree here";;
      acpi.c) r="built only with CONFIG_ACPI; the port has no ACPI";;
      core.c) case "$f" in */cyw/*) r="Cypress (cyw) vendor ops: other chip family, not a Mac chip";; */bca/*) r="Broadcom BCA vendor ops: router/set-top SoC family, not a Mac chip";; esac;;
      module.c) r="vendor-ops module glue (module_init of the cyw/bca/wcc loadable modules); the port links the wcc ops directly";;
      *) r=;;
    esac; [ -n "$r" ] || r="not in the PCIe list";;
    drivers/net/wireless/intel/iwlwifi/*) r=; case "${f##*/}" in
      acpi.c) r="built only with CONFIG_ACPI (Makefile: iwlwifi-\$(CONFIG_ACPI)); the port has no ACPI";;
      uefi.c) r="built only with CONFIG_EFI (Makefile: iwlwifi-\$(CONFIG_EFI)); the port has no EFI variable access";;
      debugfs*.c) r="built only with CONFIG_IWLWIFI_DEBUGFS";;
      led.c) r="built only with CONFIG_IWLWIFI_LEDS";;
      d3.c) r="built only with CONFIG_PM_SLEEP (WoWLAN / suspend offload); the port has no system sleep hooks";;
      vendor-cmd.c) r="built only with CONFIG_IWLMEI (Makefile: iwlmvm-$(CONFIG_IWLMEI) += vendor-cmd.o)";;
      1000.c|2000.c|5000.c|6000.c) r="DVM chips (Centrino-N 1000/2000/5000/6000 series, 2008-2013): their own op mode (dvm/), not in scope";;
      7000.c|8000.c|9000.c|22000.c|ax210.c|rf-jf.c|rf-hr.c|rf-gf.c) r="MVM-only chip table; the mld run covers the BE-class tables only";;
      dr.c|rf-fm.c|rf-wh.c|rf-pe.c) r="MLD-only chip table (BE-class); the mvm run covers AX-class only";;
      bz.c|sc.c) r="chip table";;
      rs.c) r="driver-side rate scaling for 7000/8000/9000 chips; AX200 and later scale rates in firmware (rs-fw.c). Left out on purpose, so the GPL-only rs.c is not shipped; mvm/rs.h is replaced by a stub";;
      module.c) r="mvm/tests: KUnit tests, built only with CONFIG_IWLWIFI_KUNIT_TESTS (tests/ in the Makefile)";;
      iwl-devtrace.c) r="built only with CONFIG_IWLWIFI_DEVICE_TRACING (tracepoints)";;
    esac; [ -n "$r" ] || r="not in the PCIe list";;
  *) case "${f##*/}" in
    mt76x02*|mt76x0*|mt76x2*) r="old chips (mt76x0/x2 family; its header needs struct hrtimer)";;
    coredump.c|debugfs*.c|spectral.c|testmode.c|thermal.c|wow.c) r="Makefile-conditional on a CONFIG the port does not define (DEV_COREDUMP, *_DEBUGFS / MAC80211_DEBUGFS, *_SPECTRAL, NL80211_TESTMODE, THERMAL, PM); the header supplies inline stubs without it, so compiling the file redefines them. FULL_DIR=1 takes it";;
    cfr.c) r="built only with CONFIG_ATH11K_CFR (channel frequency response, needs relayfs); not a default option";;
    acpi.c) r="built only with CONFIG_ACPI (ath12k-\$(CONFIG_ACPI)); the port has no ACPI";;
    leds.c) r="built only with CONFIG_ATH10K_LEDS (Linux Makefile: ath10k_core-\$(CONFIG_ATH10K_LEDS)); leds.h supplies inline stubs without it, so compiling it redefines ath10k_leds_*";;
    trace.c) r="built only with CONFIG_ATH10K_TRACING / ATH11K_TRACING / ATH12K_TRACING / ATH_TRACEPOINTS (Makefile conditional); it exports real tracepoint symbols";;
    debug.c) r="ath/debug.c: built only with CONFIG_ATH_DEBUG (ath.h supplies the inline ath_opmode_to_string without it); the driver's own debug.c is kept";;
    ahb.c) r="AHB (IPQ40xx SoC) front end; a PCIe card has none";;
    snoc.c|qmi*) r="SNOC/QMI front end (WCN3990 SoC); a PCIe card has none";;
    *usb*) r="USB front end; the PCIe part has no USB";;
    *sdio*) r="SDIO front end; the PCIe part has no SDIO";;
    mt792x_acpi_sar.c) r="built only with CONFIG_ACPI (Linux Makefile: mt792x-lib-\$(CONFIG_ACPI)); mt792x.h supplies inline stubs without it, so compiling it redefines mt792x_init_acpi_sar";;
    testmode.c) r="needs mt76_phy.test and mt76_dev.test_ops, which exist only with CONFIG_NL80211_TESTMODE (Linux Makefile: mt76-\$(CONFIG_NL80211_TESTMODE))";;
    npu.c) r="Airoha NPU offload, built only with CONFIG_MT76_NPU (router SoCs)";;
    *) r="not in the PCIe list";;
  esac;; esac; echo "  ${f#$LX/}: $r"; done
  case "$DRV" in iwl-*) printf '%s\n' "  drivers/net/wireless/intel/iwlwifi/dvm/*: DVM op mode for 1000/2000/5000/6000-series chips; not part of AX200/AX210/AX211/BE200" "  drivers/net/wireless/intel/iwlegacy/*: 3945/4965/4965AGN (2006-2010 Wi-Fi a/b/g/n parts, own driver); not fetched, not in scope" "  drivers/net/wireless/intel/iwlwifi/mei/*: built only with CONFIG_IWLMEI (Intel ME co-operation)" "  drivers/net/wireless/intel/iwlwifi/{mvm,mld}/tests, tests/: KUnit, built only with CONFIG_IWLWIFI_KUNIT_TESTS";; esac
  [ -n "$EXTRA" ] && printf '%s\n' "  drivers/bus/mhi/host/pci_generic.c: a generic modem MHI controller; ath11k/ath12k bring their own mhi.c controller" "  drivers/bus/mhi/host/debugfs.c: built only with CONFIG_MHI_BUS_DEBUG"
fi
[ -n "$EXTRA" ] && echo "extra files counted separately (MHI host core + QMI helpers): $EXTRA"
echo "driver $DRV, sources: $(list_sources | wc -l | tr -d ' ') files in: $DIRS"
[ "$(list_sources | wc -l | tr -d ' ')" -gt 0 ] || { echo "no sources found"; exit 2; }
if [ "${FINAL_ONLY:-0}" != 1 ]; then
list_sources > todo.txt; : > missing-all.txt; round=0
while [ $round -lt 10 ] && [ -s todo.txt ]; do
  round=$((round+1)); mkdir -p census.d/r$round; : > next.txt; new=0
  while read -r f; do
    b=$(echo "${f#$LX/}" | tr '/' '_')
    cc_syntax "$f" $INC > census.d/r$round/$b.log 2>&1
    h=$(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | sed -E "s/.*fatal error: '([^']*)'.*/\1/")
    if [ -n "$h" ]; then
      echo "$f" >> next.txt
      echo "r$round $h <- $(grep -m1 "fatal error: .* file not found" census.d/r$round/$b.log | cut -d: -f1) (from ${f#$LX/})" >> missing-all.txt
      if [ ! -e "$STUBS/$h" ]; then mkdir -p "$STUBS/$(dirname "$h")"; : > "$STUBS/$h"; new=$((new+1)); fi
    else rm -f census.d/r$round/$b.log; fi
  done < todo.txt
  echo "round $round: $(wc -l < next.txt | tr -d ' ') files still missing a header, $new new headers stubbed"
  mv next.txt todo.txt
  [ $new -eq 0 ] && break
done
[ -s todo.txt ] && echo "NOT CONVERGED after $round rounds: $(wc -l < todo.txt | tr -d ' ') files still failing; the list below is a floor"
echo "FULL missing header list (count of files whose first missing header it was, in the round found):"
awk '{print $2}' missing-all.txt | sort | uniq -c | sort -rn | head -150
# is each missing header a real Linux header that exists in the kernel tree (so it could be copied or shimmed), or a driver-private one?
echo "missing headers that exist in the Linux tree include/ (candidates to shim from the real header) vs not there:"
for h in $(awk '{print $2}' missing-all.txt | sort -u); do
  if [ -f "$LX/include/$h" ]; then echo "  in-tree   $h"; else echo "  NOT-in-tree $h"; fi
done | sort | head -200
echo "logs with the include chains: $W/census.d/r*/ ; every stub: find $STUBS -type f"
fi
# static cross-check, independent of the compiler: every <linux/..> <net/..> <asm/..> <uapi/..> include the driver names, and whether the port has it
echo "static include check (driver sources+headers; port = compat/include, compat/vendor, Linux/rtw89):"
for d in $DIRS; do find "$d" -maxdepth 1 \( -name '*.c' -o -name '*.h' \); done | xargs grep -hoE '^#[[:space:]]*include[[:space:]]*<(linux|net|asm|uapi|crypto|trace|soc|dt-bindings)/[^>]+>' 2>/dev/null \
  | sed -E 's/.*<([^>]+)>/\1/' | sort | uniq -c | sort -rn > includes-all.txt
tot=0; miss=0; : > includes-missing.txt
while read -r n h; do
  tot=$((tot+1))
  if [ ! -f "$RT/Daemon/compat/include/$h" ] && [ ! -f "$RT/Daemon/compat/vendor/$h" ] && [ ! -f "$RT/Linux/rtw89/$h" ]; then miss=$((miss+1)); echo "$n $h" >> includes-missing.txt; fi
done < includes-all.txt
echo "distinct kernel includes named: $tot, not in the port layer: $miss (list: $W/includes-missing.txt)"
head -40 includes-missing.txt
# final pass: every file with every stub in place; what else is wrong besides missing headers
list_sources > todo.txt
rm -rf census.d/final; mkdir -p census.d/final; : > final-errors.txt; clean=0; bad=0; total=0
while read -r f; do
  total=$((total+1)); b=$(echo "${f#$LX/}" | tr '/' '_')
  cc_syntax "$f" $INC > census.d/final/$b.log 2>&1
  if grep -qE ": error:|fatal error:" census.d/final/$b.log; then
    bad=$((bad+1)); grep -E ": error:|fatal error:" census.d/final/$b.log | sed -E "s#^[^ ]*: (fatal )?error: ##" | sort -u | sed "s#\$# [${f#$LX/}]#" >> final-errors.txt
  else clean=$((clean+1)); rm -f census.d/final/$b.log; fi
done < todo.txt
echo "FINAL PASS (all $total files, every stub in place): clean $clean, with errors $bad"
case "$DRV" in iwl-*)
  echo "groups (files, with errors): core $(grep -vcE "/iwlwifi/($GRP|cfg)/" todo.txt) files, $(sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort -u | grep -vcE "/($GRP|cfg)/") with errors; cfg/ chip tables $(grep -cE "/iwlwifi/cfg/" todo.txt), $(sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort -u | grep -cE "/cfg/") with errors; $GRP/ op mode $(grep -cE "/iwlwifi/$GRP/" todo.txt), $(sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort -u | grep -cE "/$GRP/") with errors"
  # licence, file by file: every .c/.h under the directories this run covers (core, fw incl. fw/api, pcie, cfg, the op mode). The only acceptable line is exactly
  # "GPL-2.0 OR BSD-3-Clause"; anything else, or no SPDX line in the first 8 lines, is a ship blocker. A check that cannot read a file says UNKNOWN, never ok.
  : > spdx.txt; : > spdx-out.txt; sp_out=0; sp_ok=0; sp_bad=0; sp_ship=0
  for dd in "$IW" "$IW/fw" "$IW/pcie" "$IW/cfg" "$IW/$GRP"; do
    if [ "$dd" = "$IW" ]; then fl=$(find "$dd" -maxdepth 1 -type f \( -name '*.c' -o -name '*.h' \)); else fl=$(find "$dd" -type f \( -name '*.c' -o -name '*.h' \)); fi
    for f in $fl; do
      rel=${f#$IW/}; if [ -f "$SHIPDIR/$rel" ]; then f=$SHIPDIR/$rel; sp_ship=$((sp_ship+1)); fi   # the file that would ship, not the Linux one
      # a .c that is not in the compiled list is left out (reason printed above) and is not shipped; testmode.h belongs to testmode.c (CONFIG_NL80211_TESTMODE), also left out
      case "$f" in *.c) grep -qxF "$f" todo.txt || { echo "$(head -8 "$f" | grep -m1 SPDX-License-Identifier | sed -E 's/.*Identifier:[[:space:]]*//')  ${f#$LX/}" >> spdx-out.txt; sp_out=$((sp_out+1)); continue; };; */mvm/testmode.h) echo "no SPDX line  ${f#$LX/}" >> spdx-out.txt; sp_out=$((sp_out+1)); continue;; esac
      [ -r "$f" ] || { echo "UNKNOWN (unreadable) ${f#$LX/}" >> spdx.txt; sp_bad=$((sp_bad+1)); continue; }
      l=$(head -8 "$f" | grep -m1 'SPDX-License-Identifier' | sed -E 's/.*SPDX-License-Identifier:[[:space:]]*//; s/[[:space:]]*(\*\/)?[[:space:]]*$//')
      if [ "$l" = "GPL-2.0 OR BSD-3-Clause" ] || { [ "$f" != "${f#$SHIPDIR/}" ] && [ "$l" = "BSD-3-Clause" ]; }; then sp_ok=$((sp_ok+1)); else sp_bad=$((sp_bad+1)); echo "${l:-NO SPDX LINE}  ${f#$LX/}" >> spdx.txt; fi
    done
  done
  # control: a planted file with a GPL-only line must be flagged by the same test
  printf '// SPDX-License-Identifier: GPL-2.0\n' > spdx-control.c; lc=$(head -8 spdx-control.c | grep -m1 'SPDX-License-Identifier' | sed -E 's/.*SPDX-License-Identifier:[[:space:]]*//'); [ "$lc" = "GPL-2.0 OR BSD-3-Clause" ] && echo "SPDX control FAILED: GPL-only line passed" || echo "SPDX control: planted GPL-2.0 line flagged (ok)"
  echo "SPDX per file (covered directories): dual-licence GPL-2.0 OR BSD-3-Clause, or our own BSD-3-Clause replacement, $sp_ok files (of which $sp_ship are NullMoth replacements that would ship; mvm/rs.c left out); SHIP BLOCKERS (anything else, in scope) $sp_bad files; LEFT OUT and not shipped (not compiled; includes any GPL-only ones): $sp_out files (spdx-out.txt); list: $W/spdx.txt"
  echo "in scope: $(grep -c "GPL" spdx.txt) GPL-only, $(grep -c "NO SPDX" spdx.txt) no-SPDX (left out and not shipped: $sp_out files incl. dvm cfg 1000/2000/5000/6000, tests/module.c, vendor-cmd.c, testmode.h, iwl-devtrace.c, mvm/rs.c)"
  sort spdx.txt | awk '{ $NF=""; print }' | sort | uniq -c | sort -rn | head -8
  head -40 spdx.txt;; esac
# brcmfmac: licence file by file over the covered directories; the only acceptable line is exactly "ISC" (brcm80211 is ISC, not GPL-compatible-only)
case "$DRV" in brcmfmac)
  : > spdx.txt; sp_ok=0; sp_bad=0
  for f in $(find "$BR/brcmfmac" "$BR/brcmutil" "$BR/include" -type f \( -name '*.c' -o -name '*.h' \) | sort); do
    l=$(head -8 "$f" | grep -m1 'SPDX-License-Identifier' | sed -E 's/.*SPDX-License-Identifier:[[:space:]]*//; s/[[:space:]]*(\*\/)?[[:space:]]*$//')
    if [ "$l" = "ISC" ]; then sp_ok=$((sp_ok+1)); else sp_bad=$((sp_bad+1)); echo "${l:-NO SPDX LINE}  ${f#$LX/}" >> spdx.txt; fi
  done
  printf '// SPDX-License-Identifier: GPL-2.0\n' > spdx-control.c; lc=$(head -8 spdx-control.c | grep -m1 'SPDX-License-Identifier' | sed -E 's/.*SPDX-License-Identifier:[[:space:]]*//'); [ "$lc" = "ISC" ] && echo "SPDX control FAILED: GPL-only line passed" || echo "SPDX control: planted GPL-2.0 line flagged (ok)"
  echo "SPDX per file (brcmfmac, brcmutil, include): ISC $sp_ok files; anything else $sp_bad files (all in the covered directories, compiled or not); list: $W/spdx.txt"; head -20 spdx.txt;; esac
if [ -n "$EXTRA" ]; then
  ex_tot=$(grep -cE "^$LX/drivers/(bus|soc)/" todo.txt); ex_bad=$(sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort -u | grep -cE "^drivers/(bus|soc)/")
  echo "  of which MHI host + QMI helpers: $ex_tot files, $ex_bad with errors; the driver and ath/ common: $((total-ex_tot)) files, $((bad-ex_bad)) with errors"
  sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort | uniq -c | grep -E "drivers/(bus|soc)/" | sed 's/^/  extras errors: /'
fi
echo "top 40 error messages (files hit, message). Empty stubs hide real types, so 'unknown type name' / 'undeclared' lines are what the port layer must supply:"
sed -E 's/ \[[^]]*\]$//' final-errors.txt | sort | uniq -c | sort -rn | head -40 | cut -c1-200
echo "files with the most distinct errors:"
sed -E 's/^.* \[([^]]*)\]$/\1/' final-errors.txt | sort | uniq -c | sort -rn | head -10
cc_syntax "$RT/Linux/rtw89/core.c" -I"$RT/Linux/rtw89" > control-rtw89-final.log 2>&1
echo "rtw89 control with stubs, error lines: $(grep -cE ': error:|fatal error:' control-rtw89-final.log) (want 0)"
echo "logs: $W/census.d/final/ ; list: $W/final-errors.txt"
# OBJ_OUT=<dir>: also compile every source of the driver to an object (same flags, stubs in place) for wifi-link-census.sh. Names are the path under
# the Linux tree with / as _, so mt76/mcu.c and mt7925/mcu.c do not collide.
if [ -n "${OBJ_OUT:-}" ]; then
  mkdir -p "$OBJ_OUT"; rm -f "$OBJ_OUT"/*.o; oc=0; ob=0
  while read -r f; do
    o="$OBJ_OUT/$(echo "${f#$LX/}" | tr '/' '_' | sed 's/\.c$/.o/')"
    if NMX_OBJ=$o cc_syntax "$f" $INC > "census.d/obj-$(basename "$o").log" 2>&1; then oc=$((oc+1)); else ob=$((ob+1)); rm -f "$o"; fi
  done < todo.txt
  echo "objects: $oc compiled, $ob failed -> $OBJ_OUT"
fi
