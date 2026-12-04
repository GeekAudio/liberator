#!/bin/bash
# Regenerate docs/rtw89-compat-ath-wifi.patch: the port-layer header additions the ath10k/11k/12k censuses found, as a diff against the
# rtw89-macos tree given. The new headers are the census overlay's own files (wifi-overlay/ath10k/include), so the overlay and the patch
# cannot drift; the edits to existing headers are listed here. Applies with `git apply` from the rtw89-macos root.
#
# Licence guard (refuses to write the patch otherwise): every added line must be free of GPL or kernel-author text; an
# added SPDX line may only be BSD-3-Clause; an added Copyright / (C) line must name NullMoth Systems; and no line of an existing rtw89 file's
# licence header (SPDX, Copyright, Licence) may be removed or changed. A new header whose destination already exists is APPENDED to it (the
# text after its own comment block), never copied over it, so an existing file keeps its header. `--selftest` plants a GPL file, a foreign
# Copyright line and a removed header line and requires each to be refused, then requires a clean patch to pass.
set -eu
guard() {   # guard <patch file>: prints each violation, returns 1 if any
python3 - "$1" <<'PY'
import re,sys
bad=[]
for n,l in enumerate(open(sys.argv[1],errors='replace').read().split('\n'),1):
    if l.startswith('+++') or l.startswith('---'): continue
    if l.startswith('+'):
        t=l[1:]
        m=re.search(r'SPDX-License-Identifier:\s*(\S+)',t)
        if m and m.group(1)!='BSD-3-Clause': bad.append((n,'added SPDX is not BSD-3-Clause',l))
        if re.search(r'\bGPL|General[ ]Public[ ]License|torvalds|kernel\.org|Sasha|Linus',t): bad.append((n,'added GPL / kernel-author text',l))
        if re.search(r'Copyright|\([cC]\)\s*(19|20)\d\d',t) and 'NullMoth Systems' not in t: bad.append((n,'added copyright line not NullMoth Systems',l))
    elif l.startswith('-') and re.search(r'SPDX-License-Identifier|Copyright|Licen[cs]e',l[1:]):
        bad.append((n,'removed or changed an existing licence/copyright line',l))
for n,why,l in bad: print('REFUSED line %d: %s: %s'%(n,why,l[:100]))
sys.exit(1 if bad else 0)
PY
}
if [ "${1:-}" = --selftest ]; then
  D=$(mktemp -d); trap 'rm -rf "$D"' EXIT; ok=1
  printf '+++ b/x.h\n+/* SPDX-License-Identifier: %s */\n' "G""PL-2.0" > "$D/gpl.patch"   # built from pieces so a text search of this script finds no licence line
  printf '+++ b/x.h\n+ * (C) 2012  Someone Else\n' > "$D/c.patch"
  printf '+++ b/x.h\n- * SPDX-License-Identifier: BSD-3-Clause\n+ * SPDX-License-Identifier: BSD-3-Clause\n' > "$D/rm.patch"
  printf '+++ b/x.h\n+ * Copyright (c) 2026 NullMoth Systems. All rights reserved.\n+ * SPDX-License-Identifier: BSD-3-Clause\n+int x;\n' > "$D/clean.patch"
  for f in gpl c rm; do if guard "$D/$f.patch" > /dev/null; then echo "selftest FAIL: $f.patch was not refused"; ok=0; else echo "selftest ok: $f.patch refused"; fi; done
  if guard "$D/clean.patch" > /dev/null; then echo "selftest ok: clean.patch passes"; else echo "selftest FAIL: clean.patch refused"; ok=0; fi
  [ $ok = 1 ] && echo "selftest: all arms pass" && exit 0; exit 1
