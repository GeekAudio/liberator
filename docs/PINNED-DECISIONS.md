# Pinned versions: hold or bump

Each upstream that has a newer release than the one 1401 pins has a written decision here. Changelogs listed as "not read"
have not been read, so none of these is a bump.

| Component | Pinned | Newer | Decision | Reason |
|---|---|---|---|---|
| WhateverXe | 0.8.6 (`mac/Resources/nullmoth-setup.sh`, `p1401/components.json`) | 0.8.7 | hold | changelog not read; both pins move together in one change |
| Hardware Sniffer | commit 6570f91 (`upstream/PINNED.json`) | 2.1.2 | hold | changelog not read; vendored unmodified, so a bump re-runs the unmodified-tree check |
| OpCore Simplify | commit 814061d (`upstream/PINNED.json`) | 37e5eaa (2026-11-28) | hold | changelog not read |
| NVIDIA open GPU kernel modules | 615.78.08 | 620.85.02 | hold | every driver update is built and tested on 615 first |
| OpenCore | the build feed's current build (`components.json`, 1.0.9) | none | follow the feed | the patched OpenCore.efi files in the tree are used only for builds `6d8490d` and `ebea824` (`p1401/validate.py`); other builds keep their own |
| MacKernelSDK (Wi-Fi kext build) | commit 3f75008 | none | pinned | `tools/build/build_mtkwlan.sh` stops when the checkout differs |

Files built by NullMoth from a pinned upstream commit are listed under `built_in_tree` in `p1401/components.json`, each with
the SHA-256 of the file in this tree.
