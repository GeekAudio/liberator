# lib-gate summary, 2 Dec 2026 (branch b8/lib-gate)

1. N15 (#672 RTD3): channel-allocation mark patch, `n15-672-rtd3-work-mark.patch`, host test with a name-list negative arm; kext not compiled.
2. N16 (NMXAudio soft gain): `n16-501-nmxaudio-soft-gain.patch` with `test_nmx_gain.py`; hardware proof still open.
3. Kernel census tools (`cpu-census.sh`, `cpu-census-where.sh`): VMX/VERW excluded, per-mnemonic BMI counts, selftests; ROM-S1 verdict proven offline.
4. GPU-A4b efidoctor installed-BAR fix (f1bae20) and the batch review of patches 3, 11, 15, 17, 18 (`docs/batch-review-1202.md`).
5. Golden Gate leftover check now uses a private temp folder, with controls (9aee38d); the mini run was the lead's.
6. Integration merge review (`docs/integration-review-1202.md`): five findings for lib-cover; the suite numbers in it are from a laptop run, superseded by the mini run.
7. RET-S7 (I225/I226): draft with the mini-verified AppleIGC v1.9 asset facts; AppleIGC licence set to GPL-2.0 with a failing-on-"none" test (cfba8f1), owner to confirm; unmatched ids, upstream panics and kext source are open points.
8. RPL-S3: `tests/test_wrx_chipset_quirks.py` pins WRX80/WRX90/blank chipset behaviour (b2103a1).
9. AUD-A1: self-contained `aud-a1-install-audio.sh` plus 10-arm test, 10 of 10 on the mini; open: kext in a non-NVIDIA package, the app hook, one AMD/Intel-GPU PC on 26.
10. Mistakes owned: a web lookup and a full suite run on the laptop, both before the rules were restated. Not done: RNV-N10 (held for N8), every needs-hardware row.