fi
RT=$(cd "${1:?rtw89-macos git tree}" && pwd); OUT=${2:?patch file to write}; case "$OUT" in /*) ;; *) OUT=$PWD/$OUT;; esac   # absolute: the script changes directory
H=$(cd "$(dirname "$0")" && pwd); OV=$H/wifi-overlay/ath10k/include
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git clone -q --shared "$RT" "$T/t"; cd "$T/t"
python3 - <<'PY'
C='Daemon/compat/include/'; V='Daemon/compat/vendor/'
def edit(p,a,b,root=None):
    # idempotent: an edit whose result is already in the file (or whose marker the file already carries) is skipped, so the script can be run
    # again on a tree that already has an earlier version of this patch
    f=(root or C)+p; s=open(f).read()
    if b in s: return
    assert s.count(a)==1,(p,a); open(f,'w').write(s.replace(a,b))
def after(p,line,new,root=V):
    f=root+p; s=open(f).read()
    if new in s: return
    assert s.count(line)==1,(p,line); open(f,'w').write(s.replace(line,line+new))
edit('lkpi/bits.h','#define __cpu_to_be16 cpu_to_be16\n','#define __cpu_to_le64 cpu_to_le64\n#define __le64_to_cpu le64_to_cpu\n#define __cpu_to_be16 cpu_to_be16\n#define __cpu_to_be32 cpu_to_be32\n#define __cpu_to_be64 cpu_to_be64\n')
edit('lkpi/bits.h','#define __be16_to_cpu be16_to_cpu\n','#define __be16_to_cpu be16_to_cpu\n#define __be32_to_cpu be32_to_cpu\n#define __be64_to_cpu be64_to_cpu\n')
edit('lkpi/errno.h','#define ERESTARTSYS 512\n','/* Linux errno names with no FreeBSD number: placed above the FreeBSD range */\n#define ECOMM 1070\n#define ELNRNG 1048\n#define ENOMEDIUM 1123\n#define ETOOSMALL 1525\n#define ERESTARTSYS 512\n')
edit('lkpi/device.h','enum lkpi_param_type { LKPI_PARAM_bool, LKPI_PARAM_uint, LKPI_PARAM_int, LKPI_PARAM_ushort, LKPI_PARAM_charp };','enum lkpi_param_type { LKPI_PARAM_bool, LKPI_PARAM_uint, LKPI_PARAM_int, LKPI_PARAM_ushort, LKPI_PARAM_charp, LKPI_PARAM_ulong };\n/* `bool` is macro-expanded to _Bool before it is pasted onto LKPI_PARAM_ */\n#define LKPI_PARAM__Bool LKPI_PARAM_bool\n#define LKPI_PARAM_ULONG_ENUM 1')
edit('lkpi/pci.h','#define PCI_VENDOR_ID_MEDIATEK 0x14c3\n','#define PCI_VENDOR_ID_MEDIATEK 0x14c3\n#define PCI_VENDOR_ID_ATHEROS 0x168c\n#define PCI_VENDOR_ID_UBIQUITI 0x0777\n#define PCI_VENDOR_ID_QCOM 0x17cb\n')
edit('lkpi/ctype.h','#ifndef isdigit\n','#ifndef isprint\nstatic inline int isprint(int c) { return c >= 0x20 && c < 0x7f; }\n#endif\n#ifndef isascii\nstatic inline int isascii(int c) { return (unsigned)c < 0x80u; }\n#endif\n#ifndef isdigit\n')
u=open(C+'linux/uuid.h').read()
if 'UUID_STRING_LEN' not in u: open(C+'linux/uuid.h','a').write('#define UUID_STRING_LEN 36\n')

