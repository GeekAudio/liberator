# MediaTek Bluetooth loader: what btmtk.c does over USB, and what a macOS version needs

Source read: Linux v7.3 `drivers/bluetooth/btmtk.c` (1587 lines) and `btmtk.h` (310 lines), fetched from kernel.org. SPDX line 1 of
`btmtk.c` is `ISC` (read today), so its logic may be reimplemented and, if we choose, adapted with the notice kept. `btusb.c`
(GPL-2.0-or-later) is not used here except as the place the id table lives; the plan reads ids as facts only. Nothing here was built or run. Line numbers are
`btmtk.c` at v7.3. The loader this would replace is SimpleMtkBtFw 1.0.0 (GPL-3.0, its source not read for this plan).

Chips on the USB path in `btmtk_usb_setup()` (1307-1519): MT7663, MT7668 (legacy ROM-patch path) and MT7922, MT7925, MT7961, MT7902, MT6639 (the "79xx" path, which our census ids are).

## What the USB path does, in order (79xx chips)

1. **Chip id** (1324-1343). Three vendor register reads: `0x80000008` first; if the result is not 0x7663, read `0x70010200` (dev id), `0x80021004` (fw version) and `0x70010020` (flavor = bit 7). The read is the vendor control IN request `0x63` with the register split into wValue (high 16 bits) and wIndex (low 16) (`btmtk_usb_reg_read`, 832-850). If the dev id reads 0, MT6639 is picked from a vid/pid list (1355-1356).
2. **Firmware name** (`btmtk_fw_get_filename`, 112-131): 4 name forms by dev id and flavor, with `(fw_version & 0xff) + 1` in the name, e.g. `mediatek/BT_RAM_CODE_MT7922_1_1_hdr.bin`, `mediatek/mt7925/BT_RAM_CODE_MT7925_1_1_hdr.bin`. These files are already pinned (docs/bt-iwlwifi-firmware.md, 45022c0).
3. **Patch download** (`btmtk_setup_firmware_79xx`, 134-274):
   - Parse the file header: 32-byte patch header, 64-byte global descriptor holding `section_num` (le32), then 64-byte section maps (constants at lines 19-23). Per section: `secoffset`, `dlsize`.
   - Per section with `dlsize > 0`: send one WMT PATCH_DWNLD with `cmd[0] = 0` plus 52 bytes of the section map (lines 185-195), and read the status. PATCH_UNDONE means go on and send the data; PATCH_PROGRESS means sleep 100 ms and retry, up to 20 times; PATCH_DONE means skip this section; anything else is an error (lines 183-224).
   - Send the section bytes in chunks of at most 250: first chunk flag 1, middle flags 2, last flag 3 (lines 231-245). Each chunk is one WMT command and waits for its event.
   - After all sections, sleep 100-120 ms for the firmware to activate (line 267). MT6639 skips sections whose dl mode byte is not 1 (line 178).
4. **Endpoint reset option** (1400): one vendor write, request `0x02`, type `0x5E`, register `0x74011890` value `0x00010001` (`btmtk_usb_uhw_reg_write`, 784-807).
5. **Enable Bluetooth** (1407): WMT FUNC_CTRL op 0x6, flag 0, one parameter byte 1. Legacy chips instead check FUNC_CTRL status first, polling every 2 ms up to 5 s while it reads "in progress" (1463) and then send the same enable.
6. **Legacy chips only** (MT7663, MT7668): a SEMAPHORE query (op 0x17) to see whether the patch is already loaded (1439), `btmtk_setup_firmware` (276-368) with the same 250-byte chunking, and an HCI `0xFC7A` low-power command at the end (1501).

## The WMT command exchange (`btmtk_usb_hci_wmt_sync`, 623-760)
- A WMT command is an HCI vendor command, opcode `0xFC6F` (line 662), with a 5-byte WMT header (dir=1, op, dlen+1 as le16, flag; `btmtk.h` 70-75) followed by data. Total length must be at most 255 (lines 643-646).
- The answer does not come as a normal HCI event. The driver keeps a vendor control IN request running: request 1, wValue 48, wIndex 0, 64 bytes (569-600) and takes the reply from it (486-567). One request per command.
- Reply handling (707-755): the op in the reply must equal the op sent; status is derived from the reply flag byte per op (SEMAPHORE flag 2 = undone; PATCH_DWNLD flag 2 = done, 1 = in progress; FUNC_CTRL status 0x404 = on, 0x420 = in progress). Timeout is the HCI init timeout.
- The driver holds a USB power reference during an exchange so the interface cannot auto-suspend (lines 658-668).

