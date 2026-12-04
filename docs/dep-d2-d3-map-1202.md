# DEP-D2 and DEP-D3: how the coverage and master-plan items map to manifest rows

D1 (the schema, `p1401/components.py`, `p1401/components.json`, `tests/test_components.py`, commit 5a102f9) now exists, so each
item below is a row or a note in it. Status is from `docs/remaining-status-1202.tsv`; nothing here was run.

## D2: the coverage items (instructions/DEPENDENCIES-MANIFEST.md, L-items)
| item | what it asks | where it lives now | status |
|---|---|---|---|
| L2 | one pinned manifest, no live feeds | components.json rows; commit 43b9073 | partial: AMD_Vanilla pin is PLT-C1 (done, a174cca8); the per-OS itlwm Sonoma split and the engine log line need a build and a PC |
| L3 | ask authors for licences | `permission_url` field and the arm that a none/restricted/tool-payload row must be T3 (1ac88bf) | owner: sending the requests is the owner's go |
| L5 | NOTICE fixes | generated NOTICE block (1ac88bf) | done in lib-clean; the metal2vulkan LGPL source offer is in rel/driver/NOTICE |
| L8 | T3 rows for third-party-site "releases" | 43b9073 NOTICE part | partial: which of the six kexts the engine fetches by default is UNVERIFIED |
| L1 (engine seam, D1 step 3) | engine reads the manifest, not latest.json | not started | owner: L1 decision, then an engine edit |

## D3: the master-plan items (C-items)
| item | what it asks | where it lives now | status |
|---|---|---|---|
| C1 | OpenCore build identity | built_in_tree rows checked against files and `validate.NULLMOTH_OC` | done (DEP-C1); the build script itself is absent, as recorded |
| C2 | stale pins | docs/PINNED-DECISIONS.md, all holds | done (DEP-C2); changelogs not read |
| C3 | apk and MacKernelSDK pins | `build_mtkwlan.sh` pins MacKernelSDK 3f75008 and stops on mismatch | partial: apk pinning needs a Docker build |
| C4 | NuGet and pip locks | daec955 hashed Python requirement and NuGet lock properties | owner: the NuGet lock file needs a .NET SDK on the mini |
| C5 | sha256 for AppleIGB and AppleMCEReporterDisabler | T3 link-only conclusion; RealtekBluetoothFirmware digest recorded | done (DEP-C5) |

The earlier "grep for refs/heads/master and latest.json in p1401 found no live-feed decision" note was UNVERIFIED (the grep
`--include` failed on that shell); re-run it on the mini before calling L2 closed.
