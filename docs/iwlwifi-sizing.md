# iwlwifi on the rtw89-style daemon: census and sizing (WIF-W6a)

Linux 7.3, `drivers/net/wireless/intel/iwlwifi`, PCIe only. Compile and link census against the patched rtw89 compat tree
(`docs/rtw89-compat-ath-wifi.patch`, plus `-6` for the delta). Method and controls are the ones used for ath10k/11k/12k
(`tools/census/iwlwifi-census.sh`, `wifi-census.sh`): empty stubs for missing headers, a final pass, planted-header controls, the
rtw89 control, the EHT value control, a planted-GPL control for the licence scan. A check that cannot run says UNKNOWN.
The link counts below come from the daemon objects of the earlier build (`build/obj`, `build/rtw89d`), not a rebuild with this patch.

## 1. Groups and what is left out

| group | files compiled | chips | result |
|---|---|---|---|
| shared core (`iwl-*.c`, `fw/`, `pcie/`, `pcie/gen1_2/`) | 29 (mvm run) / 28 (mld run) | all | 28 of 29 clean; the one failure is `iwl-nvm-parse.c` (UHR types, section 4) |
| `cfg/` chip tables | 10 (mvm) / 6 (mld) | 7000, 8000, 9000, 22000 (AX200/AX201), ax210 (AX210/AX211), bz, sc, rf-* | 16 of 16 clean |
| `mvm/` op mode | 33 | AX200, AX201, AX210, AX211, 7260 to 9560 | 31 of 33 clean; failures `mvm/rs.c`, `mvm/mac80211.c` |
| `mld/` op mode (its own group) | 29 | BE200, BE201 and later (MLD firmware API) | 22 of 29 clean; failures `mld/{mac80211,link,tlc,iface,nan,rx,phy}.c` |

Totals: mvm run 69 of 72 files clean, mld run 55 of 63 files clean (the core and cfg files are counted in both).

Left out, with reasons (printed by the census):
- `dvm/` and `cfg/{1000,2000,5000,6000}.c`: the DVM op mode, 2008-2013 Centrino-N chips. Not part of AX200/AX210/AX211/BE200.
- `iwlegacy` (`drivers/net/wireless/intel/iwlegacy`): 3945/4965, own driver, 2006-2010 a/b/g/n parts. Not fetched, not in scope.
- `mei/`: CONFIG_IWLMEI, Intel ME co-operation. `mvm/vendor-cmd.c` goes with it.
- `iwl-devtrace.c` and the tracepoint headers: CONFIG_IWLWIFI_DEVICE_TRACING.
- `fw/acpi.c` (CONFIG_ACPI), `fw/uefi.c` (CONFIG_EFI): the port has neither; the driver compiles without them (its own inline stubs).
  Consequence: no platform regulatory or SAR tables from firmware variables. Functional, not a blocker.
- all `debugfs*.c`, `led.c`, `d3.c` (WoWLAN / suspend), `tests/` (KUnit), `mvm/testmode.h`.

## 2. Licence, file by file (ship blockers)

The census reads the first 8 lines of every `.c` / `.h` in the covered directories. The only passing value is exactly
`GPL-2.0 OR BSD-3-Clause`. Control: a planted `GPL-2.0` file is flagged.

Result: 157 files pass in the mvm run, 187 in the mld run (the mld run also covers `fw/api`, `pcie`, `cfg` for BE parts). Not passing:

| file | SPDX | in scope? | what to do |
|---|---|---|---|
| `iwl-debug.h` | GPL-2.0-only | **yes, included by nearly every file** | replace with a clean-room header: the `IWL_ERR/WARN/INFO/DEBUG_*` macros, the `IWL_DL_*` level bits, the `__iwl_*` prototypes (names and values are interface). About 100 lines |
| `iwl-devtrace.h`, `iwl-devtrace-{data,io,iwlwifi,msg,ucode}.h`, `iwl-devtrace.c` | GPL-2.0-only | **yes**: `iwl-io.c`, `iwl-trans.c` and the mvm/mld sources call `trace_iwlwifi_*` / `IWL_TRACE` | replace with a stub header that turns every trace call into a no-op (the tracing-off build does exactly that); `iwl-devtrace.c` stays out |
| `mvm/rs.c`, `mvm/rs.h` | GPL-2.0-only | **mvm only**: driver-side rate scaling for chips without firmware rate scaling (7000/8000/9000) | AX200 and later use firmware rate scaling (`rs-fw.c`, dual-licensed). Either drop 7000/8000/9000 from Beta 8 and stub the few `rs.h` entry points the rest of mvm calls (`rs_update_last_rssi`, rate-control register/unregister), or write a clean-room rate control |
| `mvm/tests/module.c`, `cfg/{1000,2000,5000,6000}.c`, `mvm/vendor-cmd.c`, `mvm/testmode.h` (no SPDX line) | GPL-2.0-only / none | no: tests, DVM, ME, test mode | already left out |

