# Draft replies for GHN-N24 support issues (nullmoth/nvidia-macos-driver). Not posted; the owner posts them.

Checked against the driver CHANGELOG (rel/driver origin/main) on 12-02: Tahoe is covered by 2.9. The RTX A1000 is not in that CHANGELOG, so #396 promises nothing.

## #36 "Is it supported on Tahoe?"
Yes. Tahoe (macOS 26) has been supported since 2.9; update to the latest release. The 1401 app installs the driver on it. If you hit a problem, send the logs report ID from the app and we will look at it.
NullMoth

## #192 "[Suppurt] macOS Tahoe"
Tahoe (macOS 26) has been supported since 2.9; update to the latest release. if it still fails on your machine, open a new issue with the report ID from the 1401 app (Send logs).
NullMoth

## #416 "Add older macOS support"
Older macOS releases are available as an experimental option; see the "Experimental: older macOS releases" section of the CHANGELOG. They get less testing than Sequoia and Tahoe, so say which one you tried and send a logs report ID if it fails.
NullMoth

## #123 "other vendor GPU support?"
Other vendors are covered by separate work: AMD and Intel graphics have their own stacks in Liberator, not in this NVIDIA driver. Tell us the exact card and we will say which route it takes and what state it is in.
NullMoth

## #396 "Add support to RTX A1000"
The RTX A1000 is on our list as a card to add. A report in #628 shows it working inside a virtual machine; we have not confirmed it on bare metal. If you can send a logs report ID from a machine with the card, that helps us move it up.
NullMoth

## #494 "RTX 3080 Ti + Intel UHD 770: dual-GPU Metal compute, Metal 3 reporting discrepancy"
Thank you for the report and the test files. Two GPUs in one machine is a case we support in a limited way: one NVIDIA card is accelerated per boot, and the other card keeps its own driver (here Intel's). Your direct Metal query shows the card still has the Metal 3 feature family and ray tracing, so the "Metal 2" line in System Information looks like a reporting difference after the second graphics driver was added, not a loss of features. To see which flag differs, please run `system_profiler SPDisplaysDataType` before and after installing WhateverXe Graphics and attach both outputs.
Code: one accelerated card, chosen by the selector (docs/AUTO-PRIMARY-GPU.md; kexts/NVPrimarySelector/NVPrimarySelector.cpp:73-81); status of several cards in docs/MULTI-GPU-DESIGN.md "Status in 2.9".
NullMoth

## #209 "Allow secondary GPU to work as well" (RTX 5080 + Radeon WX 7100)
Today the driver accelerates one NVIDIA card per boot, the one that owns the screen. It only matches NVIDIA cards (kexts/NVRM/Info.plist:52-62, vendor 0x10DE), so it does not stop your Radeon from using Apple's own driver; the two can both be present. Using several NVIDIA cards at once is off by default and needs the boot argument `nvmultigpu=1` (kexts/NVRM/NVRM.cpp:85); even then each program gets one card, and one program does not drive two (docs/MULTI-GPU-DESIGN.md, "Slice 5"). Please keep the Radeon if you want a second display or its compute; you don't need to remove it. If anything on your machine contradicts this, send the logs report ID from the 1401 app.
NullMoth

## "Remove NVIDIA driver" did not work (Discord report; BUG-10)
Thank you for the report. We went through every way the driver is removed (the app button, the uninstall script, and the "Remove driver" entry in the boot menu) and compared what the install puts down with what the removal takes away. Removal already took the driver files, the kernel collection, the start-up jobs and the boot counters. It missed a few leftover files in /Library/NullMoth (the recorded macOS version, the restore marker and two logs) and one stored boot counter; on a Mac started through OpenCore it also left the driver's boot arguments, including -nvoff, in the stored boot settings. All of those are now cleared when the driver is removed. Your own boot arguments and the backup copies of what the install replaced are kept. Please remove the driver again on the next build and tell us what you see; if it still stays, send the report ID from the app and say which way you removed it (button or boot menu).
NullMoth
