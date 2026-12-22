# MHI bus plan for the Qualcomm Wi-Fi daemon (ath11k / ath12k, one controller)

Measured 2026-12-02 on the 7.3 sources, patched compat tree, link census (ath12k run: 49 objects, 807 undefined symbols, 78 missing).
Scope: what the daemon has to provide so ONE MHI controller (the Wi-Fi chip) works. No second bus, no hotplug, no sysfs, no uevent.

## 1. Two separate questions

**A. The device-model calls the MHI host core makes.** This is what the census lists as missing when `drivers/bus/mhi/host/{init,main,pm,boot}.c`
compile. 22 functions (21 shown by the link census plus `bus_unregister`, which only the module-exit path uses). Section 2.

**B. The MHI host core itself.** ath11k and ath12k call it through `mhi_*` entry points; they do not carry their own copy:
- ath11k uses 14: `mhi_alloc_controller`, `mhi_register_controller`, `mhi_prepare_for_power_up`, `mhi_sync_power_up`, `mhi_power_down`,
  `mhi_power_down_keep_dev`, `mhi_unprepare_after_power_down`, `mhi_unregister_controller`, `mhi_free_controller`, `mhi_pm_suspend`,
  `mhi_pm_resume_force`, `mhi_device_get_sync`, `mhi_device_put`, `mhi_download_rddm_image`.
- ath12k uses 13: the same minus `mhi_pm_resume_force`, `mhi_device_get_sync`, `mhi_device_put`; plus `mhi_pm_resume`, `mhi_force_rddm_mode`.
- QMI (separate file set, `drivers/soc/qcom/qmi_*`) uses 7: `qmi_handle_init`, `qmi_handle_release`, `qmi_add_lookup`, `qmi_send_request`,
  `qmi_txn_init`, `qmi_txn_wait`, `qmi_txn_cancel`.

**Licence.** `drivers/bus/mhi/host/*` and `drivers/soc/qcom/qmi_*` are GPL-2.0. The census compiles them only to count what they need; they
cannot be copied into the daemon. The ship route for B is a clean-room implementation of those ~16 entry points against the public
interface (6,936 lines of GPL source today, most of it ring and state-machine code the Wi-Fi chip needs only in part). That is a bigger job
than everything in section 2 and gets its own plan once Owner decides the route (clean-room, or a different firmware-boot path).

## 2. Device-model calls (A): 22 functions

"Single device" means: one bus named `mhi`, one `mhi_controller`, one controller device plus a handful of channel devices
(the chip exposes about 4 to 6 channels: LOOPBACK, IPCR for QMI, and the BHI/DIAG ones the driver does not open). One flat list of devices
is enough; no tree walking beyond parent links.

### Trivial: a stub or a one-liner (11)
| call | why it is trivial |
|---|---|
| `bus_register`, `bus_unregister` | remember the one `struct bus_type *`; return 0 |
| `dev_set_name` | `vasprintf` into the device name; used for `mhi0`, `mhi0_IPCR` |
| `device_init_wakeup` | no wakeup source on this host: return 0 |
| `sysfs_create_file`, `sysfs_remove_file` | no sysfs: return 0 / no-op (only the `trigger_edl` attribute) |
| `sysfs_emit_at` | `snprintf` at `buf + at`; only the OEM key-hash attribute, which nothing reads |
| `kobject_uevent_env` | no userspace listener: return 0 (one call, execution-environment change notice in `pm.c`) |
| `add_uevent_var` | only reached from the bus `uevent` callback, which `device_add` never calls here: return 0 |
| `pm_wakeup_event` | no-op |
| `get_random_u32_inclusive` | `arc4random_uniform(ceil - floor + 1) + floor`; used for the boot-time image sequence number |