So the dual-licence claim holds for every file we would ship except three small groups, all replaceable: `iwl-debug.h`, the devtrace
headers, and (mvm, old chips) `rs.c`/`rs.h`. mld has no `rs` blocker. A file with no SPDX line counts as a blocker until read; the only one is `mvm/testmode.h` (out of scope).

## 3. Link census: missing symbols

Undefined symbols that the daemon does not provide: mvm run 145 of 724, mld run 100 of 533.
Of those, 77 (mvm) and 35 (mld) are the driver's own `iwl_*` functions defined in the files that did not compile yet
(`mvm/mac80211.c`, `mvm/rs.c`, `mld/*`), so they are not gaps. Genuine runtime gaps, union of both runs: **71 symbols**.

- PCI, DMA, IRQ (25): `dma_map_page`, `dma_map_page_attrs`, `dma_unmap_page`, `dma_unmap_sgtable`, `dma_pool_alloc`, `dma_pool_free`, `dmam_pool_create`,
  `irq_set_affinity_hint`, `pci_assign_resource`, `pci_dev_get`, `pci_dev_put`, `pci_enable_msi`, `pci_enable_msix_range`, `pci_get_device`,
  `pci_get_slot`, `pci_lock_rescan_remove`, `pci_unlock_rescan_remove`, `pci_match_id`, `pci_pme_capable`, `pci_rescan_bus`, `pci_reset_function`,
  `pci_stop_and_remove_bus_device`, `pcie_find_root_port`, `pcim_iomap`, `pcim_request_all_regions`.
  The rescan / reset / remove group is for firmware-error recovery (a PCI function-level reset and re-enumeration). On a DriverKit bridge
  that is "reset the device through the bridge and re-attach", a different mechanism; plan for it, do not port it.
- skb and network core (8): `__skb_linearize`, `skb_frag_address`, `skb_frag_dma_map`, `skb_is_gso`, `skb_hwtstamps`, `skb_postpush_rcsum`,
  `ether_addr_equal_unaligned`, `netdev_rss_key_fill`. TSO/GSO TX needs real fragment handling (`skb_frag_*`); the rest are small.
- scatter-gather and coredump (7): `sg_init_table`, `sg_set_page`, `sg_chain`, `sg_next`, `sg_nents`, `sg_pcopy_from_buffer`, `_devcd_free_sgtable`, plus
  `dev_coredumpsg`. Used for firmware-dump collection; can be stubbed to "no dump" first.
- PTP (5): `ptp_clock_register`, `ptp_clock_unregister`, `ptp_clock_index`, `ns_to_timespec64`, `mul_u64_u64_div_u64`. Optional feature; stub.
- device and firmware (4): `device_release_driver`, `device_reprobe`, `request_firmware_nowait`, `request_module_nowait` (plus `try_module_get`, `module_put`).
  `request_firmware_nowait` is real (the driver loads its firmware asynchronously); the rest are trivial.
- per-CPU and misc (about 13): `__alloc_percpu`, `free_percpu`, `num_online_cpus`, `kobject_uevent_env`, `crc32_le`, `get_random_u32_inclusive`,
  `atomic_dec_if_positive`, `atomic_fetch_add_unless`, `list_replace_init`, `free_pages`, `ktime_sub_ns`, `csum_unfold`, `tcp_hdrlen`.
- mac80211-side (4): `linuxkpi_ieee80211_ie_advance`, `linuxkpi_ieee80211_is_ie_id_in_ie_buf`, `linuxkpi_ieee80211_iterate_chan_contexts` (mld),
  `linuxkpi_cfg80211_bss_flush` (mvm), `linuxkpi_regulatory_set_wiphy_regd_sync`.

`iwl_*` own symbols and `rs_update_last_rssi` (driver-side) are excluded above. Reading this against the ath1xk censuses (16 / 59 / 78): iwlwifi's
runtime list is comparable; the real cost is in section 4 and the op-mode size.

## 4. mac80211 / cfg80211 gaps (compile errors that remain)

These are API the vendor mac80211/cfg80211 layer does not have at the 7.3 level. They are the true list; none is declared away.

- **UHR (Wi-Fi 8) types**, needed by `iwl-nvm-parse.c` (both op modes) and mld: `ieee80211_sta_uhr_cap`, `uhr_cap` in `ieee80211_sband_iftype_data` and
  `ieee80211_link_sta`, `has_uhr` in he/eht caps, `IEEE80211_UHR_MAC_CAP0/1_*`, `IEEE80211_UHR_PHY_CAP_ELR_*`, `IEEE80211_UHR_ML_EXT_MLD_CAPA_ML_PM`,
  `RX_ENC_UHR`, `ieee80211_rx_status.uhr`, `NL80211_RRF_NO_UHR`, `ieee80211_get_uhr_iftype_cap_vif`. Mechanical to add as declarations; the driver only reads them.
  They can also be avoided by building the census files with the UHR code compiled out (the driver itself guards some of it by firmware capability only).
