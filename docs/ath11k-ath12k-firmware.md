# ath11k (QCA6390, WCN6855) and ath12k (WCN7850) PCIe firmware note

Scope: the chips the census covers. Format and method as `docs/ath10k-firmware.md`: fetch-only, never bundled (driver sourcing policy,
tier 2). Source: official kernel.org linux-firmware, tag `20261124`; every file fetched with `.../plain/<path>?h=20261124`, HTTP 200,
hashed with `shasum -a 256`, kept in no repo. The sha256 values are ours, from the tag's bytes. If a fetch fails the Wi-Fi section says
so and the card stays unused. `WHENCE` at the tag has sha256 `783450053f1668b80783e50dc84ddc1dc17379ee80cd3e7f55e8f77d5359cfdc`.

## Pin

| path in the repo | bytes | sha256 |
|---|---|---|
| `ath11k/QCA6390/hw2.0/board-2.bin` | 231980 | `4aa9f0fe15e9e2b6f9bb13b7187ed8ce035d9d46fb65fac5d5eba2c4e7edc091` |
| `ath11k/QCA6390/hw2.0/amss.bin` | 3628672 | `8ab2a06422e3989012df423bb6a156fde2c3feb4cd5db4c5d3588f674dc872ff` |
| `ath11k/QCA6390/hw2.0/m3.bin` | 266684 | `1921d25edb52f90a7a0acc7275861e14399f904d579aae9f7ab1c4d28533fad6` |
| `ath11k/WCN6855/hw2.0/regdb.bin` | 24310 | `e1b774b1feda4cab01f5a26089124059539fc31544ac34129dce45c8ff26d645` |
| `ath11k/WCN6855/hw2.0/board-2.bin` | 7479440 | `3a92de58509ee13d417241a6b17be446fa3b0fa938c4cbd8492b1be25ae0f4a7` |
| `ath11k/WCN6855/hw2.0/amss.bin` | 4988928 | `e12b23ddc4b8d2d2a10a651a5d6fdcd00f60fcae884d2cf5dad17627211fcdfd` |
| `ath11k/WCN6855/hw2.0/m3.bin` | 266684 | `0c590881870d0e6e98fc7d393ce05690e09287933b1b535e935bf5d98b77713f` |
| `ath12k/WCN7850/hw2.0/board-2.bin` | 2431968 | `6a98237c743d864773a547e81e23f0c6dc721dcd7331926bee7381e2152e00fd` |
| `ath12k/WCN7850/hw2.0/amss.bin` | 6090816 | `43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68` |
| `ath12k/WCN7850/hw2.0/m3.bin` | 299660 | `0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055` |

Per-file Notice.txt (not needed to run; listed because WHENCE names them): QCA6390 189707 B `2facd28901420b9b58248ec3c17d4ea4693165b72f36106d5537ea4bb9380f1b`; WCN6855 152394 B
`770720d03de70ff503c6d9bb6f6932fc7833d078647fe8352c6d5d49d44bbc5f`; WCN7850 142991 B `515bf4c9d620a87458e4447fe01a0e9bc384d1c3e0037cc4c3d2037b1ff25525`.

## What is not a file of its own

- **WCN6855 hw2.1** has no bytes of its own: WHENCE lines 4184-4189 are `Link:` entries, `hw2.1/{regdb,board-2,amss,m3}.bin -> ../hw2.0/...`. Fetching the
  hw2.1 path over `plain/` returns an HTML page, not the file (checked), so a hw2.1 card is served from the hw2.0 pin above. The fetch list must
  resolve the link, not download the hw2.1 path.
- **QCA6390** has no `regdb.bin` in WHENCE; **WCN7850** has none either. Only WCN6855 carries one.
- The `nfa765/` variants (`WCN6855/hw2.0/nfa765/{amss,m3}.bin`, `ath12k/WCN7850/hw2.0/ncm865/{amss,m3}.bin`) are other builds for the QCNFA765 and
  NCM865 modules; not pinned here. Which one a given card needs is not read from the driver yet (UNVERIFIED).

## WHENCE lines and licence

- ath11k block starts line 4135 (`Driver: ath11k`). QCA6390: lines 4173-4175 (board-2, amss, m3), Version `WLAN.HST.1.0.1-05266-QCAHSTSWPLZ_V2_TO_X86-1`, Notice line 4177.
  WCN6855: lines 4178-4181 (regdb, board-2, amss, m3), Version `WLAN.HSP.1.1-03125-QCAHSPSWPL_V1_V2_SILICONZ_LITE-3.6510.41`, Notice line 4183.
- ath12k block starts line 4256. WCN7850: lines 4258-4260, Version `WLAN.HMT.1.1.c7-00108-QCAHMTSWPL_V1.0_V2.0_SILICONZ_UPSTREAM-3`, Notice line 4262.
- Licence lines: line 4243 `Licence: Redistributable. See LICENSE.QualcommAtheros_ath10k for details` with `SPDX-License-Identifier: LicenseRef-LICENSE.QualcommAtheros_ath10k` closes the
  ath11k files above it, which includes QCA6390 and WCN6855. Line 4283 gives the same two lines for the ath12k block, covering WCN7850.
- The other ath11k licence line, 4251 (`LICENSE.qcom` and `NOTICE.qcom`), covers only the WCN6750 `wpss.mbn` files after it; none of ours.
- Restricted redistribution: none of the ten files above is marked restricted or "not redistributable" in WHENCE. The licence file is the same one as ath10k
  (`LICENSES/LICENSE.QualcommAtheros_ath10k`, 2713 bytes, sha256 `337a55102138d7baa143ee4a4c6c91693e0113fece35d380b2a12109e8c23b3f`, re-fetched today and equal to the ath10k note).
  Its terms are not interpreted here; the decision stays fetch-only.

Not checked: later tags, `firmware-2.bin` style single-file images for other ath11k/12k chips, whether the driver also requests a `board.bin` fallback.