# mac80211 / cfg80211 / pci members and constants the Qualcomm drivers use (802.11 table values; struct members as in the Linux API)
after('net/cfg80211.h','\tuint8_t\t\t\t\t\the_ru_alloc;\n','\tuint8_t\t\t\t\t\teht_ru_alloc;\n')
after('net/cfg80211.h','struct ieee80211_reg_rule {\n','\tint8_t\tpsd;\n')
after('net/cfg80211.h','struct linuxkpi_ieee80211_channel {\n','\tint8_t\t\t\t\t\tpsd;\n')
after('net/cfg80211.h','\tWIPHY_FLAG_DISABLE_WEXT\t\t\t= BIT(17),\n','\tWIPHY_FLAG_NOTIFY_REGDOM_BY_DRIVER\t= BIT(18),\n')
after('net/mac80211.h','struct ieee80211_bss_conf {\n','\tstruct ieee80211_bss_conf\t\t*tx_bss_conf;\n\tuint8_t\t\t\t\t\tpwr_reduction;\n')
after('linux/ieee80211.h','\tWLAN_ACTION_ADDBA_REQ\t\t= 0,\n','\tWLAN_ACTION_ADDBA_RESP\t\t= 1,\n')
after('linux/ieee80211.h','\tWLAN_CATEGORY_BACK\t\t= 3,\n','\tWLAN_CATEGORY_RADIO_MEASUREMENT\t= 5,\n')
after('linux/ieee80211.h','\tWLAN_EID_MULTI_BSSID_IDX\t\t= 85,\n','\tWLAN_EID_NON_TX_BSSID_CAP\t\t= 83,\n')
after('linux/ieee80211.h','#define\tWLAN_EXT_CAPA11_EMA_SUPPORT\t\t\t\t0x00\t/* XXX TODO FIXME */\n','#define\tWLAN_EXT_CAPA11_BCN_PROTECT\t\t\t\tBIT(84 % 8)\n')
edit('lkpi/pci.h','struct pci_dev {\n','struct pci_dev {\n\tu8 msi_cap;\n')
after('linux/ieee80211.h','enum ieee80211_sa_query {\n\tWLAN_ACTION_SA_QUERY_RESPONSE\t= 1,\n};\n','\n/* 802.11-2020, Table 9-98-Radio Measurement action field values */\nenum ieee80211_radio_measurement_actioncode {\n\tWLAN_RM_ACTION_RADIO_MEASUREMENT_REQUEST\t= 0,\n\tWLAN_RM_ACTION_RADIO_MEASUREMENT_REPORT\t= 1,\n\tWLAN_RM_ACTION_LINK_MEASUREMENT_REQUEST\t= 2,\n\tWLAN_RM_ACTION_LINK_MEASUREMENT_REPORT\t= 3,\n};\n')