- **NPCA**: `npca` / `uhr_support` in `ieee80211_bss_conf`, `npca_chan` / `npca_punctured` in `cfg80211_chan_def`, `BSS_CHANGED_NPCA`, `IEEE80211_CHANCTX_CHANGE_NPCA*`. mld only.
- **NAN**: `NAN_DEV_CAPA_NUM_*`, `NAN_OP_MODE_PHY_MODE_*`, `ieee80211_nan_try_evacuate`, `cfg80211_nan_ulw_update`, `start_nan`/`stop_nan`/`nan_*` ops. mld only. Not needed for station mode.
- **EML / MLO**: `IEEE80211_EML_CAP_EML_PADDING_DELAY_32US`, `IEEE80211_EML_CAP_TRANSITION_TIMEOUT_64TU`, `ext_mld_capa_ops` (sta),
  `ext_mld_capa_and_ops` (`wiphy_iftype_ext_capab`).
- **HE 6 GHz operation**: `ieee80211_he_6ghz_oper`, `ieee80211_he_oper_size`, `IEEE80211_HE_6GHZ_OPER_CTRL_DUP_BEACON`, `WLAN_EID_EXT_HE_OPERATION`.
- `ieee80211_chan_width_to_rx_bw`, the `for_each_active_interface` iteration macro (mld; 3 call sites), `RATE_CTRL_CAPA_VHT_EXT_NSS_BW`.
- **rate-control plug-in API** (`rate_control_ops`, `ieee80211_tx_rate_control`, `ieee80211_rate_control_register`, `ieee80211_sta.cur`): only `mvm/rs.c` (GPL-only; see section 2).
- `ieee80211_sband_iftype_data[]` and `wiphy_iftype_ext_capab[]` used with `sizeof` on arrays the compat declares incomplete.

## 5. mac80211 ops iwlwifi installs

86 distinct `ieee80211_ops` members across the three tables (mvm 73, mvm-MLD-API 73, mld 72). Every one exists in the compat `ieee80211_ops` (no
"no field" errors), so no ops edit is needed. The list:

`abort_channel_switch abort_pmsr add_chanctx add_interface allow_buffered_frames ampdu_action assign_vif_chanctx bss_info_changed can_activate_links can_aggregate_in_amsdu can_neg_ttlm cancel_hw_scan cancel_remain_on_channel change_chanctx change_interface change_sta_links change_vif_links channel_switch channel_switch_rx_beacon conf_tx config config_iface_filter configure_filter event_callback flush flush_sta get_antenna get_ftm_responder_stats get_survey hw_scan ipv6_addr_change join_ibss leave_ibss link_add_debugfs link_info_changed link_sta_add_debugfs link_sta_rc_update mgd_complete_tx mgd_prepare_tx mgd_protect_tdls_discover nan_change_conf nan_peer_sched_changed post_channel_switch pre_channel_switch prep_add_interface prepare_multicast reconfig_complete release_buffered_frames remain_on_channel remove_chanctx remove_interface resume sched_scan_start sched_scan_stop set_antenna set_default_unicast_key set_hw_timestamp set_key set_rekey_data set_rts_threshold set_tim set_wakeup sta_notify sta_pre_rcu_remove sta_state sta_statistics start start_ap start_nan start_pmsr stop stop_ap stop_nan suspend switch_vif_chanctx sync_rx_queues tdls_cancel_channel_switch tdls_channel_switch tdls_recv_channel_switch tx tx_last_beacon unassign_vif_chanctx update_tkip_key vif_add_debugfs vif_cfg_changed wake_tx_queue`