### Small real code, one global list (6)
| call | what it must do |
|---|---|
| `ida_alloc`, `ida_free` | smallest free id from a 64-bit mask; `mhi_controller_ida` holds at most a few controllers |
| `device_initialize` | zero the kobject name, refcount = 1, init the child list |
| `device_for_each_child` | walk the device list, call `fn` for entries whose `parent` is the given device; stop on non-zero (3 call sites, all in `pm.c`) |
| `driver_register`, `driver_unregister` | add / remove the driver on the bus's driver list; on register also try to bind existing unbound devices (see `device_add`) |

Requires one compat change: `get_device` / `put_device` are no-ops today. MHI frees channel devices through `dev->release` when the last
`put_device` drops the count, so they need a real refcount that calls `release` at zero. The patch already adds the `release`, `bus`, `type`
and `kobj` members; the refcount body goes with the runtime.

### Real code with ordering rules (2)
| call | what it must do |
|---|---|
| `device_add` | link into the list and the parent's children; ask `bus->match(dev, drv)` for each registered driver; on match set `dev->driver` and call `bus->probe(dev)` (`mhi_driver_probe`); if probe fails, undo the link and return the error |
| `device_del` | call `bus->remove(dev)` if bound, unlink from the list; the memory is freed later by the last `put_device` |

Match is by channel name in `mhi_match` (already in the driver code), so the daemon supplies only the walk and the call order. About 60 lines.

### Interrupts (shared with the PCI plan, not MHI-specific) (3)
`request_irq`, `disable_irq`, `enable_irq`: MHI registers the BHI and event-ring vectors with them. They are the same calls the ath11k/ath12k
PCI code makes for its own vectors, so they come from the MSI design (one IOInterruptDispatchSource per vector), not from this document.

## 3. What is NOT missing
Everything else MHI needs is already provided by the compat layer: workqueues, wait queues, tasklets, timers, rwlocks, `dma_alloc_coherent`,
`ioread` / `iowrite` helpers, `readl_poll_timeout`, `kasprintf`, `vzalloc`. The link census shows 21 undefined symbols from the four MHI
objects, all in the table above.

## 4. QMI sockets (separate, larger than the table above)
`qmi_interface.c` adds 6 missing symbols: `sock_create_kern`, `sock_release`, `kernel_sendmsg`, `kernel_recvmsg`, `kernel_getsockname`,
`init_net`. They are not six stubs: they stand for an AF_QIPCRTR socket, i.e. a QRTR router. The daemon needs one local node, one remote
node reached over the `IPCR` MHI channel, the control packets (HELLO, NEW_SERVER, DEL_SERVER, NEW_LOOKUP) and datagram delivery between
in-process sockets. Estimate: one clean-room file of roughly 400 lines plus the MHI channel glue. Plan it with part B.

## 5. Order of work
1. Trivial 11 and the interrupt 3 (an afternoon; makes the link census for MHI read "interrupts only").
2. Small 6 plus the `get_device` / `put_device` refcount.
3. `device_add` / `device_del` with a test that creates a fake channel device, registers a driver with a matching id and sees probe then remove.
4. Part B and section 4 after the route decision.

## 6. Numbers behind this document
Compile census on the patched compat tree: ath10k 22/22 clean, ath11k 34/34, ath12k 49/49 (MHI host + QMI helpers: 6 files, all clean).
Link census: ath10k 16 missing of 356 undefined, ath11k 59 of 581, ath12k 78 of 807. The MHI host objects account for 21 of ath12k's 78,
the QMI interface for 6.
Radiotap EHT values and 7.3-form mac80211 signatures in the compat patch are taken from the public interface (radiotap.org field tables and
the kernel's published header); compat values that already existed were not changed. Note for the team: `vendor/net/cfg80211.h` carries
placeholder values for `IEEE80211_EHT_PHY_CAP4_*` and `..._CAP6_*` (for example `POWER_BOOST_FACT_SUPP 0x03`) that do not match the 802.11be
bit positions; ath12k needs the real ones before it runs, and rtw89's EHT code should be checked against them.
