# Using RTW89 for macOS with OpenCore

This guide adds the RTL8922AE driver to an existing, working OpenCore setup on macOS Sequoia.

> [!WARNING]
> **No support is provided.** You are responsible for your own OpenCore configuration and for recovering
> your system if it does not boot. Before you change anything, back up your EFI folder and keep a USB
> installer or a second, known-good boot entry available.

## 1. Modern Wireless prerequisites

RTW89Legacy.kext is a client of Apple's legacy Wi-Fi stack, which macOS Sequoia no longer includes. You need
the same components that OpenCore Legacy Patcher's **Modern Wireless** support provides:

| Component | Source | How it is installed |
|---|---|---|
| `IOSkywalkFamily.kext` from macOS 13 | OpenCore Legacy Patcher | Injected by OpenCore, system copy blocked (below) |
| `IO80211FamilyLegacy.kext` from macOS 13, with its `Contents/PlugIns` folder removed | OpenCore Legacy Patcher | Injected by OpenCore (below) |
| macOS 13.7.2 Wi-Fi user space: `airportd`, `wifip2pd`, `WiFiAgent.app`, and the `CoreWLAN`, `CoreWiFi`, `IO80211` and `WiFiPeerToPeer` frameworks | OpenCore Legacy Patcher's root patch payloads | Root patch to the system volume |

OpenCore Legacy Patcher applies its Modern Wireless root patch automatically only when it detects a
supported Broadcom card. On a system with only an RTL8922AE it may not offer the patch, in which case you
must install these components yourself. This project does not automate that step and does not redistribute
Apple's files.

Remove `Contents/PlugIns` from `IO80211FamilyLegacy.kext` before injecting it: the plug-ins are Apple's
Broadcom drivers, which have no hardware to drive here.

## 2. Copy the kernel extensions

Copy these to `EFI/OC/Kexts`:

- `IOSkywalkFamily.kext` (macOS 13)
- `IO80211FamilyLegacy.kext` (macOS 13, PlugIns removed)
- `RTW89Bridge.kext` and `RTW89Legacy.kext` from `/Library/Application Support/RTW89/Kexts`

## 3. Edit config.plist

### Kernel > Add

Add these four entries **in this order**, after any kernel extensions they do not depend on (for example
Lilu). Order matters: each one depends on the one before it.

| BundlePath | ExecutablePath | MinKernel | MaxKernel |
|---|---|---|---|
| `IOSkywalkFamily.kext` | `Contents/MacOS/IOSkywalkFamily` | `23.0.0` | |
| `IO80211FamilyLegacy.kext` | `Contents/MacOS/IO80211FamilyLegacy` | `23.0.0` | |
| `RTW89Bridge.kext` | `Contents/MacOS/RTW89Bridge` | `24.5.0` | `24.99.99` |
| `RTW89Legacy.kext` | `Contents/MacOS/RTW89Legacy` | `23.0.0` | |

For every entry: `Arch` = `x86_64`, `Enabled` = `true`, `PlistPath` = `Contents/Info.plist`.

`RTW89Bridge.kext` is limited to macOS 15.5 through 15.x because it is built against the macOS 15 kernel
interfaces.

### Kernel > Block

| Identifier | Strategy | MinKernel | Arch |
|---|---|---|---|
| `com.apple.iokit.IOSkywalkFamily` | `Exclude` | `23.0.0` | `Any` |

This prevents the system's own IOSkywalkFamily from loading in place of the injected macOS 13 copy.

### Security

The kernel extensions are unsigned. Your configuration must allow unsigned kernel extensions, as OpenCore
Legacy Patcher's does (System Integrity Protection with kernel extension signing disabled, set through
`csr-active-config`).

### IOMMU

The driver works with or without an IOMMU. `Kernel > Quirks > DisableIoMapper` may be either value.

## 4. Restart and check

After restarting:

```sh
kextstat | grep -E "IOSkywalkFamily|IO80211FamilyLegacy|RTW89"
ioreg -r -c RTW89Legacy | grep rtwl-
tail /var/log/rtw89d.log
```

All four kernel extensions should be loaded, and the Wi-Fi menu should list nearby networks within a few
seconds of login.

## Removing the driver

1. Run `sudo "/Library/Application Support/RTW89/uninstall.sh"`.
2. Remove the four `Kernel > Add` entries and the `Kernel > Block` entry, and delete the kernel extensions
   from `EFI/OC/Kexts`.
3. Restart.
