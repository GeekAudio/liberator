# ath10k (QCA6174 / QCA9377 PCIe) firmware note

Scope: PCIe cards only (QCA6174 hw3.0, QCA9377 hw1.0). The census (`tools/census/ath10k-census.sh`) leaves out the
AHB, SDIO, USB, SNOC and QMI front ends.

Files the driver loads from its firmware directory (`ath10k/QCA6174/hw3.0/`):

| file | what | note |
|---|---|---|
| `firmware-6.bin` | the firmware image container (API 6) | newest API the 7.3 driver tries first; `firmware-5.bin` and `firmware-4.bin` are fallbacks |
| `board-2.bin` | board data container, picked by board id / SMBIOS strings | `board.bin` is the older single-board fallback |

Sourcing: fetch-only, never bundled. The files come from the linux-firmware repository on the user's machine at install
time, pinned to a tag and sha256 in the manifest, per the driver sourcing policy (tier 2). Qualcomm's redistribution terms
for these blobs are not ours to restate, so no NullMoth package carries them. If the fetch fails the Wi-Fi section says so
and the card stays unused; nothing falls back to an unpinned download.

## Pin (read from the tag, not from main, 2026-12-02)

Source: linux-firmware, official kernel.org git `https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git`.
Newest tag then: `20261124` (tag object `fb38917ad9afbb1df16de8c2d1caa3afbbea312d`, from `git ls-remote --tags`; the tags before it
were 20261019, 20260916, 20260910). Every file below was fetched with
`.../plain/<path>?h=20261124` over HTTP 200 into a scratch folder, hashed with `shasum -a 256`, and not kept anywhere in a repo.
The sha256 values are therefore ours, computed from the tag's bytes; no checksum list from the upstream was used. The gitlab.com
mirror was not consulted.

| path in the repo | bytes | sha256 |
|---|---|---|
| `ath10k/QCA6174/hw3.0/firmware-6.bin` | 706360 | `04d3bad5efa3f9fbe3ba53fd3e25fa9b0585ed227eea8111303b4e08861f979d` |
| `ath10k/QCA6174/hw3.0/board-2.bin` | 740076 | `66e83dde1c9af535df1fcd17c72971a96a263357300e921b358d35a353227d60` |
| `ath10k/QCA9377/hw1.0/firmware-6.bin` | 751436 | `8f8b002fccfe81d42238f27dd1f56d189604f180bd4772c7c8e75ae1fef16f01` |
| `ath10k/QCA9377/hw1.0/board-2.bin` | 304308 | `0fdcc7838f478da81704de88f7b33e28862110c6d5decf7818543f8e37e6cd98` |

WHENCE at the tag (`WHENCE` sha256 `783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`), section "Driver: ath10k"
(line 4050):

- line 4065 `File: ath10k/QCA6174/hw3.0/board-2.bin`
- line 4069 `File: ath10k/QCA6174/hw3.0/firmware-6.bin`, line 4070 `Version: WLAN.RM.4.4.1-00309-`
- line 4076 `File: ath10k/QCA9377/hw1.0/board-2.bin`
- line 4103 `File: ath10k/QCA9377/hw1.0/firmware-6.bin`, line 4104 `Version: WLAN.TF.2.1-00021-QCARMSWP-1`
- line 4119 `Licence: Redistributable. See LICENSE.QualcommAtheros_ath10k for details`, line 4120
  `SPDX-License-Identifier: LicenseRef-LICENSE.QualcommAtheros_ath10k` (this one licence line closes the whole block, so it covers all four files)

Licence file: `LICENSES/LICENSE.QualcommAtheros_ath10k` at the tag (sha256
`337a55102138d7baa143ee4a4c6c91693e0113fece35d380b2a12109e8c23b3f`). WHENCE names it without the `LICENSES/` directory; at this tag
the file sits under `LICENSES/` (the top-level path returns 404). Its opening terms allow redistribution in binary form, unmodified,
for use with a Qualcomm Atheros chipset; this document does not interpret the rest, and the decision stays fetch-only.

Not checked: the QCA9377 `firmware-5.bin` fallback (WHENCE lists it; the driver tries API 6 first), the `notice_ath10k_firmware-6.txt`
files, and whether the bytes of a later tag differ. Re-pin when the fetch list is built.