# device model members the MHI bus code touches, EHT / MLO members, FILS templates with a link id (mac80211 API of the 7.x series)
edit('lkpi/device.h','struct device_driver {\n\tconst char *name;\n\tconst struct dev_pm_ops *pm;\n};','struct module;\nstruct bus_type;\nstruct device_type;\nstruct kobject { const char *name; };\nstruct device_driver {\n\tconst char *name;\n\tconst struct dev_pm_ops *pm;\n\tstruct module *owner;\n\tconst struct bus_type *bus;\n};')
edit('lkpi/device.h','\tvoid *platform_data;\n};','\tvoid *platform_data;\n\tstruct kobject kobj;\n\tconst struct bus_type *bus;\n\tconst struct device_type *type;\n\tvoid (*release)(struct device *dev);\n};')
after('net/cfg80211.h','struct wireless_dev {\n','\tbool\t\t\t\t\tuse_4addr;\n')
edit('net/cfg80211.h','struct station_info {\n','/* per-link station statistics (the members the Qualcomm drivers fill) */\nstruct link_station_info {\n\tuint64_t\t\t\t\t\tfilled;\t\t/* enum nl80211_sta_info */\n\tuint64_t\t\t\t\t\trx_duration;\n\tuint64_t\t\t\t\t\ttx_duration;\n\tstruct rate_info\t\t\ttxrate;\n\tstruct rate_info\t\t\trxrate;\n\tint8_t\t\t\t\t\tsignal;\n\tint8_t\t\t\t\t\tsignal_avg;\n\tuint32_t\t\t\t\ttx_retries;\n\tuint32_t\t\t\t\ttx_failed;\n};\n\nstruct station_info {\n',root=V)
after('net/mac80211.h','\tvoid (*sta_statistics)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_sta *, struct station_info *);\n','\tvoid (*link_sta_statistics)(struct ieee80211_hw *, struct ieee80211_vif *, struct ieee80211_link_sta *, struct link_station_info *);\n')
after('net/mac80211.h','struct ieee80211_sta {\n','\tuint16_t\t\t\t\t\teml_cap;\n')
after('net/mac80211.h','struct ieee80211_bss_conf {\n','\tbool\t\t\t\t\teht_80mhz_full_bw_ul_mumimo;\n\tbool\t\t\t\t\teht_disable_mcs15;\n')
after('net/mac80211.h','\tIEEE80211_OFFLOAD_DECAP_ENABLED,\n','\tIEEE80211_OFFLOAD_ENCAP_MCAST,\n')
after('net/mac80211.h','\tIEEE80211_HW_DISALLOW_PUNCTURING,\n','\tIEEE80211_HW_MLO_MCAST_MULTI_LINK_TX,\n')
edit('net/mac80211.h','ieee80211_get_fils_discovery_tmpl(struct ieee80211_hw *hw,\n    struct ieee80211_vif *vif)','ieee80211_get_fils_discovery_tmpl(struct ieee80211_hw *hw,\n    struct ieee80211_vif *vif, unsigned int link_id)',root=V)
edit('net/mac80211.h','ieee80211_get_unsol_bcast_probe_resp_tmpl(struct ieee80211_hw *hw,\n    struct ieee80211_vif *vif)','ieee80211_get_unsol_bcast_probe_resp_tmpl(struct ieee80211_hw *hw,\n    struct ieee80211_vif *vif, unsigned int link_id)',root=V)
after('linux/ieee80211.h','#define\tIEEE80211_TPE_MAX_IE_NUM\t\t8\n','#define\tIEEE80211_TPE_EIRP_ENTRIES_320MHZ\t5\n#define\tIEEE80211_TPE_PSD_ENTRIES_320MHZ\t16\n')
after('net/cfg80211.h','#define\tIEEE80211_EHT_PHY_CAP4_EHT_MU_PPDU_4_EHT_LTF_08_GI\t0x01\n','#define\tIEEE80211_EHT_PHY_CAP4_PSR_SR_SUPP\t\t\t0x02\n')
after('net/cfg80211.h','#define\tIEEE80211_EHT_PHY_CAP6_EHT_DUP_6GHZ_SUPP\t\t0x01\n','#define\tIEEE80211_EHT_PHY_CAP6_MCS15_SUPP_320MHZ\t\t0x40\n#define\tIEEE80211_EHT_OPER_MCS15_DISABLE\t\t\t0x40\n')
RT='/* EHT radiotap fields the monitor path fills (radiotap.org "EHT"); the enums are the value types the drivers declare locals with */\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_DISREGARD_O\t\t0x00000100\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_DISREGARD_S\t\t0x00000200\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_CRC1\t\t\t0x00002000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_TAIL1\t\t\t0x00004000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_CRC2_O\t\t\t0x00008000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_TAIL2_O\t\t\t0x00010000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_ENCODING_BLOCK_CRC_M\t0x00100000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_ENCODING_BLOCK_TAIL_M\t0x00200000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_RU_MRU_SIZE_OM\t\t0x00400000\n#define\tIEEE80211_RADIOTAP_EHT_KNOWN_RU_MRU_INDEX_OM\t\t0x00800000\n#define\tIEEE80211_RADIOTAP_EHT_DATA0_DISREGARD_S\t\t0x000c0000\n#define\tIEEE80211_RADIOTAP_EHT_DATA0_DISREGARD_O\t\t0x003c0000\n#define\tIEEE80211_RADIOTAP_EHT_DATA0_CRC1_O\t\t\t0x03c00000\n#define\tIEEE80211_RADIOTAP_EHT_DATA0_TAIL1_O\t\t\t0xfc000000\n#define\tIEEE80211_RADIOTAP_EHT_DATA1_RU_SIZE\t\t\t0x0000001f\n#define\tIEEE80211_RADIOTAP_EHT_DATA1_RU_INDEX\t\t\t0x00001fe0\n#define\tIEEE80211_RADIOTAP_EHT_USER_INFO_SPATIAL_CONFIG_KNOWN_M\t0x00000040\n#define\tIEEE80211_RADIOTAP_EHT_USER_INFO_SPATIAL_CONFIG_M\t0x3f000000\nenum ieee80211_radiotap_eht_data { IEEE80211_RADIOTAP_EHT_DATA_ANY = 0 };\nenum ieee80211_radiotap_eht_usig_mu { IEEE80211_RADIOTAP_EHT_USIG_MU_ANY = 0 };\nenum ieee80211_radiotap_eht_usig_tb { IEEE80211_RADIOTAP_EHT_USIG_TB_ANY = 0 };\n\n'
edit('net80211/ieee80211_radiotap.h','#endif /* !_NET80211_IEEE80211_RADIOTAP_H_ */\n',RT+'#endif /* !_NET80211_IEEE80211_RADIOTAP_H_ */\n',root=V)

