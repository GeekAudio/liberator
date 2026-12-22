# Wi-Fi on real Macs under macOS 27: what is established offline (WIF-W6b step 1, from existing records)

The hardware measurement itself (`ioreg -p IODeviceTree -l | grep -i 14e4` and `kmutil showloaded | grep -i brcm` on the Mac
Pro under 27.2) is not repeated here. The records already in the project answer it:

- On the Mac Pro 6,1 under macOS 27 the card `14e4:43a0` (BCM4360, PCI address 0:0) enumerates and has no driver: neither 27 nor its
  Tahoe carries one, only the `IO80211Family` framework (project notes of 15 and 28 November, Mac Pro hand-off and real-Mac close-out).
- Apple's own x86 Broadcom driver in the 27.2 collection matches only `pci14e4,4425` (project notes, Wi-Fi native plan), so no
  older Broadcom card is native on 27.
- Decision recorded: BCM4360-class Macs have no Wi-Fi route on 27 today. Do not promise one until step 3 or 4 of the plan below exists.

## Which models are in which Wi-Fi class

OpenCore Legacy Patcher's model table (`smbios_data.py`, the "Wireless Model" field of 143 entries, one model listed twice) groups every model by the Apple
driver family its card needs. Only the grouping is used here; the name-to-chip mapping is by those family names and not checked
chip by chip (UNVERIFIED).

| OCLP class | models | open driver for the chip |
|---|---|---|
| AirPortBrcm4360 (BCM4360 and 4352 class) | 24: MacBook6,1 7,1; MacBookAir4,x 5,x; MacBookPro6,x 8,x 9,x 10,x; Macmini4,1 5,x 6,x; iMac13,x | none: Linux brcmfmac's PCIe table has no 4360, 4352 or 4331 entry |
| AirPortBrcm4331 | 13: MacBook5,x; MacBookAir3,x; MacBookPro5,x 7,1; MacPro5,1; Macmini3,1; iMac9,1 | none (same reason) |
| AirPortBrcm43224 | 11: 2006-2009 models | none |
| AirPortAtheros40 | 18 | not Broadcom; out of this row |
| AirportBrcmNIC | 33: MacBookAir6,x 7,x; MacBookPro11,x 12,1 13,x 14,x; MacPro6,1; Macmini7,1; iMac14,x to 18,x; MacBook8,1 to 10,1 | partly: brcmfmac lists 4350, 4354, 4355, 4356, 43567, 43570, 4358, 4359, 43602, 4364, 4365, 4366, 4371, 4377, 4378, 4387 and others; which chip each of these models has is UNVERIFIED |
| AppleBCMWLANBusInterfacePCIe | 32: 2018 and later models, T2 Macs, Apple silicon names | Apple's own newer driver; on x86 27.2 it matches `pci14e4,4425` only |

The brcmfmac id list was read from the kernel source (`drivers/net/wireless/broadcom/brcm80211/brcmfmac/pcie.c`) on 2 December
2026; BCM4360, 4352 and 4331 have no entry, so the instruction file's claim holds.

## Plan, unchanged from the instruction file
1. Step 1 (measurement) is answered above for the Mac Pro; repeat it on one 43602 or 4350 Mac before step 3.
2. If a model's own Tahoe binds its card, carry that driver (the installer already does).
3. For 43602 and 4350 Macs: a brcmfmac userspace daemon on the same bridge as the Intel port (W6a). Large.
4. For BCM4360-only Macs: only the user's own installed Apple driver, never copied or shipped; needs `IO80211FamilyLegacy`, which 27 lacks. Feasibility unknown.