Only in mvm: `allow_buffered_frames bss_info_changed channel_switch_rx_beacon config_iface_filter event_callback get_ftm_responder_stats release_buffered_frames
set_default_unicast_key set_tim sta_notify tdls_* update_tkip_key`. Only in mld: `can_activate_links can_neg_ttlm change_interface change_sta_links
change_vif_links nan_change_conf nan_peer_sched_changed prep_add_interface start_nan stop_nan`.
Compared with rtw89 (which installs 50), iwlwifi needs 43 ops that rtw89 does not install, among them channel-switch handling (`pre_channel_switch`, `channel_switch`, `post_channel_switch`, `abort_channel_switch`), scheduled scan
(`sched_scan_start`, `sched_scan_stop`), TDLS, power-save helpers (`allow_buffered_frames`, `release_buffered_frames`, `sta_notify`), IBSS, NAN
and measurement (`start_pmsr`, `abort_pmsr`). The 43 are: `abort_channel_switch abort_pmsr allow_buffered_frames bss_info_changed can_aggregate_in_amsdu can_neg_ttlm channel_switch channel_switch_rx_beacon config_iface_filter event_callback flush_sta get_ftm_responder_stats ipv6_addr_change join_ibss leave_ibss link_add_debugfs link_sta_add_debugfs mgd_complete_tx mgd_prepare_tx mgd_protect_tdls_discover nan_change_conf nan_peer_sched_changed post_channel_switch pre_channel_switch prep_add_interface prepare_multicast release_buffered_frames sched_scan_start sched_scan_stop set_default_unicast_key set_hw_timestamp sta_notify sta_pre_rcu_remove start_nan start_pmsr stop_nan sync_rx_queues tdls_cancel_channel_switch tdls_channel_switch tdls_recv_channel_switch tx_last_beacon update_tkip_key vif_add_debugfs`. Debugfs and NAN ones can be left unset.
The daemon's station layer is written against rtw89's ops; the new ones are the real work for iwlwifi, not the symbols.

## 6. Size

| piece | source lines (7.3) |
|---|---|
| shared core + `fw/` + `pcie/` | about 41,900 |
| `fw/api` headers (firmware command definitions, 35 files) | about 18,300 |
| `cfg/` | about 2,200 |
| `mvm/` | about 56,400 |
| `mld/` | about 31,200 |

Nothing here is a port decision, only the measured floor. What the census says about effort:
1. AX200/AX210/AX211 (mvm) compiles today except for UHR types and `rs.c`. Unblocking is small: UHR declarations (about 40 names), the
   71-symbol runtime list (about 20 are real code: DMA pools and page mapping, MSI-X, firmware async load, sg lists, per-CPU, recovery reset),
   and a clean-room `iwl-debug.h` and devtrace stub.
2. The station layer is the bulk: 43 `ieee80211_ops` entries beyond rtw89's set (listed in section 5). BE200 (mld) adds MLO link management and 7 files that need the UHR/NPCA/NAN types (or those code paths compiled out).
3. Licence work is small and bounded (section 2): three groups, none large.
4. Firmware: Intel's redistribution terms (binary, unmodified, with notice) are in `coverage/WIFI-BT.md`; not re-read here.
5. Hardware proof, firmware load, the NMWiFi front end and the bridge generalisation are outside this census and are what the plan marks L.

## 7. What the census adds to a private copy of the compat headers (not in any rtw89 patch)

These change struct layouts or an existing macro the shipped rtw89 daemon uses, so the census applies them to a scratch copy
(`compat-shadow`, built by `wifi-census.sh` for the iwlwifi runs only) and the compat patch does not carry them. The real Intel port will
need each of them in the tree it ships:

| header | change | used by |
|---|---|---|
| `lkpi/pci.h` | `struct pci_bus`: member `parent` | `pcie/drv.c`, `pcie/utils.c` (walk to the root port for recovery) |
| `lkpi/skb.h` | `struct sk_buff`: member `csum` (32-bit checksum) | `mvm/rxmq.c`, `mld/rx.c` (RX checksum offload) |
| `lkpi/device.h` | `struct device_driver`: member `coredump` | `pcie/drv.c` (firmware-dump hook of the PCI driver) |
| `lkpi/bits.h` | `roundup_pow_of_two` as a constant expression (`__builtin_clzll` form; same values) | `mvm/mvm.h`, `mld` (`__aligned(roundup_pow_of_two(sizeof(...)))`) |

The compat patch `-6` carries only the new header `lkpi/iwl_kapi.h` (declarations and macros, included by nothing the daemon builds) and the
constant `PCI_D3cold`.

## 8. Licence blockers resolved (clean-room replacements)

In-scope SPDX blockers: 0 for mvm and mld. Replacements that would ship are in `tools/census/wifi-overlay/iwl/` (BSD-3-Clause, written from API names only): `iwl-debug.h` (levels as constants, debug output compiled out), `iwl-devtrace.h` (no-op `trace_*` hooks) plus the five `iwl-devtrace-*.h` placeholders, and `mvm/rs.h` (opaque `struct iwl_lq_sta`, entry points declared). `mvm/rs.c` is left out on purpose: AX200 and later scale rates in firmware (`rs-fw.c`). `iwl-devtrace.c`, dvm cfg tables, `mvm/tests`, `vendor-cmd.c` and `testmode.h` are left out too and listed in `spdx-out.txt`. The census maps the replacements over the Linux paths with a clang VFS overlay; the planted GPL control still fires. The port must still supply `iwl-debug.c` print functions over its printk.
