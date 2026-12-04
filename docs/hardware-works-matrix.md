# Works reports (GHN-N25): rows for the hardware matrix

Source for every row is the issue number in nullmoth/nvidia-macos-driver; nothing here was tested by us. "n/s" means the
report does not say. Add these under the GPU/CPU/board rows of HARDWARE-SUPPORT.md; the matrix grows by 17 machines
(482 and 483 are one machine, 650 and 632 are one build family but two reports with the same CPU and GPU).

| Issue | GPU | CPU | Board / laptop | macOS | Driver | Notes |
|---|---|---|---|---|---|---|
| 650 | RTX 3070 | Ryzen 5 5700 | desktop (n/s) | 26 | n/s | 120+ fps most of the time; log report NM-V3PYKA0S |
| 632 | RTX 3070 (10de:2488) | Ryzen 5 5700 | desktop (n/s) | 26.6.2 (25G83) | 3.0.2 community build on NullMoth 3.0 | pre-allocated large-window surfaces; third-party package, not ours; NM-YH8YK4S0 |
| 649 | GTX 1650 (10de:1f9d) | Tiger Lake-H | Lenovo IdeaPad Gaming 3 15IHU6, muxless | 26.7.3 | 3.1 | compute only, desktop stays on Intel Xe; Metal 4 |
| 601 | GTX 1650 Mobile | i7-9750H | Dell Inspiron 7590 | 15.8.3 | 1401 3.0.0 | had to remove own dGPU-disable SSDT and _WAK patch |
| 570 | RTX 3070 Laptop | Ryzen 7 5800H | Lenovo Legion R9000P 2021 | n/s | n/s | HDMI out works, internal panel not yet; Metal 4 confirmed |
| 529 | RTX 3070 (10de:2484) | i9-13900KF | ASUS ROG STRIX Z790-A | 15.8.2 | 2.8.1 (2.7.2 panics) | first ~6 boots panicked, then stable; MacPro7,1 |
| 517 | GTX 1660 Ti | i3-10105 | COLORFUL H510M-T M.2 V20A | n/s | n/s | |
| 506 | RTX 5060 | Ryzen 7 5700X | B550I (n/s) | n/s | n/s | Metal score below expectation |
| 502 | RTX 3050 8 GB | Ryzen 7 5700X | ASUS TUF GAMING B550M Plus | n/s | n/s | video lags on Chromium browsers |
| 492 | RTX 4070 12 GB | i5-11400 | ASUS PRIME B560-PLUS | 26.7.2 | 2.6.4 | Above 4G and ReBAR on, CSM off, DisplayPort |
| 484 | RTX 5080 | Ryzen 7 9800X3D | ASUS B850-F | Tahoe | n/s | after the update to Tahoe the boot-args had to be fixed by hand |
| 482 / 483 | RTX 3060 12 GB | i7-9700K | ASRock Z390 Pro4 | 26.7.2 (25G332) | 2.6.6 | CSM must be on; iGPU headless; Geekbench Metal picks the iGPU; iMac20,1 |
| 170 | GTX 1650 Mobile (10de:1f91) | i7-9750H | Dell XPS 15 7590 | 15.8.1 | 1.14.7 | Metal compute verified; Intel drives displays |
| 155 | RTX 4060 Laptop (10de:28e0) | i7-13620H | Lenovo LOQ 15IRH8 (MUX) | 15.8.1 | 1.14.2 | iGPU disabled in BIOS, manual install.sh |
| 130 | RTX 3050 8 GB (10de:2507) | i5-11400 | Gigabyte B560M H | 15.8.1 | 1.13.0 | black screen until NVMTL_NO_SURFACE_PAGEOFF=1 in nvrm610.conf |
| 104 | GTX 1650 Mobile (10de:1f99) | i7-10750H | Lenovo (subsystem 17aa:3fa2), Optimus | 15.7.4 | n/s | go(2) with BAR1 not placed; WindowServer stable |
| 82 | RTX 2070 Super (10de:1e91) | n/s | Monster T5-class, MSHybrid | 26.7 | 1.0.9 | external display on the NVIDIA GPU; 1.0.11 and newer gave black (#51) |
