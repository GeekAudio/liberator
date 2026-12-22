# RTW89 for macOS

A macOS driver for the **Realtek RTL8922AE** Wi-Fi 7 PCIe card (PCI ID `10ec:8922`) on Intel Macs and
OpenCore systems running macOS Sequoia. The card appears as a normal Wi-Fi interface: networks show up in
the Wi-Fi menu, and joining, DHCP and system networking work through macOS's own Wi-Fi stack.

> [!WARNING]
> **No support is provided.** This project is shared as-is, as open source. Installing it, configuring
> OpenCore, and diagnosing or fixing problems on your system are entirely your responsibility. There is no
> guarantee that it will work on your hardware, and it may cause problems — including a system that does
> not boot. Keep a known-good OpenCore EFI and a way to recover before you install it. Issues and pull
> requests may be read, but no help with individual systems will be given.

## How it works

| Component | Where it runs | What it does |
|---|---|---|
| `RTW89Bridge.kext` | kernel | Claims the PCIe device, maps its registers, owns its DMA memory and forwards its interrupts to user space. |
| `rtw89d` | user space (LaunchDaemon) | Runs Realtek's own Linux `rtw89` driver, unmodified, on a LinuxKPI compatibility layer and a userspace 802.11 station layer. |
| `RTW89Legacy.kext` | kernel | Presents the radio to macOS as an IO80211 interface through `IO80211FamilyLegacy`, and passes scan, join and key requests from `airportd` to `rtw89d`. |

Running the driver in user space keeps the large, fast-moving part of the code outside the kernel: a fault in
the radio stack ends a process that launchd restarts, rather than panicking the Mac.

## Requirements

- An Intel (x86_64) Mac or OpenCore system with a Realtek RTL8922AE card.
- macOS Sequoia 15 (developed and tested on 15.7).
- [OpenCore Legacy Patcher](https://github.com/dortania/OpenCore-Legacy-Patcher) **Modern Wireless** support,
  which provides:
  - `IO80211FamilyLegacy.kext` (root patch),
  - `IOSkywalkFamily.kext` from macOS 13, injected through OpenCore with the system copy blocked,
  - `airportd` and the Wi-Fi user space from macOS 13.7.2 (root patch).
- System Integrity Protection configured to allow unsigned kernel extensions, as OpenCore Legacy Patcher
  configures it.

Apple's components are not included in this repository; see `NOTICE.md`.

## Installing

1. Download `RTW89-macOS-<version>.pkg` from Releases, or build it yourself (below), and run it. The package is
   not signed by a registered developer, so open it with Control-click > Open. It installs:
   - `/Library/Application Support/RTW89/rtw89d` and its firmware,
   - `/Library/LaunchDaemons/com.nullmoth.rtw89d.plist`,
   - the two kernel extensions, in `/Library/Application Support/RTW89/Kexts`.
2. Add the kernel extensions to OpenCore — see [Docs/OpenCore.md](Docs/OpenCore.md).
3. Restart.

To uninstall, run `sudo "/Library/Application Support/RTW89/uninstall.sh"` and remove the two kernel
extensions from OpenCore.

## Building

Requires Xcode or the Command Line Tools. A macOS 15 SDK is used when the Command Line Tools provide one;
set `SDK=` to choose another.

```sh
make            # kernel extensions, rtw89d and rtwbctl, into build/
make package    # build/RTW89-macOS-1.0.0.pkg
```

The kernel extensions are ad-hoc built and unsigned; they load only on systems configured for unsigned
kernel extensions.

## Diagnostics

- The daemon logs to `/var/log/rtw89d.log`.
- `ioreg -r -c RTW89Bridge` and `ioreg -r -c RTW89Legacy` show the driver state.
- `build/rtwbctl` checks the bridge kernel extension (run with `sudo`).

## Repository layout

```
Kexts/RTW89Bridge     PCIe bridge kernel extension, and librtwb (its userspace client)
Kexts/RTW89Legacy     IO80211FamilyLegacy client kernel extension
Daemon                rtw89d: LinuxKPI layer, 802.11 station layer, macOS host services
Linux/rtw89           Realtek's rtw89 driver from Linux, unmodified
Firmware              Realtek RTL8922A firmware and its license
Tools                 rtwbctl diagnostic tool
Installer             LaunchDaemon, installer scripts and package definition
Docs                  OpenCore configuration guide
```

## License

BSD 3-Clause — see `LICENSE`. Third-party components are listed in `NOTICE.md`.
