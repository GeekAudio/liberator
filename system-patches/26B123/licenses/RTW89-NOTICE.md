# Third-Party Notices

RTW89 for macOS is distributed under the BSD 3-Clause License (see `LICENSE`). It includes the
following third-party components, each under its own license.

## Realtek rtw89 driver — `Linux/rtw89/`

The Realtek rtw89 wireless driver from the Linux kernel, included unmodified.
Copyright (c) Realtek Corporation. Each file carries `SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause`;
it is used here under the BSD-3-Clause option.

## FreeBSD LinuxKPI and net80211 headers — `Daemon/compat/vendor/`

802.11 headers from FreeBSD's LinuxKPI and net80211, included unmodified. Copyright (c) The FreeBSD
Foundation, Atsushi Onoe, David Young and others, under the BSD-2-Clause and BSD-3-Clause licenses stated
in each file.

## Realtek RTL8922A firmware — `Firmware/rtw89/`

Firmware images from the linux-firmware project. Copyright (c) Realtek Semiconductor Corporation.
Redistributed under the terms in `Firmware/LICENCE.rtlwifi_firmware.txt`.

## Not included

RTW89Legacy.kext is a client of Apple's IO80211FamilyLegacy. Apple's IO80211FamilyLegacy, IOSkywalkFamily
and airportd are **not** part of this project and are not redistributed here; they are provided on your
system by OpenCore Legacy Patcher's Modern Wireless support.

## Acknowledgments

The userspace 802.11 layer follows the interface and naming of FreeBSD's LinuxKPI 802.11 implementation
by Björn A. Zeeb (The FreeBSD Foundation), and its behavior is checked against Linux mac80211/cfg80211 and
the Broadcom brcmfmac driver. Thanks to the OpenCore and OpenCore Legacy Patcher projects.