EHTFIX='/* every EHT capability bit, mask and field value, set to the 802.11be positions (Linux 7.3 values; bit positions are spec facts) */\n#undef IEEE80211_EHT_MCS_NSS_RX\n#define IEEE80211_EHT_MCS_NSS_RX 0x0f\n#undef IEEE80211_EHT_MCS_NSS_TX\n#define IEEE80211_EHT_MCS_NSS_TX 0xf0\n#undef IEEE80211_EHT_MAC_CAP0_EPCS_PRIO_ACCESS\n#define IEEE80211_EHT_MAC_CAP0_EPCS_PRIO_ACCESS 0x01\n#undef IEEE80211_EHT_MAC_CAP0_OM_CONTROL\n#define IEEE80211_EHT_MAC_CAP0_OM_CONTROL 0x02\n#undef IEEE80211_EHT_MAC_CAP0_TRIG_TXOP_SHARING_MODE1\n#define IEEE80211_EHT_MAC_CAP0_TRIG_TXOP_SHARING_MODE1 0x04\n#undef IEEE80211_EHT_MAC_CAP0_TRIG_TXOP_SHARING_MODE2\n#define IEEE80211_EHT_MAC_CAP0_TRIG_TXOP_SHARING_MODE2 0x08\n#undef IEEE80211_EHT_MAC_CAP0_RESTRICTED_TWT\n#define IEEE80211_EHT_MAC_CAP0_RESTRICTED_TWT 0x10\n#undef IEEE80211_EHT_MAC_CAP0_SCS_TRAFFIC_DESC\n#define IEEE80211_EHT_MAC_CAP0_SCS_TRAFFIC_DESC 0x20\n#undef IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_MASK\n#define IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_MASK 0xc0\n#undef IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_3895\n#define IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_3895 0\n#undef IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_7991\n#define IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_7991 1\n#undef IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_11454\n#define IEEE80211_EHT_MAC_CAP0_MAX_MPDU_LEN_11454 2\n#undef IEEE80211_EHT_MAC_CAP1_MAX_AMPDU_LEN_MASK\n#define IEEE80211_EHT_MAC_CAP1_MAX_AMPDU_LEN_MASK 0x01\n#undef IEEE80211_EHT_MAC_CAP1_EHT_TRS\n#define IEEE80211_EHT_MAC_CAP1_EHT_TRS 0x02\n#undef IEEE80211_EHT_MAC_CAP1_TXOP_RET\n#define IEEE80211_EHT_MAC_CAP1_TXOP_RET 0x04\n#undef IEEE80211_EHT_MAC_CAP1_TWO_BQRS\n#define IEEE80211_EHT_MAC_CAP1_TWO_BQRS 0x08\n#undef IEEE80211_EHT_MAC_CAP1_EHT_LINK_ADAPT_MASK\n#define IEEE80211_EHT_MAC_CAP1_EHT_LINK_ADAPT_MASK 0x30\n#undef IEEE80211_EHT_MAC_CAP1_UNSOL_EPCS_PRIO_ACCESS\n#define IEEE80211_EHT_MAC_CAP1_UNSOL_EPCS_PRIO_ACCESS 0x40\n#undef IEEE80211_EHT_PHY_CAP0_320MHZ_IN_6GHZ\n#define IEEE80211_EHT_PHY_CAP0_320MHZ_IN_6GHZ 0x02\n#undef IEEE80211_EHT_PHY_CAP0_242_TONE_RU_GT20MHZ\n#define IEEE80211_EHT_PHY_CAP0_242_TONE_RU_GT20MHZ 0x04\n#undef IEEE80211_EHT_PHY_CAP0_NDP_4_EHT_LFT_32_GI\n#define IEEE80211_EHT_PHY_CAP0_NDP_4_EHT_LFT_32_GI 0x08\n#undef IEEE80211_EHT_PHY_CAP0_PARTIAL_BW_UL_MU_MIMO\n#define IEEE80211_EHT_PHY_CAP0_PARTIAL_BW_UL_MU_MIMO 0x10\n#undef IEEE80211_EHT_PHY_CAP0_SU_BEAMFORMER\n#define IEEE80211_EHT_PHY_CAP0_SU_BEAMFORMER 0x20\n#undef IEEE80211_EHT_PHY_CAP0_SU_BEAMFORMEE\n#define IEEE80211_EHT_PHY_CAP0_SU_BEAMFORMEE 0x40\n#undef IEEE80211_EHT_PHY_CAP0_BEAMFORMEE_SS_80MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP0_BEAMFORMEE_SS_80MHZ_MASK 0x80\n#undef IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_80MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_80MHZ_MASK 0x03\n#undef IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_160MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_160MHZ_MASK 0x1c\n#undef IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_320MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP1_BEAMFORMEE_SS_320MHZ_MASK 0xe0\n#undef IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_80MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_80MHZ_MASK 0x07\n#undef IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_160MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_160MHZ_MASK 0x38\n#undef IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_320MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP2_SOUNDING_DIM_320MHZ_MASK 0xc0\n#undef IEEE80211_EHT_PHY_CAP3_SOUNDING_DIM_320MHZ_MASK\n#define IEEE80211_EHT_PHY_CAP3_SOUNDING_DIM_320MHZ_MASK 0x01\n#undef IEEE80211_EHT_PHY_CAP3_NG_16_SU_FEEDBACK\n#define IEEE80211_EHT_PHY_CAP3_NG_16_SU_FEEDBACK 0x02\n#undef IEEE80211_EHT_PHY_CAP3_NG_16_MU_FEEDBACK\n#define IEEE80211_EHT_PHY_CAP3_NG_16_MU_FEEDBACK 0x04\n#undef IEEE80211_EHT_PHY_CAP3_CODEBOOK_4_2_SU_FDBK\n#define IEEE80211_EHT_PHY_CAP3_CODEBOOK_4_2_SU_FDBK 0x08\n#undef IEEE80211_EHT_PHY_CAP3_CODEBOOK_7_5_MU_FDBK\n#define IEEE80211_EHT_PHY_CAP3_CODEBOOK_7_5_MU_FDBK 0x10\n#undef IEEE80211_EHT_PHY_CAP3_TRIG_SU_BF_FDBK\n#define IEEE80211_EHT_PHY_CAP3_TRIG_SU_BF_FDBK 0x20\n#undef IEEE80211_EHT_PHY_CAP3_TRIG_MU_BF_PART_BW_FDBK\n#define IEEE80211_EHT_PHY_CAP3_TRIG_MU_BF_PART_BW_FDBK 0x40\n#undef IEEE80211_EHT_PHY_CAP3_TRIG_CQI_FDBK\n#define IEEE80211_EHT_PHY_CAP3_TRIG_CQI_FDBK 0x80\n#undef IEEE80211_EHT_PHY_CAP4_PART_BW_DL_MU_MIMO\n#define IEEE80211_EHT_PHY_CAP4_PART_BW_DL_MU_MIMO 0x01\n#undef IEEE80211_EHT_PHY_CAP4_PSR_SR_SUPP\n#define IEEE80211_EHT_PHY_CAP4_PSR_SR_SUPP 0x02\n#undef IEEE80211_EHT_PHY_CAP4_POWER_BOOST_FACT_SUPP\n#define IEEE80211_EHT_PHY_CAP4_POWER_BOOST_FACT_SUPP 0x04\n#undef IEEE80211_EHT_PHY_CAP4_EHT_MU_PPDU_4_EHT_LTF_08_GI\n#define IEEE80211_EHT_PHY_CAP4_EHT_MU_PPDU_4_EHT_LTF_08_GI 0x08\n#undef IEEE80211_EHT_PHY_CAP4_MAX_NC_MASK\n#define IEEE80211_EHT_PHY_CAP4_MAX_NC_MASK 0xf0\n#undef IEEE80211_EHT_PHY_CAP5_NON_TRIG_CQI_FEEDBACK\n#define IEEE80211_EHT_PHY_CAP5_NON_TRIG_CQI_FEEDBACK 0x01\n#undef IEEE80211_EHT_PHY_CAP5_TX_LESS_242_TONE_RU_SUPP\n#define IEEE80211_EHT_PHY_CAP5_TX_LESS_242_TONE_RU_SUPP 0x02\n#undef IEEE80211_EHT_PHY_CAP5_RX_LESS_242_TONE_RU_SUPP\n#define IEEE80211_EHT_PHY_CAP5_RX_LESS_242_TONE_RU_SUPP 0x04\n#undef IEEE80211_EHT_PHY_CAP5_PPE_THRESHOLD_PRESENT\n#define IEEE80211_EHT_PHY_CAP5_PPE_THRESHOLD_PRESENT 0x08\n#undef IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_MASK\n#define IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_MASK 0x30\n#undef IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_0US\n#define IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_0US 0\n#undef IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_8US\n#define IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_8US 1\n#undef IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_16US\n#define IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_16US 2\n#undef IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_20US\n#define IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_20US 3\n#undef IEEE80211_EHT_PHY_CAP5_MAX_NUM_SUPP_EHT_LTF_MASK\n#define IEEE80211_EHT_PHY_CAP5_MAX_NUM_SUPP_EHT_LTF_MASK 0xc0\n#undef IEEE80211_EHT_PHY_CAP5_SUPP_EXTRA_EHT_LTF\n#define IEEE80211_EHT_PHY_CAP5_SUPP_EXTRA_EHT_LTF 0x40\n#undef IEEE80211_EHT_PHY_CAP6_MAX_NUM_SUPP_EHT_LTF_MASK\n#define IEEE80211_EHT_PHY_CAP6_MAX_NUM_SUPP_EHT_LTF_MASK 0x07\n#undef IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_80MHZ\n#define IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_80MHZ 0x10\n#undef IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_160MHZ\n#define IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_160MHZ 0x20\n#undef IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_320MHZ\n#define IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_320MHZ 0x40\n#undef IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_MASK\n#define IEEE80211_EHT_PHY_CAP6_MCS15_SUPP_MASK 0x78\n#undef IEEE80211_EHT_PHY_CAP6_EHT_DUP_6GHZ_SUPP\n#define IEEE80211_EHT_PHY_CAP6_EHT_DUP_6GHZ_SUPP 0x80\n#undef IEEE80211_EHT_PHY_CAP7_20MHZ_STA_RX_NDP_WIDER_BW\n#define IEEE80211_EHT_PHY_CAP7_20MHZ_STA_RX_NDP_WIDER_BW 0x01\n#undef IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_80MHZ\n#define IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_80MHZ 0x02\n#undef IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_160MHZ\n#define IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_160MHZ 0x04\n#undef IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_320MHZ\n#define IEEE80211_EHT_PHY_CAP7_NON_OFDMA_UL_MU_MIMO_320MHZ 0x08\n#undef IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_80MHZ\n#define IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_80MHZ 0x10\n#undef IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_160MHZ\n#define IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_160MHZ 0x20\n#undef IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_320MHZ\n#define IEEE80211_EHT_PHY_CAP7_MU_BEAMFORMER_320MHZ 0x40\n#undef IEEE80211_EHT_PHY_CAP7_TB_SOUNDING_FDBK_RATE_LIMIT\n#define IEEE80211_EHT_PHY_CAP7_TB_SOUNDING_FDBK_RATE_LIMIT 0x80\n#undef IEEE80211_EHT_PHY_CAP8_RX_1024QAM_WIDER_BW_DL_OFDMA\n#define IEEE80211_EHT_PHY_CAP8_RX_1024QAM_WIDER_BW_DL_OFDMA 0x01\n#undef IEEE80211_EHT_PHY_CAP8_RX_4096QAM_WIDER_BW_DL_OFDMA\n#define IEEE80211_EHT_PHY_CAP8_RX_4096QAM_WIDER_BW_DL_OFDMA 0x02\n#undef IEEE80211_EHT_PPE_THRES_NSS_POS\n#define IEEE80211_EHT_PPE_THRES_NSS_POS 0\n#undef IEEE80211_EHT_PPE_THRES_NSS_MASK\n#define IEEE80211_EHT_PPE_THRES_NSS_MASK 0xf\n#undef IEEE80211_EHT_PPE_THRES_RU_INDEX_BITMASK_MASK\n#define IEEE80211_EHT_PPE_THRES_RU_INDEX_BITMASK_MASK 0x1f0\n#undef IEEE80211_EHT_PPE_THRES_INFO_PPET_SIZE\n#define IEEE80211_EHT_PPE_THRES_INFO_PPET_SIZE 3\n#undef IEEE80211_EHT_PPE_THRES_INFO_HEADER_SIZE\n#define IEEE80211_EHT_PPE_THRES_INFO_HEADER_SIZE 9\n'
edit('lkpi/fix_cfg80211.h','\n#endif\n','\n'+EHTFIX+'\n#endif\n')
# the corrections that were in this file before the full EHT block above are now duplicated by it: drop the older pairs (same values)
_f=C+'lkpi/fix_cfg80211.h'; _s=open(_f).read(); _i=_s.index(EHTFIX[:60]); _head,_tail=_s[:_i],_s[_i:]
import re as _re
for _n in set(_re.findall(r'#undef (IEEE80211_EHT_\w+)\n',EHTFIX)):
    _head=_re.sub(r'#undef %s\n#define %s [^\n]*\n'%(_n,_n),'',_head)