## Counts
- Vendor control requests needed: 2 register requests used by setup (read `0x63`, uhw write `0x02`/`0x5E`; a third, uhw read `0x01`/`0xDE`, is used only by the reset path), plus the WMT event poll (1) plus the HCI command carrier (1) = 4 request shapes for setup, 5 with reset.
- Register addresses used in setup: 5 (`0x80000008`, `0x70010200`, `0x80021004`, `0x70010020`, `0x74011890`).
- WMT ops used for 79xx: 2 (PATCH_DWNLD 0x1, FUNC_CTRL 0x6); legacy adds 1 (SEMAPHORE 0x17).
- Code to carry over, by line: `btmtk_setup_firmware_79xx` 141, `btmtk_usb_hci_wmt_sync` 138, WMT event receive plus request 98, register helpers 70, filename 20, setup 213 = about 680 lines of Linux, of which roughly 250 are error and locking scaffolding that a macOS version does not need.
- Parts not needed for a loader: coredump (62-110, 402-484), ISO interface and interrupt URBs (1021-1273), suspend and resume (1275-1305), subsystem reset (866-986) — 5 groups, about 580 of the 1587 lines.

## What a macOS version needs
- **Where it runs.** The system's Bluetooth USB transport owns the HCI endpoints once the controller is matched. The firmware download must complete before the stack uses the controller, so the loader is a kext (or DriverKit driver) that matches the USB ids first (as SimpleMtkBtFw does today, ids in `p1401/netsupport.py:62-73`), drives control requests on endpoint 0 only, then lets the stack take over. How SimpleMtkBtFw achieves the hand-off is UNVERIFIED (its source was not read).
- **USB operations used**: control transfers only (vendor IN, vendor OUT, class OUT for the HCI command carrier at endpoint 0); no bulk or interrupt pipes in the download itself.
- **HCI command carrier.** On USB the HCI command is a class control request to endpoint 0 (the Bluetooth USB transport rule); the loader sends `0xFC6F` with the WMT payload that way. UNVERIFIED against a real device on macOS.
- **Timing**: 20 retries of 100 ms, a 2 ms poll to 5 s, two 100 ms settle waits: all can be bounded timers; no interrupt context.
- **Firmware delivery**: fetched at install time (tier 2, already pinned); the loader reads it from a file in the aux collection, never embeds it.
- **Licence**: reimplementing `btmtk.c` logic is fine under ISC with the copyright notice kept; the result can sit under BSD-3 or the product licence. The GPL-3.0 SimpleMtkBtFw would no longer be needed.

## Reuse from what we already have
- rtw89-macos: `Daemon/compat/include/lkpi/usb.h` is 34 lines of declarations (a `struct urb`, a `usb_bulk_msg` prototype, anchor and device stubs), no USB implementation; no Bluetooth code at all. Reuse: 0 functions.
- The Realtek Bluetooth loader in the 27 kit has no source tree on any searched machine (docs/bt-kext-source-trace.md, 4f94781), so it cannot be reused or read. The only in-repo Bluetooth loader sources are none.
- So the whole USB control layer and the WMT state machine would be new: 4 request shapes, 2 WMT ops, 1 file parser (3 structs, 3 size constants), 1 retry loop.

## Open before any code
- Read SimpleMtkBtFw 1.0.0 (GPL-3.0) only to learn how it hands the controller to the stack, not to copy it; or read Apple's USB Bluetooth transport behaviour on a real Mac.
- Confirm the id table: our census ids against `btusb.c` MTK rows (facts only).
- Hardware: one PC with MT7922 or MT7925 (the most common, `13D3-3585`) and one MT7921; no hardware ran any of this.

## How a firmware loader hands the controller to macOS (read-only, plists and README only)

Read: the shipped `Info.plist` of IntelBluetoothFirmware 2.5.0, IntelBluetoothInjector, IntelBTPatcher, BrcmPatchRAM3 2.7.3, BrcmBluetoothInjector,
BrcmFirmwareData, BlueToolFixup 2.7.3 (all from the 1401 OpCore-Simplify copy), RealtekBluetoothFirmware 1.0.4 (macOS 27 kit), and SimpleMtkBtFw 1.0.0
(the pinned release asset, sha256 `b6afbe45...dc84954`: its two plists and its README only). No source was opened.

What the plists show:

| kext | IOProviderClass | IOClass | IOMatchCategory | probe score | personalities |
|---|---|---|---|---|---|
| IntelBluetoothFirmware | `IOUSBHostDevice` | `IntelBluetoothFirmware` | `IntelBluetoothFirmware` | 4000 | 7 shown in the part read |
| BrcmPatchRAM3 | `IOUSBHostDevice` | `BrcmPatchRAM3` | `BrcmPatchRAM3` | 4000 | per-chip, each with a `FirmwareKey` |
| RealtekBluetoothFirmware | `IOUSBHostDevice` | `RealtekBluetoothFirmware` | `RealtekBluetoothFirmware` | 4000 | 83 |
| SimpleMtkBtFw | `IOUSBHostDevice` | `SimpleMtkBtFw` | `SimpleMtkBtFw` | 4000 | 41 |
| IntelBluetoothInjector | `IOUSBHostDevice` | Apple's `BroadcomBluetoothHostControllerUSBTransport` (13) and `CSRBluetoothHostControllerUSBTransport` (1) | none | 3000 | 14, all vendor 0x8087 |
| BrcmBluetoothInjector | `IOUSBHostDevice` | `BroadcomBluetoothHostControllerUSBTransport` | none | 3000 | 98 |
| BlueToolFixup, IntelBTPatcher, SimpleMtkBtPatcher | `IOResources` (`IOResourceMatch IOKit`) | their own | own | n/a | hardware-less, Lilu-based (BlueToolFixup lists `as.vit9696.Lilu`) |

1. **Does the loader detach after download so Apple's USB transport can attach?** Not by anything the plists show. Every loader matches the same
   `IOUSBHostDevice` the transport needs, but in its own `IOMatchCategory`, and the injector personalities that name Apple's transport carry no category.
   Different categories can both attach to one provider (IOKit rule), so the design is two drivers on one device: the loader (score 4000) and Apple's
   transport (injected at 3000), not a release-then-rematch. The SimpleMtkBtFw README says the same in words: "after firmware initialization is complete,
   Bluetooth functionality is handled by macOS", and "do not inject another loader that binds to the same USB Bluetooth device". Not shown by plists, UNVERIFIED:
   whether the device re-enumerates after download, and whether Apple's transport waits for the loader or races it. `btmtk.c` has no reset step after the
   79xx download (setup 1307-1519 ends at the enable at 1407), which suggests no re-enumeration for MediaTek; Intel is not read.
2. **Which IOKit class takes over?** For Intel and Broadcom, the injectors name it: Apple's `BroadcomBluetoothHostControllerUSBTransport` (13 Intel
   personalities, 98 Broadcom) and `CSRBluetoothHostControllerUSBTransport` (1 Intel), bundle ids `com.apple.iokit.<class>`. The injector's only job is to
   add the vendor and product ids so Apple's existing class matches. SimpleMtkBtFw and Realtek ship **no injector** (the MTK zip holds only the loader and
   its Lilu patcher; the Realtek plist has no Apple class). So for MediaTek and Realtek the plists do not say which Apple class attaches; the README names a
   "generic MediaTek Bluetooth USB class match" in the loader's own personality and a Lilu patcher, which points at patching Apple's stack, not injecting
   ids. UNVERIFIED which class; read it on a Mac where the MTK loader works (`ioreg -l -r -c IOUSBHostDevice` for the controller's children).
3. **Does a daemon (userspace IOUSBHost) path work instead of a kext?** Public facts: USBDriverKit and the userspace IOUSBHost API both let a process
   send control requests to endpoint 0 of a device, which is all the MediaTek download needs (4 request shapes, no bulk or interrupt pipes). Two
   things decide it and are not settled by anything read here, UNVERIFIED: (a) a userspace client of a device that a kernel driver already owns may need
   the device-capture option and an entitlement, and capture would detach Apple's transport while it runs (the opposite of co-attach); (b) the plists show
   no loader that works this way today. The kext route has precedent in all four loaders (score 4000 on `IOUSBHostDevice`); a DriverKit extension would
   match the same way but nothing in the kit is one. macOS 27 on Intel has no runtime kext load (memory, Mac Pro notes), so a kext must go through the
   kernel-collection step; whether a dext avoids that is UNVERIFIED.

Design consequence: copy the shape the plists prove (a loader personality per id, own category, score above Apple's, `IOUSBHostDevice` provider, control
requests only), and leave two things as hardware tests: the race with Apple's transport, and the Apple class for MediaTek.