open(_f,'w').write(_head+_tail)
# iwlwifi: constants only (struct members and the roundup_pow_of_two form are applied by the census to a private copy, see wifi-census.sh)
edit('lkpi/pci.h','#define PCI_D3hot ((pci_power_t)3)\n','#define PCI_D3hot ((pci_power_t)3)\n#define PCI_D3cold ((pci_power_t)4)\n')
# mt7921 PCIe: declarations only (nothing in the rtw89 daemon calls them, so its objects stay identical); the link census lists them as missing until implemented
edit('lkpi/pci.h','#define PCI_D3cold ((pci_power_t)4)\n','#define PCI_D3cold ((pci_power_t)4)\n#define PCI_VENDOR_ID_ITTIM 0x0b48\n')
edit('lkpi/pci.h','int pci_enable_device(struct pci_dev *pdev);\n','int pci_enable_device(struct pci_dev *pdev);\nint pci_enable_device_mem(struct pci_dev *pdev);\nint pci_save_state(struct pci_dev *pdev);\nvoid pci_restore_state(struct pci_dev *pdev);\nvoid __iomem *pcim_iomap_region(struct pci_dev *pdev, int bar, const char *name);\n')
edit('lkpi/device.h','static inline bool device_may_wakeup(struct device *dev) { (void)dev; return false; }\n','static inline bool device_may_wakeup(struct device *dev) { (void)dev; return false; }\nint device_init_wakeup(struct device *dev, bool enable);\n')
PY
mkdir -p Daemon/compat/include/net80211
for f in linux/hashtable.h linux/kfifo.h linux/notifier.h linux/rhashtable-types.h linux/rhashtable.h linux/suspend.h linux/dmi.h lkpi/wifi_kapi.h lkpi/iwl_kapi.h net80211/ieee80211.h; do
  d="Daemon/compat/include/$f"
  if [ -e "$d" ] && grep -q "Written for this port from the public API" "$d"; then cp "$OV/$f" "$d"   # a file this script wrote earlier: refresh it
  elif [ -e "$d" ]; then   # someone else's existing file: keep its own header, append only what follows the overlay file's comment block (once)
    python3 - "$OV/$f" "$d" <<'PY'
import sys
src=open(sys.argv[1]).read(); body=src[src.index('*/')+2:].lstrip('\n')
if body.strip() not in open(sys.argv[2]).read(): open(sys.argv[2],'a').write('\n'+body)
PY
  else cp "$OV/$f" "$d"; fi
done
git add -A >/dev/null; git diff --cached > "$OUT.new"
if ! guard "$OUT.new"; then rm -f "$OUT.new"; echo "refusing to write $OUT: licence guard failed (see above)"; exit 3; fi
mv "$OUT.new" "$OUT"
echo "wrote $OUT: $(git diff --cached --stat | tail -1)"
