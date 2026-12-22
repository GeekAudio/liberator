# Changelog

## Liberator Beta 12
Version 0.12.0, built for its own kit (release tag v3.0.0-beta.12).

### Graphics: NVIDIA

- GTX 750 to GTX 1000 (Maxwell and Pascal). When no NVIDIA card in the PC is one NullMoth's driver runs, the NullMoth NVIDIA driver is now turned off, so these cards can reach NVIDIA's own driver through the bridge. Before, NullMoth's driver claimed them first.
- Login window no longer waits 300 or 600 seconds for a screen that cannot come. It starts once the system has gone quiet, and the start is judged healthy when the desktop is steady, not by one fixed wait.
- GTX 600 and 700 (Kepler). A Kepler card that Apple's own drivers in macOS 26 run is recognised, and Apple's Kepler drivers are carried into macOS 27 when they match what the kit built. Golden Gate stages it on Apple's drivers, and it is checked that the set links against the macOS 27.2 kernel. The kit-build script for the Kepler set also got a fix: the installer image is now mounted on the startup disk instead of the work folder, because an external drive that ignores ownership cannot take it. Every stop in that step now says which step failed.
- Cards older than Kepler (Tesla and Fermi). The machine gets a desktop on the basic display with no acceleration, and the app says so in one sentence. NullMoth's NVIDIA driver is never staged for them. The login window no longer waits for a screen head that cannot come.
- Laptops. The NVIDIA display driver now publishes which connectors the card lists, which hold a display, which it calls internal, and why a screen buffer was refused; the start report carries those lines. This does not fix NVIDIA laptops (see below), but a report from one now shows what decided the outcome.
- A start on which the NVIDIA driver does not arm now turns the display preference off, so the window server does not take the armed path left on by an earlier good start.

### Graphics: Intel

- Ivy Bridge, Haswell, Broadwell. Golden Gate says in one sentence whether the machine got Apple's macOS 12 Intel drivers or the test driver, and how to get the accelerated one.
- Skylake. A chip shown as Kaby Lake gets Apple's Kaby Lake driver. A chip shown as itself goes the test route, with a sentence on how to get that driver.
- Sandy Bridge. It now has its own route: the test path, with the test GPU driver kept off, the basic display, and one clear sentence that there is no acceleration.
- Kaby Lake, Coffee Lake, Comet Lake, Ice Lake. Their Metal drivers, rebuilt from the macOS 26 cache, now fit their header (the old rebuild failed with "load commands need 4,040 bytes, header room is 4,016"). Drivers that exist only in macOS 26's cache are all rebuilt and placed into macOS 27's bundles in one install. Fixes the reports #60, #43, #22 and #32 in the code. None has run on an Intel card yet.
- Intel Xe (Tiger Lake, Alder Lake, Raptor Lake). Graphics that the WhateverXe driver runs in macOS 26 is carried to macOS 27 whole: its third kext is no longer dropped because of its name, its five bundles go to the GPU bundles folder, and Apple's own Intel bundles are not pulled in beside them.
- Intel Arc (A-series). The kit now carries the ArcXe driver as its own package, with its own routing and start-up argument. Golden Gate stages an Arc card on it.
- No-acceleration desktops. When the AMD or Intel driver finishes its attach without a screen (failed, rendering only, or no display), the login window no longer waits 300 seconds, and the start report says which case it was. The sentence for chips that no Metal driver exists for now says what was actually seen: a desktop without acceleration has started on one PC and failed on a Mac.

### Graphics: AMD

- The RX 9000 package goes only to the three cards its drivers match (RX 9070, RX 9070 XT, RX 9060 XT). Another RX 9000 card no longer gets drivers that would never attach.
- The RX 9000 and Arc packages can be set up or renewed from macOS 27 itself. Before, both stopped there with a volume error.
- The RX 9000 service runs as root from /usr/local, so the installer refuses a /usr or /usr/local that a user can write. It says how to give the folder back to root.
- Apple's AMD, Intel and real-Mac drivers now actually load. macOS 27 loads these through a helper that did not run before for these machines, so the drivers never loaded and macOS 27 started with none. The package now places the helper, its launch job and its skip list, keeps them for its own removal, and refuses to install if the helper is missing. This is the likely cause of several "never healthy" AMD reports (for example #61, #27, #30); it has been proven only on the Mac Pro below.
- Every AMD chip family now lands on a defined route with its own sentence: Navi 1x, Navi 3x, Vega, and pre-Polaris GCN each get one, and every AMD id the 1401 app knows is staged on a route.
- Polaris. Machines that never reached an accelerated desktop are now staged on Apple's drivers.
- AMD cards that Apple's drivers cover. A steady desktop is reported healthy and the report says how it was judged. The report tells an owner whose card Apple covers that the test route gives only the firmware's display.
- Staging says when a kernel patch an AMD PC needs cannot be carried, and reports the real graphics path in the report. It warns instead of stopping, so a machine that installs today still installs.
- Radeon RX 9000. The kit now carries a community RDNA4 driver for macOS 27 as its own package. Golden Gate stages an RX 9000 card on it, and the login step gives the session the card's Metal device. The installer no longer follows files it finds under fixed names in a shared temporary folder, makes the names the driver's service needs, and clears the quarantine flag.
- Ryzen processor graphics. Golden Gate recognises them and says what macOS 27 gives them. NullMoth cannot carry a driver for them, so they start on the firmware's display. If you have your own Ryzen graphics plug-in for macOS 26, it can now be turned on for macOS 27 by name while NullMoth carries Apple's AMD drivers.

### Installer and setup

- A driver the kit carries for your card must link, or the install stops. Before, one that failed to link could be left out quietly and macOS 27 would start without it. When your macOS 26 holds an older copy of the same driver, the kit's copy is the one linked.
- A stop after a card's kernel drivers are linked now says so, and tells you to run the install again or remove it before starting macOS 27.
- Setup now fixes the EFI itself instead of stopping. A missing experimental GPU driver is downloaded from the pinned package, checked against its checksums and copied in. AMFIPass listed before Lilu is moved to just after it.
- Files placed by the kit lose the "downloaded from the internet" flag. macOS refuses launch jobs that carry it (error 155), and a laptop report showed every kit job refused, so macOS 27 started with no driver at all. All four packages now remove the flag from every file they place, and a measurement of macOS 27.2 shows why the old copy methods did not.
- Kernel patches and loader: the packages place the loader the one way that works (it keeps the entitlement macOS needs), and look for it where the kit actually keeps it. Before, the test package could not be installed through the app at all.
- A dry run that cannot succeed now says so before anything is installed. The Apple drivers' dry run links the drivers against macOS 27.2 and ends with an error if they do not link. A PC whose kit carries the test drivers then takes those instead. A dry run that links needs Apple's Kernel Debug Kit (about 1.2 GB), which is downloaded once and kept for the next run.
- A Debug Kit without a monitor-control driver no longer stops the whole install. A Ryzen laptop could not finish at all because of it. Monitor control carries brightness and external-screen settings, not the picture, so it is left out when the Debug Kit lacks it.
- FileVault: do not turn it on while macOS 27 is being set up. Setup Assistant offers it, and a volume encrypted at that point cannot be read by the start-up path, so macOS 27 does not boot at all. Apple gives no way to hide that pane from here, so the app warns where you choose, the step-by-step guide warns, and the finishing step refuses if FileVault was turned on. Turn it on from System Settings only after the machine is known to start.
- A dry run of the Apple package no longer needs the NVIDIA package beside it, and it reports a missing loader instead of stopping.
- Start-up files for a card: a GPU address-range setting you chose is kept; without one the cap stays 8. Before, 8 was forced on every NVIDIA PC.
- The kit packer stops when the kit's file list names a kext the kit does not hold.
- The kit packer stops if the archive could not be written. Before, a failed write could still give an archive and a checksum for it.
- Installing or updating on macOS 27 from inside the app no longer asks for the macOS 15/26 driver package. On macOS 27 the install is the kit's own. Before, "Show me the changes" and "Install the driver" refused unless that package happened to be in Downloads or on a stick, which a Mac freshly moved to macOS 27 does not have.
- A macOS 27 lay-down that stops late now removes the volumes it made. Before, it removed nothing, said it had, and deleted the kit's DriverKit recipe, so the next attempt failed as well.
- Removing the system package puts Apple's files back before it removes anything. The system volume is made writable first and every put-back is checked; if one fails, nothing is removed. Before, a failed put-back could leave the window server's job naming files that were gone, and the next start had no desktop.
- A driver file that could not be copied completely is no longer installed as if it were whole (Apple-driver package). The install stops and the original stays kept.
- RX 9000 package: the Metal driver and its service change places by rename, so there is no moment where neither copy is there.
- The app offers the GTX 600/700 kit only for the cards setup accepts.
- EFI builds made outside Golden Gate no longer carry the Intel Arc argument or the RX 9000 start-up kext, which belong only to machines with those cards.
- NVIDIA firmware (GTX 900 and 1000) no longer comes from NullMoth's server. NVIDIA's licence allows redistribution only for open-source systems, so this firmware is always fetched on your Mac from its published source and checked file by file. This replaces the Beta 11 note that said GTX 900/1000 firmware came from NullMoth's server.
- Windows USB-stick check. A stick that is not ready yet is retried instead of being called dead. This covers the two Windows errors behind most "the stick stopped answering" reports in one support week (error 21, not ready, and error 5, access denied). If the error does not clear, the message names the program holding the stick.
- An update over an existing macOS 27 no longer stops when it has to replace a start-up script that changed. The copy of the replaced file was being written beside its dated backup folder and the install stopped there. Found by installing this kit on a real Mac that already ran macOS 27.
- Uninstalling the system package puts the programs it routed for Apple-silicon apps back before it removes the tools that do that.
- Uninstalling the NVIDIA package unlocks a locked collection before putting the original back, and leaves the shared collection loader in place while another graphics package still uses it.
- A setup step that runs out of time now says it may still be running and asks for a restart before another try.
- Display settings changed in the settings panel (HDR, colour depth, refresh rate and the rest) now survive a restart on a Mac started by OpenCore. They were written to NVRAM alone, and OpenCore put its config's own boot arguments back at the next start; the config's line is changed too now, with a backup of the config beside it.
- Realtek Wi-Fi (RTL8922AE): the driver kept the last network's key in memory and put it into any later join that came without one, so a join to a different network, or to an open one, could go out with the first network's key. A kept key now belongs to the first network joined after it arrived and to that one only, and turning Wi-Fi off forgets it.

### Start-up and reports

- Stuck at the wallpaper with no login window (issue #21). Many OpenCore builds load a small kext that has no code of its own and only adds an entry for one of Apple's drivers. Two kinds named a driver macOS 27 does not load: `CPUFriendDataProvider` (Apple's ACPI platform driver, which NullMoth's platform driver replaces on macOS 27) and Broadcom Wi-Fi injectors (Apple's Broadcom drivers are gone from macOS 27). The entry then waited forever for its driver, every processor stayed busy, and the desktop never came. Golden Gate now keeps such a kext on macOS 26 and says so. One in seven machines that sent a report in December carried the first kind. Run the installer again to pick this up.
- A start that never goes quiet names the services holding it. One machine got through the whole bring-up and then showed a black screen forever. The list of busy services now runs once, 90 seconds after the start, and only when the system is still busy.
- Restarts that cannot help are no longer made. The NVIDIA start used to restart the machine at 150 seconds with no display, up to twice, even when none of the four driver extensions had loaded. It now restarts only when every extension is loaded and the automatic retry failed again.
- An idle desktop is no longer called a failure. A desktop that is still running and has failed no frame, only because nothing moved, is reported healthy. It was the most common ending on a supported card and was reported as a failed start.
- PCI messages (a card's interrupts) are aimed at the processor that is starting the machine. Before, the platform aimed them at the first processor in the firmware table. A table that lists its processors only in the newer form gave no card any message interrupts, so a graphics driver that needs them never brought up a display. This is inferred from the code and has not been run on hardware; an owner's "empty interrupt lists" report is what it should fix. A PCI message controller with no base vector number is still refused, now with a line naming the controller and what it carried.
- The start report now carries more of what decided the outcome: every graphics driver loaded with its version, the NVIDIA driver's interrupt sentence, the platform's PCI message sentence, what the NVIDIA card says about its screens, and the hang and stop details below.
- The app's uninstaller says which road started the removal, and the app names itself when it runs it.
- Reports from one machine are counted once. A report now carries a short digest of the hardware ID (naming nobody), so a machine whose processor name was changed by OpenCore is no longer counted twice.
- Kernel collections can be replaced on an update. The system volume was not made writable first ("could not place BootKernelExtensions.kc").

### Programs translated for Intel (Apple-silicon apps)

- The translation engine in the kit is rebuilt for this release. Beta 11 carried the Beta 10 engine. The two changes below are in the engine, so they need this kit.
- A program that crashes in a loop now stops with a record. Finder died this way on every window: it kept re-entering the crash handler, 64 launches in one boot. Past a safe depth the process now stops with a record naming the signal, the address and the depth, and the crash reporter's own report carries it. A jump to address 0 is recorded with what was on the stack.
- A frozen program can say where it is. The Dock froze on every right-click and a sample named nothing useful. It now writes where it is stuck to a file beside the stop records, and Send logs carries up to twelve of those files.

### Documentation

- Contributing says in one place that help from AI tools is welcome when it has been checked.
- Troubleshooting says that an unchecked report is what gets closed, whoever wrote it.
- Source for every program in the kit that is NullMoth's own is now public: the NVIDIA driver for macOS 27 (kernel extensions, Metal plugin, shader translator, the NVK patches), the Wi-Fi driver, the Intel and AMD test graphics driver, the EFI, NVRAM, SMBIOS and I/O APIC kernel extensions, the collection loader and the small start-up helpers join the interpreter and the rest in `source/`. `SOURCE.md` lists each program in the kit and where its source is. Three small helpers whose first source was not kept were written again from the shipped programs and build to the same instructions.

### Already in Beta 11

The GTX 900 and 1000 test driver choice in the app and the Send logs change were already in the Beta 11 notes. They are not repeated.

## Liberator Beta 11
- Version 0.11.0, built for its own kit (release tag v3.0.0-beta.11).
- The GPU firmware for Intel and AMD graphics (and for GTX 900/1000 cards) now comes from NullMoth's server first, each file checked against its published SHA-256. GitLab and kernel.org are used only for a file the server does not have.
- Install, update and removal show their steps while they run, with how long they have been running. Before, the window stayed empty until the end.
- Saving driver settings works again. Every save failed with "cannot overwrite existing file".
- On a real Mac that OpenCore Legacy Patcher set up (a Mac Pro 2013, for one), the older graphics card drivers are no longer offered when the card already has graphics acceleration. Installing them would have put a second copy of the same drivers beside the working ones.
- With a GTX 900 or GTX 1000 card, the app now asks whether to install the test driver for it on macOS 27. Before, only the command line could choose it.
- Send logs now records a file it could not write or delete instead of skipping it without a word.
- Before a release, every download the app or its scripts can make is now checked on the server, GPU firmware included.

## Liberator Beta 10
- Version 0.10.0, built for its own kit (release tag v3.0.0-beta.10).
- Prepare for Golden Gate works again. Beta 8 and Beta 9 read their own state file wrongly and stopped every run with "the Golden Gate state on the startup partition could not be read"; that was why most moves had to be done by hand.
- A startup partition whose files were made again after an earlier Golden Gate (a fresh EFI, OpenCore Legacy Patcher) no longer stops with "not in the state its Golden Gate record says". The old record is set aside and the move starts over; a partition that really holds macOS 27's startup files is still refused.
- Updating on macOS 27 from the app:
  - On PCs, the counter box (breadcrumbs) at the top of the screen while macOS 27 starts is gone after this update: Install now renews the startup files, which replaces the older platform driver that drew it. A real Mac keeps its own platform driver, so on a Mac it can still show for now.
  - The install steps now show on every Mac. They were hidden when the NVIDIA driver was already running, and when no supported NVIDIA card was found, so the update never appeared.
  - Show me the changes no longer stops with "the DriverKit cache is missing" when the Mac has an older kit. Install fetches this release's kit, checks it, and dry-runs both installers before it changes anything.
- The Intel Xe graphics, Intel Wi-Fi (itlwm), GPU kit, RX 9070 and Ryzen limits switches no longer stop with "package not found".
- Turn on and Turn off in the Game Mode card (Tools) work; before, they did nothing.
- Remove Golden Gate no longer waits without limit when a disk on the Mac is busy or a network share has gone away.
- Send logs now covers the whole machine, so problems can be fixed from the report alone:
  - A findings list at the top that names each known problem it recognises, with the line that shows it.
  - Every PCI device and the driver bound to it, devices that never finished starting, the ACPI tables (the Windows licence tables are left out), kernel extensions macOS refused, services that keep failing, storage, USB, audio, network hardware and displays.
  - Crash, hang and panic reports of the last 14 days, from the system and every account, the newest ones whole.
  - From macOS 26: what macOS 27 recorded about its last start (its kernel log, the errors of every process, its panic reports, and the panic it saves when it stops before its logs run). Until now no report carried any of this, so a macOS 27 that did not start could not be diagnosed.
  - The previous start's kernel log fits the report instead of being cut with a warning.
  - A refused script now says why instead of "The collector returned an invalid record".
- Reports send only what is new: a log goes up again only when it changed since the last report, and then whole, so each report stands on its own; a very long log sends its newest part; older unsent copies are not sent again. Clear old reports deletes the reports saved on this Mac and asks nullmothsystems.com to delete every report this Mac sent.
- More is removed from reports before they leave the Mac: every account name and every part of every full name (a first or last name alone too) on all volumes, macOS 27's included, the Wi-Fi networks the Mac has joined, email addresses, and the Mac's name in file names.
- The macOS 27 interpreter opens a program's read-only data before it fixes its Objective-C protocol references (apps crashed at start with a bus error).

## Liberator Beta 9
- Version 0.9.0, built for its own kit (release tag v3.0.0-beta.9).
- The NVIDIA driver on macOS 27 is brought up to 1401 3.3: the same kernel security fixes (a ceiling on pinned memory, a size cap on driver calls, checks on shared surfaces and on which processes may map the card's memory, no kernel addresses handed to apps, random surface IDs), the HDMI audio fix for a single external display, and the start-up text now stays on screen until the desktop appears.
- The NVIDIA graphics libraries on macOS 27 are 3.3's: the CUDA fixes Local AI needs, the shader fixes for effects that used to fault, and 3.2's shader translator work. Tile shaders and 16 KB sparse textures, which only the macOS 27 driver has, are kept.
- Local AI on macOS 27 (optional): Liberator asks once, on a PC whose NVIDIA card the macOS 27 driver runs. A yes stages Hackintosh-cuda by GeekAudio, bundled with his permission; after macOS 27 starts, run /Library/NullMoth/ai/ai_install.sh as yourself.
- The experimental AMD and Intel graphics drivers (Navi 22/24, RDNA 2 integrated, Vega APU, RDNA 3, RDNA 4, Intel) now load on macOS 27. They were held back by a version limit that stopped them one release short.
- Maxwell and Pascal NVIDIA cards (experimental, off unless you ask for it): Golden Gate downloads NVIDIA's own web driver from NVIDIA, checks it against a pinned SHA-256 the way 1401 does, and sets it up for your macOS 27 with NullMoth's bridge. Not yet run on a card.
- Intel HD 4000, Haswell and Broadwell graphics get Metal and OpenGL on macOS 27: the graphics bundles of 1401's Intel set are carried along with its kernel drivers.
- More drivers can be tried on macOS 27 (held back by default, switched on per driver): the Voodoo input drivers, itlwm, Intel and Broadcom Bluetooth, AppleALC and AMD Ryzen power management.
- The Dock no longer shows blank tiles after an install: app icons draw again.
- Security, closed in Beta 9:
  - A set-id program (sudo, su and the like) run through the macOS 27 interpreter could be made to run a different program, or to write files, with administrator rights. The interpreter now runs only the set-id program itself and drops every setting the caller passed.
  - The background job that sets up apps in your Applications folder ran as administrator inside folders other accounts own. It now acts as each folder's owner.
  - The app's own fixes from 1401 3.3: a clean environment for every administrator script, a locked web view, signed version checks for updates, a USB stick that Windows renumbered is asked for again, Send logs collects plain files only, and the app updates itself only to a newer version.
- Every driver and program in this release builds with no compiler warnings.

## Liberator Beta 8
- Version 0.8.0, built for its own kit (release tag v3.0.0-beta.8).
- The kit carries no file of Apple's. The DriverKit cache is fetched from Apple's own macOS 27 restore image on your Mac and rebuilt there, and PCs use NullMoth's own real-time clock driver (NMXRTC) in place of AppleRTC. A macOS 27 setup that already starts with AppleRTC keeps it.
- PCs no longer sit at a blank screen for about four minutes at start-up while VirtualSMC waits for a clock driver (NMXRTC now presents itself the way VirtualSMC expects).
- Older Broadcom Wi-Fi on macOS 27 (BCM4360, BCM43602 and BCM4350, the cards OpenCore Legacy Patcher drives on macOS 26): Liberator makes renamed copies of your Mac's own macOS 26 Wi-Fi drivers so they load beside macOS 27's own. Their machine code is not changed.
- Intel Macs on macOS 27 get a CPU speed driver of their own (A2XCPUPM): the cores step down when idle and rest in deep C-states. It stands aside on AMD processors, on processors with Hardware P-states, and wherever XCPM or Apple's own CPU driver runs.
- Spotlight finds apps and files on macOS 27. Its permission check answered "allowed", but the answer was misread and every result was dropped.
- Find My's agents no longer crash and restart every few seconds, and their memory settles after start-up.
- Freeform opens and stays open.
- Weather, and other apps that use compressed ASTC textures, draw on graphics cards that have no ASTC support.
- Mac Pro (2013) graphics on macOS 27: glass effects no longer flicker, on the desktop or the lock screen, icon and widget edges draw cleanly, and the desktop is drawn on the GPU everywhere.
- Wi-Fi on Macs: the network list fills in and the saved network joins at start-up, even when the Wi-Fi driver comes up after the system first asks for it.
- About This Mac names your Mac, and the push-notification service starts.
- Generative search is turned off on Intel processors, where Apple's framework refuses to run and kept crashing.
- A macOS 27 start that never reaches the login window now restarts on its own after 5 minutes and keeps the name of the driver it was waiting on, so the next report says what hung. `a2x_hangwd=0` turns this off; `a2x_hangwd=<seconds>` changes the wait.
- PCs without an NVIDIA card are no longer held at a black screen and restarted twice at their first start.
- Start reports: a start where the window server came up is counted as healthy; log files are no longer counted as stops; reports name the display adapters' PCI ids and carry the kernel's messages when the system log has none.
- The audio driver (NMXAudio) and the GPU driver load together: each has its own interrupt class.

## Liberator Beta 7
- Version 0.7.0, built for its own kit (release tag v3.0.0-beta.7).
- Setup from Recovery no longer turns on automatic login: the login window appears as on any Mac. `--autologin` turns it on for those who want it.
- Find My's daemon no longer stops every few seconds on systems that began as an early build: a framework file stock macOS does not have is moved away.
- The login window comes up a few seconds sooner after the startup text on a PC.
- Bluetooth keyboards and mice pair on PCs with a USB Bluetooth adapter: the link stays on the 1M radio mode those adapters finish.
- Drivers that link against the macOS 27 kernel but are not proven there (PS/2 and I2C keyboards and trackpads, Intel Wi-Fi and Bluetooth, Broadcom Bluetooth firmware, NVMeFix, AppleALC, Ryzen power management) can be turned on from the Drivers list. They stay off until you do.
- The Mac app carries the 1401 3.1 Mac app's fixes and cards for macOS 15 and 26: hybrid laptops, Intel VMD, experimental features, GPU boost, Ryzen power, Game Mode, the EFI picker, and automatic login after setup.
- Translated Apple silicon apps (macOS 15 and 26) have their own card in the Mac app. It is hidden on macOS 27, which runs those apps itself.
- macOS 27: a driver that is loaded but shows no NVIDIA Metal device is no longer reported as "not running". Liberator says it is loaded and, for a laptop without a MUX switch, to connect a display to the NVIDIA card's own outputs.
- NVIDIA driver 3.1 for macOS 15 and 26 (was 2.8.1), in the Mac app and on the stick, with NVIDIA's GPU firmware package copied onto the stick so an install with no internet works. Two more cards: RTX PRO 5500 Blackwell and RTX Spark N1X (251 in all).
- AMD Radeon RX 9070 XT, 9070, 9070 GRE and Radeon AI PRO R9700 on macOS 15 and 26: the Mac app can turn on AMDRadeonRDNA4 0.4.0 (thanks RX4Darwin), its kext plus its Metal, OpenGL and Vulkan driver, downloaded from the author and checked. Experimental; one button turns it off again. The EFI builder adds the same release when experimental drivers are on.
- Intel Xe graphics (Tiger, Alder and Raptor Lake): the Mac app now has its card, and moves to WhateverXe 0.8.6 and WhateverXe Graphics v0.4.5 (thanks b00t0x), with 19 more GPU ids and fixes for internal screens that stayed black or lost Metal at startup.
- The EFI builder names the community graphics projects for the GPU it finds (Meteor Lake and Arrow Lake through XeGfx, Radeon 780M through nullarc, and others), with each author's pinned download, and offers IntelMKLFixup on AMD processors as an experimental driver.
- Real Macs on macOS 27: updating from macOS 27 itself no longer stops with "no Intel shared cache" or "found no driver to carry over", and the startup files are renewed on a real Mac as they are on a PC.
- Drivers and folders whose names hold a space (such as a volume named "Mac OS") are carried over whole instead of being split at the space.
- macOS 27 on a read-only system volume: the kit is no longer refused as "not trusted".
- macOS 27 updates over an early beta or hand-built install: system programs that an earlier install had changed are made Apple's own again (each checked against Apple's signature) instead of the old copies being put back, which left Wi-Fi, sharing and Spotlight services crashing.
- macOS 27 on a PC: Wi-Fi joins saved networks again. The automatic join no longer waits for ever on the 802.1X service, which has nobody to answer it there (802.1X networks are not served on a PC).
- macOS 27 on a PC: the display bring-up no longer reports "software compositor" when it runs before the window server has started.
- The kit build refuses a kit whose checksums no longer match its files, or whose signed bundles no longer verify.
- macOS 27 on a PC set up by an earlier beta: the update now brings its kernel collections up to this kit's, so the newer NVIDIA and Wi-Fi drivers actually load. Before, the older collections were kept and the old drivers kept loading.
- macOS 27: kernel collections that differ between the Preboot volume and the system volume are made equal. With a mixed pair the Mac started with no display driver and no Wi-Fi.

## Liberator Beta 6
- Version 0.6.0, built for its own kit (release tag v3.0.0-beta.6).
- Wi-Fi on macOS 27 for Realtek RTL8922AE (Wi-Fi 7) cards, in the normal Wi-Fi menu. Downloads measured 22 to 25 MB/s on 5 GHz and about 5 MB/s on 2.4 GHz. Frames from other devices that pretend to be part of an aggregate, and block-ack requests that do not come from your own access point, are now refused. The driver's test switches moved out of a folder every user could write to.
- Wi-Fi keeps the radio running between scans and joins, so a join starts at once instead of after the card powers up, and the Mac tells the access point when it leaves a network. 5 GHz joins land far more often.
- Laptops whose built-in screen is wired to the AMD or Intel graphics: when the NVIDIA card reports no display, macOS 27 starts on the built-in screen right away instead of a black screen and automatic restarts. The NVIDIA card stays available without a display.
- The menu bar stays: a small guard notices when nothing owns the menu bar after login and brings Finder forward, without restarting it.
- Privacy prompts name the program that asked, not Liberator's launcher.
- sharingd, Finder, Dock, Control Center and the widget service start once and stay up.
- The Intel engine only lets a program take over the file it was started with. A program started by hand cannot borrow another program's identity.
- Intel Macs with built-in graphics: Liberator takes the graphics drivers macOS 27 lacks from the Mac's own Apple Kernel Debug Kit (Apple-signed, checked before use) instead of refusing.
- Intel Macs: the driver step no longer stops with "could not copy Dont", "kmutil wrote no collection" or "linked, but ... is not in the collection". A driver that cannot link on macOS 27, and any driver that needs it, is left out and named; the step stops only when no graphics driver remains.
- Intel Macs: an update keeps the Mac's own platform driver and boot arguments in its startup files.
- macOS 15: staging no longer stops with "a kit entry has a field 1401 will not write".
- Intel 7, 8 and 9-series and X99 boards: USB ports are routed to the xHCI controller on macOS 27, so USB keyboards and mice work.
- A PC whose NVIDIA card has not shown a picture within 90 seconds of start-up now writes the driver's state to its log and restarts once by itself, never while someone is logged in and never more than twice in a row.
- The Mac's own serial number is used again; an invented one stopped Apple sign-in in Beta 5.
- macOS 27 now reports an Apple silicon Mac: System Information and About This Mac show the chip (for example "Apple M2 Ultra") and the Mac's model name, the graphics show under the chip's name, and Apple silicon programs see an arm64 processor. Intel programs still see x86_64.
- An update keeps what you added to the macOS 27 startup files yourself: extra kexts you enabled and a model you set by hand are carried into the new startup files instead of being dropped.

## Liberator Beta 5
- Version 0.5.0, built for its own kit (release tag v3.0.0-beta.5).
- Stock macOS 27: Apple's own programs are put back in place and run untouched (about 445 of them). Earlier betas replaced each one with a modified copy. Three programs still keep a modified copy because they need their own entitlements: the menu bar's app-lifecycle service, a diagnostics agent and NotificationCenter.
- The kernel switches on the redirect of Apple silicon programs by itself at start-up, before any service runs.
- Per-user settings and preferences work in stock mode: the per-user background services start.
- The `log` command runs; it refused before with "Cannot run while sandboxed".
- Spotlight no longer crash-loops: its server was being ended by the system about every 100 seconds for holding too many ports, and its workers were crashing; both are fixed. Program launches on an idle desktop dropped from about 230 to about 7 per 19 seconds.
- Widgets and NotificationCenter no longer restart in a loop in stock mode.
- NVIDIA PCs: the verbose start-up text now runs all the way to the login window, and the on-screen start-up counter is gone.
- Older Intel processors, before Haswell (such as 2012 and 2013 machines): a wrong-result bug in the engine is fixed. A certification run of 9,953,528 tests finished with 0 mismatches on an Ivy Bridge processor.
- Apple lists macOS 27 updates: the PC reports a Mac Studio board, and laptops a MacBook board, so Software Update offers macOS 27.2.1. Installing an Apple update is not supported yet and a newer build would start without the kit's system files, so do not press Update Now; Liberator still holds automatic downloads off.
- Built-in graphics are unchanged from Beta 4.
- Updating on macOS 27: open Liberator on macOS 27 and choose Install. It gets this release's kit, puts Apple's own programs back in place, updates the system package, the driver and the kernel collections, renews the startup files, and asks for a restart. Golden Gate is not run again.
- Nothing an update replaces is deleted: the files that were in place are kept in /Library/NullMoth/backups (and the previous startup files in EFI/NullMoth-backups on the startup partition), and Liberator lists those folders when the update ends.
- Not yet: Wi-Fi on macOS 27, Spotlight search results (the index fills far too slowly), installing Apple's macOS 27 updates, and the Weather widget's data.

## Liberator Beta 4
- Version 0.4.0, built for its own kit (release tag v3.0.0-beta.4).
- Apple's arm64-only programs run on a new, faster engine across all of macOS 27, every app and background service.
- The menu bar no longer restarts over and over (Control Center stopped crashing at start).
- Command-line tools that load the C++ library late, such as `strings`, `nm` and `clang`, run.
- Every Apple silicon program starts about 10 ms sooner: the interpreter finds what it patches in Apple's LaunchServices in one pass and reads only the part of a program it signs (a small program went from about 19 ms to about 8 ms to start).
- Apps start faster: the graphics driver now loads in about 4 ms instead of about 170 ms.
- Core Image work is faster: a large filtered image went from about 227 ms to about 159 ms, with identical pixels.
- Apps may use all of the graphics card's memory, not just part of it.
- The graphics driver writes far fewer log lines.
- Widgets: the Sandbox policy for Intel no longer runs out of room when a system service opens many data vaults, which left widgets blank.
- Spotlight: one of the two causes of its endless indexing errors is fixed.
- PCs: devices under the platform driver carry their ACPI path, as on a real Mac, so drivers that look a device up by it find it.
- Golden Gate accepts the OpenCore build already on the PC. A driver folder with no code that names a held driver is held too.
- OpenCore.efi in the kit fixes starting on processors with performance and efficiency cores, and on graphics cards with no firmware console.
- Built-in graphics (iGPU): a PC whose Tahoe runs its Intel or AMD built-in graphics on Apple's driver now gets those drivers carried to macOS 27, as real Macs did in Beta 3. WhateverGreen, WhateverXe and NootedRed keep loading on macOS 27 for it. Only graphics drivers are carried on a PC. Every other built-in graphics chip takes the test package. Untried on real hardware so far. Which chips each route covers, and links to the community drivers for Tahoe, are in docs/IGPU-GOLDEN-GATE.md.
- Updates: the app looks for its own updates in the Liberator releases (it looked at the NVIDIA driver's), and offers beta releases to everyone while every release is a beta.
- Apple's own macOS 27 updates are not downloaded or installed by themselves, since a newer build would start without the kit's system files. Security data updates stay on (docs/UPDATES.md).
- The Golden Gate button no longer asks for an NVIDIA card: a PC on AMD or Intel graphics, or a real Mac, can start it.
- The interpreter's stop reports folder can be written by any program but read only by root.
- Updating on macOS 27: open Liberator on macOS 27 and choose Install. It gets this release's kit, updates the system package, the driver and the kernel collections made by the previous kit, renews the startup files, and asks for a restart. Golden Gate is not run again.
- Nothing an update replaces is deleted: the files that were in place are kept in /Library/NullMoth/backups (and the previous startup files in EFI/NullMoth-backups on the startup partition), and Liberator lists those folders when the update ends.
- An update never replaces an NVIDIA kernel collection that matches this Mac's boot collection with one that does not, so a Mac whose collections were made on it keeps its graphics driver.
- Not yet: Wi-Fi on macOS 27, and the second Spotlight cause.

## Liberator Beta 3
- Version 0.3.0, built for its own kit (release tag v3.0.0-beta.3).
- macOS 27 now runs the 3.0 NVIDIA driver, the same driver generation as the 3.0 release for macOS 15 and 26, built for macOS 27.
- Fixed a hard freeze as the desktop started: the driver described the whole card memory window to macOS instead of the part the screen uses.
- Fixed the driver failing to start again after a first failed attempt in the same start.
- Setup accepts the partition OpenCore started from when it holds more than one OpenCore folder; fetching Apple's signing keys is retried.
- A PC prepared from the Mac app has its disk and network controllers marked built in (Beta 2 did this only for PCs built from Windows).
- Optional start reports: with your agreement, macOS 27 tells NullMoth once how its first start went, and reports a start that did not reach the desktop.
- The kit carries a test package for PCs with only AMD or Intel built-in graphics. It is untried on real hardware.
- AMD processors: the kit's macOS 27 time patches are applied even when the PC's config lacks the one they stand in for (Beta 2 kits carried none, so AMD PCs stopped before macOS 27 started).
- Photos, Music and TV open and stay open on macOS 27; seven more Apple programs that return small structures run correctly through the interpreter.
- A new account's home folder is made from Apple's own template, so Photos no longer asks for a library at every start.
- Spotlight's two indexing services both load their content readers.
- Icons and other layered drawings that read what they draw over now draw correctly (Safari's compass, Maps); icons saved before the fix are cleared when the driver is updated.
- Widgets set up through Shortcuts (Weather, Photos and others) show their content: the macOS 27 Sandbox policy for Intel now closes a program's own data vault once it has sandboxed itself, which Shortcuts checks before it starts.
- Real Macs: every Intel Mac from 2013 on that runs macOS Tahoe. Liberator carries every driver the Mac's own Tahoe uses that macOS 27 lacks (graphics, Wi-Fi, Bluetooth, audio, USB, Thunderbolt) over to macOS 27 and links it there, naming any that cannot link. Brought up on a Mac Pro (Late 2013): FirePro graphics, internal speakers, USB 3, Thunderbolt and a wired address at start. One platform driver serves PCs and Macs; Liberator reads the machine and sets it up for it.
- The source of everything Liberator installs on macOS 27 is in this repository: the interpreter, the translator, the Sandbox policy, the kit's installers and the real-Mac drivers (SOURCE.md).

## Liberator Beta 2
- Version 0.2.0, built for its own kit (release tag v3.0.0-beta.2).
- Preparing again renews the macOS 27 startup files made by an older kit, from macOS 26 or from macOS 27; finished steps are not repeated.
- A PC's disk and wired network controller read as built in under macOS 27; debugging start-up settings are no longer sent to users.
- Send a report includes the macOS 27 logs again (a duplicated file made Beta 1 reports fail).
- Room asked for drops from about 102 GB to about 92 GB. A Drivers step lists the extra macOS 27 drivers and keeps your choices.
- Beta 1 cannot update itself to Beta 2; download the app once by hand.

## Liberator Beta 1
- First release. One button, Prepare for Golden Gate, moves an OpenCore PC with an NVIDIA card from macOS 15 or 26 to macOS 27.2: it downloads macOS 27 from Apple, builds the Intel startup files, puts macOS 27 on its own volumes beside the current macOS, installs the NullMoth driver for macOS 27 and the layer that runs Apple's arm64-only programs on Intel, and makes macOS 27 the startup default.
- Your current macOS is kept. Cancel Golden Gate puts its startup files back; Remove macOS 27 also erases the new volumes.
- Tested on one desktop PC (Intel processor, RTX 50-series card). No Wi-Fi or Bluetooth on macOS 27 yet.

Entries below are from 1401, which Liberator started from.

Each release also bundles the NVIDIA driver and Mac app of the same version; see the
[driver changelog](https://github.com/nullmoth/nvidia-macos-driver/blob/main/CHANGELOG.md).

## 2.8.1
- Updates no longer fail when GitHub's downloads are down. If a GitHub download fails, the Mac app (driver updates and its own updates) and 1401 for Windows (the driver package on the stick) fetch the same file from nullmothsystems.com instead. Every file from either place is checked against the release's SHA-256 list and the NullMoth release signature, so a file that differs by one byte is refused. If GitHub's release list itself does not answer, the Mac app reads the release from the site the same way.

## 2.8
- 1401 for Windows and the Mac app now bundle NullMoth 2.8: NVIDIA 620, DLSS 4 / 4.5 behind MetalFX (Super Resolution, Frame Generation and Ray Reconstruction), Metal 4, and fixes for crashes and freezes in games with ray tracing and frame generation. See the driver changelog for every change.
- Mac app: the desktop report now says whether the audio driver started at this boot and, if it stood down, why, so a report from a Mac with no sound names the reason.
- Mac app and driver run on macOS 15 and macOS 26.

## 2.7.2
- Homebrew on Intel Macs: Homebrew's own installer now refuses Intel Macs. The ARM apps card has a Set up Homebrew button that installs ARM Homebrew in /opt/homebrew, with its packages translated for this Mac, beside Intel Homebrew in /usr/local. `brew` uses the one you pick as primary, and `abrew` and `ibrew` always reach ARM and Intel.
- ARM apps: installing a Homebrew formula translates the commands it puts in bin/ right away; its helper programs are translated the first time something runs them. Parts shared between programs, such as a bundled library, are translated once and reused, so a second program that bundles the same library translates in about a minute instead of more than twelve.
- ARM apps: instructions for CPU features Apple silicon does not have (SM3, SM4, SVE, the random number register) now behave as on Apple silicon instead of stopping the translation. Programs that bundle OpenSSL, such as git's HTTPS helper, translate and work.
- ARM apps: memory that is writable and executable at once is refused, as on Apple silicon, unless it was requested for just-in-time code.
- ARM apps and the driver are built for macOS 15 and macOS 26, and do not run on a later macOS.
- ARM apps: a command that was interrupted while translating is translated again the next time it runs.
- ARM apps: translation fixes for programs with hand-written assembly and interpreters: indirect jumps and calls between them carry the full register state, and a program resumes correctly after an error is thrown. Dot-product instructions that use one element of a register, and pointer-authentication hints, now translate correctly. Apps whose frameworks have spaces in their names, or that keep exception tables in the older DWARF form, translate.
- ARM apps: the shared system page reads the same values a real Apple silicon Mac reports.
- ARM apps: a translated copy of a hardened app stays hardened, and a translated program ignores image and fixup lists from the environment.
- Security: the Mac app's root scripts run from a private copy that root checks against hashes built into the app, so another program cannot swap one while the password prompt is up.
- Security: updates are checked against a signature that names the product and version, and the app refuses a driver or ARM package older than the installed one.
- Windows builds: updated OpCore Simplify (Intel, Wi-Fi, and kext updates). 1401 keeps choosing the NVIDIA settings itself, and stays on itlwm for Intel Wi-Fi.
- Bundles the NVIDIA driver and Mac app 2.7.2.

## 2.7.1
- ARM apps: turning ARM apps on keeps /Library/NullMoth readable and repairs it on Macs where 2.7 left it readable by root only, so translated apps start without `sudo chmod 711 /Library/NullMoth`.
- A Mac parked by -nvoff (for example halfway through a driver update) now shows why in the Mac app, with a button to turn the driver back on.
- Real Mac Pro (2019) support (experimental): a Mac Pro started by Apple's own firmware installs the driver without OpenCore. Its settings go in the Mac's NVRAM, and System Integrity Protection must be turned off first (Recovery > Terminal > csrutil disable). Removal takes out only what the install added.
- Real Macs set up with OpenCore Legacy Patcher (such as a Mac Pro 5,1) keep the model OCLP gave them when preparing for macOS 26 Tahoe.

## 2.7
- ARM apps (opt-in, experimental): the Mac app has an ARM apps card that installs NullMoth's translator for apps built only for Apple silicon, checks the Mac, and translates, opens, and removes apps. The package is checked against its SHA-256 and the NullMoth release signature before anything is installed.
- 1401 for Windows: tick Also set up ARM apps (opt-in) on a fresh install, and the Mac app offers a one-click finish on first start.
- Writing the stick: 1401 checks that Apple will serve the download before erasing your USB stick. If Apple refuses, the stick is not touched.
- Apple's 406, 405, 408, 425, and 429 answers are retried like server errors, try another route, and the message says Apple refused, not that your network failed.
- A resume that can never succeed (416) stops at once and says why.
- A failed readback names the stick and tells the two causes apart: a failing write (try another port) or a stick that reports a size it does not have (use another stick).
- The read-only message explains the lock switch, and what it means when the stick has none.
- Bundles the NVIDIA driver and Mac app 2.7.

## 2.6.6
- Recovery downloads: when Apple's server refuses the file list (403), 1401 asks again with a fresh token. A web page served in place of the file list, and a connection that answers with no data, are now named in the stop message instead of a bare error.
- Writing the stick: when Z: to G: are all taken, 1401 also tries F:, E: and D:, and lists the letters in use if none is free. A stick Windows reports offline now says why and how to bring it online, and a stick that drops off USB after the image is written says so in one line.
- Building: when OpenCore's check finds a driver missing, the stop lists what is in EFI/OC/Drivers.
- Intel PCs that stop at "EB.MM.AKM" with only a few kernel slides free get the BIOS checklist (Above 4G Decoding, CSM off, a smaller iGPU memory).
- Mac app: the stops for "runtime payload requires macOS" and "OpenCore's startup partition could not be confirmed" now name the macOS version and the partition the Mac started from.
- Security: 1401 for Windows installs its own update, and puts a driver or Mac app on the stick, only with a valid NullMoth signature; anything unsigned or changed is refused.
- Security (Mac app): administrator steps no longer write through files another program could swap in your user folder, and driver updates need a valid NullMoth signature.
- Bundles NVIDIA driver 2.6.6.

## 2.6.5
- Rebuilding a stick from its boot logs now reaches the kernel's boot arguments. Once one start had stored boot-args in the PC's NVRAM, OpenCore refused every later build's ("ignored, exists"), so added options such as npci=0x2000 never applied until NVRAM was reset by hand (#124, #126). When the logs show no installed macOS on an internal disk, the stick now replaces the stored boot-args; a PC that runs macOS keeps its own and is told to reset NVRAM once.
- If the screen stops inside the touchpad driver's start ("VoodooGPIO... Loading GPIO Data for AMD"), the rebuilt stick leaves the VoodooI2C touchpad stack off; the keyboard keeps working and a USB mouse drives the installer (#124).
- Two kext pairs that do the same job are never both on: USBInjectAll with USBToolBox, and IntelMausi with IntelSnowMausi. Every config in the field reports with the startup crash "element modified after free" had one of these pairs on. 1401 leaves USBInjectAll and IntelSnowMausi off when it builds, and the Mac app's EFI check flags either pair in an existing config and fixes it.
- Mac app: setup no longer picks a Windows (NTFS) partition as the OpenCore partition. An EFI folder copied onto one was chosen, and its config backup failed because macOS cannot write NTFS (nvidia-macos-driver #453).
- Mac app: a driver update can use the driver package from the 1401 download you already have, instead of downloading it again. The file must match the release's SHA-256 exactly (PR #125, thanks developforapple / wangbo).
- Bundles NVIDIA driver 2.6.5.

## 2.6.4
- Writing the stick no longer stops with "this is the disk the computer booted from" on PCs whose Windows storage service lists no disks. On that route, 1401 counted the stick's own boot partition as the PC's, and 28 of 29 such writes stopped there. It now refuses the disk holding the partition Windows actually started from.
- When Apple's recovery server answers "400 Bad Request", 1401 asks again over HTTPS. If it still fails, it says what to change (antivirus web scanning, a hotspot or a VPN) instead of showing only the error.
- Mac app: if a Mac's saved kernel panic shows IntelBTPatcher crashing Bluetooth at startup ("IOGMD: not wired"), the next driver update turns that kext off. Bluetooth keeps working through IntelBluetoothFirmware. Seven Tahoe laptops had this panic, one restarting ten times in twenty minutes.
- Mac app: a **HiDPI (Retina) modes** switch. It turns on the driver's larger desktop (boot-arg nvfbhidpi=1) that "looks like" sizes above half the screen need, for example 1920 x 1080 on a 2560 x 1440 screen, including sizes added with BetterDisplay.
- Laptops with AMD Ryzen AI 300 (Strix Point) processors are offered the USB input-lag fix XhciNudge when experimental drivers are on (#121).
- Mac app: the AMD / Intel test driver leaves alone any GPU that Apple's own drivers run.
- Bundles NVIDIA driver 2.6.4.

## 2.6.3
- Mac app: Intel Xe graphics for Tiger Lake, Alder Lake and Raptor Lake on macOS 15.8 or 26.7 and later, through b00t0x's WhateverXe (thanks b00t0x). It shows only on the Intel GPUs WhateverXe supports, downloads its parts from the author's GitHub with every file checked, and **Turn it off** puts the config back as it was.
- Mac app: **Allow an app...** under Microphone and camera lets an app such as Discord use the microphone, camera and screen recording. With the driver installed macOS never asks, so those apps got silence. The method follows tccplus by Jeremy Legendre.
- Mac app: when the driver is parked by "Start once without NVIDIA driver" or -nvoff, a **Turn the driver on** button removes only that switch.
- Mac app: the AMD / Intel test driver checks SIP before it downloads anything, and skips a firmware mirror that refuses the download.
- Mac app: Macs using itlwm for Wi-Fi are told to install HeliPort, the app itlwm joins networks through.
- The boot picker's "Start once without NVIDIA driver" also starts that one time without WhateverXe.
- MediaTek RZ616 Bluetooth works: its USB ID gets the firmware entry of its family (#336).
- Bundles NVIDIA driver 2.6.3.

## 2.6.2
- When the stick does not start macOS, 1401 for Windows now says what to change, in numbered steps, before it offers to send the logs. It reads the stick's logs, the line you type for where the screen stopped, and this PC's scan, and covers: no room in memory to start (EB.MM.AKM), Secure Boot blocking OpenCore's drivers, a stick missing HfsPlus.efi, the Windows entry chosen instead of 1401, a freeze at EXITBS:START (with the settings for your CPU: VT-d on Intel, IOMMU on AMD), a stop at PCI configuration, a black screen with only a cursor after the install, a kernel panic, the prohibited sign, no macOS entry in the menu, an installer that shows no disk (AHCI, VMD) and "waiting for root device".
- EFI builds work on Windows accounts whose names are not in English: OpenCore's validator could not read the config from such a folder, and every build there stopped with "ocvalidate issues=0" (115 builds).
- On Chinese Windows, the install guide and the other pages 1401's engine writes are in Chinese too; they were in English.
- Mac app: the window moves by its title bar again (it could not be dragged in 2.6.1).
- Mac app: each issue in **Check my EFI** shows what this Mac has now and the exact value to set, for example which boot-args to add. It checks the EFI your Mac starts from, not the rules meant only for the USB stick.
- Mac app: the installed driver version is read from the driver itself when its record is missing, so it no longer offers an update you already have.
- Mac app: the copy of your config saved before a change is named `config.plist.before-1401-<date>`, so the original is easy to find.
- Bundles NVIDIA driver 2.6.2, the same driver as 2.6.0.

## 2.6.1
- A new look for 1401 on Mac and Windows: the NullMoth colours as glass panels over the site's drifting starfield, a sidebar for each part of the app, and a light/dark switch in the title bar that remembers your choice.
- Mac app: the sidebar holds This Mac, Issues (Check my EFI, with a count of what to change), Tools, USB ports and Send a report. **Mount EFI** in Tools finds the EFI partition this Mac started from, mounts it and opens it in Finder, with one password prompt.
- Bundles NVIDIA driver 2.6.1, the same driver as 2.6.0.

## 2.6.0
- Bundles NVIDIA driver 2.6.0: updating the driver takes one restart. macOS's "system extensions updated" notice no longer needs approving and a second restart.
- 12th-gen and newer Intel, Core Ultra included: the BIOS checklist tells you to turn VT-d off. It used to leave VT-d out for exactly these PCs, and turning it off is what got them past EXITBS:START (#10, #11, #53, #58). When the BIOS hides it, the checklist says where to look: the Advanced or overclocking pages, X2APIC off first on some laptops (HONOR), and Kernel DMA Protection.
- DevirtualiseMmio on 12th-gen and newer Intel follows the PC: off on laptops (1401 #6), on for Core Ultra 200 desktops, as on a Core Ultra 5 225F that runs macOS 26, and as built on other desktops. Measured over 448 of these machines in the stick reports, forcing it off everywhere did not help desktops.
- One rule file for the EFI settings 1401 builds and the Mac app checks (p1401/efi_rules.json): what each setting is, which machines need it, why, and the steps to change it by hand. Tests hold the builder and both checkers to the same answers, including over 3,465 uploaded stick configs.
- Writing the stick on Windows builds without Windows PowerShell in System32: 1401 uses a PowerShell on PATH or PowerShell 7 instead of stopping (five runs on one PC). The PC scan does the same.
- Mac app: **Check my EFI** reads the OpenCore setup your Mac starts from, without changing it, and lists anything that should change, each with the steps to change it.

## 2.5.5
- Bundles NVIDIA driver 2.5.5: Discord videos play again, Screen Sharing shows the screen, remote-desktop apps get keyframes from the hardware encoder, and Brave and Edge use the GPU.
- Fixes 2.5.4's "EFI failed validation: ocvalidate issues=1" with "Include experimental drivers": the KernReserveLow driver's description had a "~", which OpenCore refuses in a comment (#101, thanks myvoow). Every comment in the built config is now kept to the characters OpenCore accepts.
- Writing the stick on PCs where Windows' storage service lists no disks (a missing or broken Storage Management Provider): 1401 lists the disks through classic WMI, checks the stick there and erases it with diskpart, instead of stopping with DISK-LIST-EMPTY.
- Sticks that refuse the raw erase with an I/O device error (Windows error 1117) are erased with diskpart instead of stopping, as sticks refusing it with access denied already were.
- A real Windows PC is no longer taken for Wine because some other program left a Software\\Wine registry key (#99).
- Rebuilding from a failed boot: when the stick's log shows the firmware has no memory attributes table ("MAT support is 0"), the build uses the booter settings for such firmware.
- Mac app: a config backup that fails on a read-only partition whose name has a space now says why and what to do; cancelling a Tahoe preparation that was never started no longer stops with "this driver has no kexts for macOS 15"; a Mac whose driver is loaded but shows no NVIDIA Metal device is told so, with what that means on a laptop without a MUX, instead of "installed but not running" (#98, thanks CGR-MIX).

## 2.5.4
- Bundles NVIDIA driver 2.5.4: desktops whose only GPU is the NVIDIA card start instead of looping on a black screen when the card's display does not come up, Discord and sandboxed apps' video use the GPU, and clearer installer stops.
- Fixes 2.5.3's "EFI failed validation: ocvalidate issues=1": community UEFI drivers were added without the HideVerbose key OpenCore checks, so builds that included one stopped (PR #92, thanks CreateRan).
- The window fits high-DPI screens and small work areas: text wraps, the page scrolls, and nothing is cut off (PR #72, thanks rootwhois). The macOS version picker and the experimental-drivers box show only on the build page.
- The BIOS guide no longer says "Resizable BAR: Disabled - turn it On" for NVIDIA cards: the Windows scan cannot see that setting on NVIDIA, so it is no longer guessed.
- Security: certifi 2026.10.23, which drops the last two emSign root certificates (2.5.3's 2026.10.19 still carried emSign Root CA - C1 and ECC Root CA - C3).
- Writing the stick: a PC missing Windows PowerShell gets a stop that says so and how to restore it; an empty disk list records which other Windows route still sees the disks.
- Mac app: the USB map no longer redraws every second (an open plug-type list closed and plug choices reset); the first-login report names the audio controller, its layout-id and codecs; a kernel log cut off by a moved clock (dual boot) is collected again; the uninstaller removes the driver's licence texts.

## 2.5.3
- Bundles NVIDIA driver 2.5.3: `nvregdwords=` options no longer stop the startup.
- Community drivers for hardware the builder had none for, added only when the scan finds a device each one matches and
  only for the macOS its author built it for. Behind "Include experimental drivers": Realtek Wi-Fi 6/6E/7 (AirportRTW),
  MediaTek MT7921/MT7922/RZ616 with the native Wi-Fi menu on macOS 26 (AirportMtkWlan), Qualcomm WCN7850 Wi-Fi
  (AirportWCN7850), the AMD laptop USB input-lag and USB-storage fixes (XhciNudge, KernReserveLow), Lenovo's
  cloud-recovery panic fix (LegionCbmrFix) and Arrow Lake clocks and power (LegionCpuPower). Without the opt-in, for the
  hardware they match: Qualcomm WCN7850 Bluetooth (BluetoothWCN7850), the Arrow Lake touchpad controller
  (LegionI2CArrowLake) and the ITE 8258 laptop keyboard (LegionITEKbdFix). NOTICE.md credits every author.
- Every download has a recorded licence (p1401/licenses.json). The download mirror keeps copies only of what each
  licence lets NullMoth redistribute, with the source beside every GPL binary; the rest comes from its author.
- Security: the Windows package runs Python 3.13.17 (3.12 gets no more Windows security builds) with certifi
  2026.10.19, which drops the emSign certificate authorities whose keys were compromised.
- Writing the stick: when Windows returns no disks at all, 1401 says so and records why, instead of reporting a
  renumbered stick.
- The Mac app's first-login report (opt-in, sent once) says which parts of the machine came up: audio, Wi-Fi,
  Bluetooth, network, keyboard and touchpad, battery, and the drivers that loaded. No network names, addresses or
  paired devices are included.
- Mac setup: a stick's config.plist that macOS will not let 1401 read is reported as that, with where to allow it, not
  as an invalid plist.

## 2.5.2
- Bundles NVIDIA driver 2.5.2: HDMI and DisplayPort audio, a startup hold that waits for slow laptop GPU bring-up, opt-in primary-GPU selection for several NVIDIA cards, opt-in deferred flip checks for high-refresh displays, and a quieter system log.
- The Mac app's uninstaller also removes the opt-in primary-GPU selector.

## 2.5.1
- Bundles NVIDIA driver 2.5.1: Apple TV video, sRGB shader writes (Blender), scaled and HiDPI desktop modes, faster window updates and GPU temperature.

## 2.5.0
- Bundles NVIDIA driver 2.5.0, built on NVIDIA's 615.78.08 driver: NVIDIA's fixes since 610, new cards, 12-bit HDMI deep colour and NVIDIA's driver options.
- The NVIDIA T-series workstation cards (T400, T500, T550, T600, T1000, T1200) and the second RTX 5070 device ID are recognised as supported.

## 2.4.4
- Bundles NVIDIA driver 2.4.4: hardware video encode on every GTX 16 card, HEVC past the second frame on GTX 16 and RTX 20,
  and no more app freezes after a missing GPU completion mark (#322).
- The first-login report sends the driver logs when the kernel is still running an older driver than the one installed.
- The first-login report no longer says the driver did not come up on laptops whose NVIDIA card drives no screen: it
  waits for the driver's own check, which gives those cards their Metal device a minute after start-up.
- Mac setup no longer turns off the NVIDIA hardware video encoder on GTX 16, RTX 20 and RTX 30 cards. A rule from before
  those cards had encoders kept them on Apple's software encoder; updating clears it.
- Writing the stick no longer stops on every try with "The scan changed after the EFI was built": 1401 builds the startup
  files again for the current check of the PC, then asks for the stick again.

## 2.4.3
- Bundles NVIDIA driver 2.4.3, which fixes a desktop freeze followed by a kernel panic shortly after logging in.

## 2.4.2
- Bundles NVIDIA driver 2.4.2, which fixes the black screen and the startup that stops on the verbose text after
  updating to the 2.4 or 2.4.1 driver.

## 2.4.1
- Bundles NVIDIA driver 2.4.1, which fixes the black screen after updating to the 2.4 driver, along with everything
  2.4 brought: hardware H.264 and HEVC encode on RTX 20 and RTX 30 cards, macOS 26 icons and glass panels, the stale
  shader cache cleared after an update, and the power source reported to the GPU on laptops

## 2.4
- Bundles NVIDIA driver 2.4: hardware H.264 and HEVC encode on RTX 20 and RTX 30 cards (it was RTX 50 only), picked
  automatically for each card; hardening against malformed input from apps; macOS 26 icons and glass panels draw again;
  a stale shader cache no longer leaves the login screen black after an update; the driver tells the GPU whether a
  laptop is on battery or mains power
- Mac: installs from a root-owned copy of the package and keeps the previous driver as an automatic fallback

## 2.3.6
- Bundles NVIDIA driver 2.3.6: smoother window dragging and cursor movement, OpenGL apps pace to the display's refresh
  rate, faster OpenGL (Minecraft), Chrome uses the GPU, Dock badges and text masks draw correctly, and Metal reports the
  card's whole video memory

## 2.3.5
- Bundles NVIDIA driver 2.3.5: the login screen no longer stays black for a minute after the display comes up

## 2.3.4
- Bundles NVIDIA driver 2.3.4 (pre-release to the early-updates program first; see its changelog)
- Mac: the first-login report names the kernel driver version the Mac is actually running next to the one installed
  on disk, and says STALE when they differ. A Mac that kept running an older kernel driver after an update used to
  report the new version
- Mac: hybrid laptops with WhateverGreen next to the driver get the boot argument it needs (gfxrst=4), so the boot
  screen is not copied from memory the other card has released

## 2.3.3
- Bundles NVIDIA driver 2.3.3: the 2.3.1 driver on both macOS 15 and 26, installable on Sequoia; the 2.3.2 display
  changes that made some Macs worse are withdrawn until they pass a staged test (see its changelog)
- Mac: the app can update itself again ("signature could not be downloaded" was a deadlock in the app, not the server)
- Mac: the first-login report carries the installed component hashes and each display's refresh rate, and attaches the
  driver logs when the driver did not come up
- Send logs: every query has its own time limit, so a slow Mac no longer loses the log it was sending

## 2.3.2
- Checking a PC no longer fails when Python is installed on it: 1401's own Python ignores the PC's Python packages
  ("certifi has no attribute where", "win32com ... __gen_path__")
- Under Wine, 1401 stops at once and says it needs real Windows, instead of failing three times to read the hardware
- A PC that can only run up to macOS Sequoia stops with that answer when Tahoe was picked, instead of looping on the
  macOS version question
- If something on the PC rewrites OpenCore's boot files after the build (security software), 1401 writes them back
  from the verified release and says what changed them
- After a BIOS change (for example turning VMD off), 1401 checks the PC again instead of using the old scan
- A DSDT the ACPI compiler cannot read now travels in the build log, so it can be repaired
- Mac: Send logs no longer times out on a broken GPU stack (every query has its own time limit); it also includes
  how much video memory the driver uses
- Bundles NVIDIA driver 2.3.2: installing and updating on macOS Sequoia works again, and screenshots and the lock
  screen show windows again (see its changelog)

## 2.3.1
- Writing the installer stick: on PCs where Windows' storage service lists no disks at all (the write stopped with
  1401-DISK-RENUMBERED, or the stick list said "Invalid class"), 1401 repairs the service itself and lists the disks
  again. It also uses 64-bit PowerShell and logs PowerShell's own error
- Bundles NVIDIA driver 2.3.1: a driver update that cannot bring the display up falls back to the previous driver
  automatically (see its changelog)

## 2.3.0
- Mac: after a successful install, 1401 can confirm once that the Mac reached its desktop (you choose; the default
  is not to send). It sends one small summary at the first login, then removes itself, so a working install can be
  told apart from one that failed silently
- Writing the installer stick: when Get-Disk lists no disks at all, 1401 reads them through Windows' storage WMI
  instead of stopping
- When Windows' storage management is missing or damaged, the USB stick list names the repair instead of only
  "Invalid class"
- Mac: the AMD and Intel GPU test program. Join from the AMD/Intel panel to get the newest signed test build; after
  each restart 1401 sends what the AMD/Intel driver did. Leave from the same panel
- Bundles NVIDIA driver 2.3.0 (see its changelog)

## 2.2.0
- Writing the installer stick: when Windows gives the stick a new disk number after it was picked, 1401 finds the
  same stick again and keeps going (it used to stop with 1401-DISK-RENUMBERED); a different disk that took the old
  number is never written
- The Mac app is part of 1401 now. It installs the NVIDIA driver with that package's own installer, and the AMD/Intel
  test driver comes from its own package
- Bundles NVIDIA driver 2.2.0 (the NVIDIA driver only: no boot logo, no background jobs; see its changelog)

## 2.1.0
- When Windows refuses to start PowerShell, 1401 retries once and the log says why it was refused
- Bundles driver and Mac app 2.1.0 (per-generation GPU support, Blender Eevee lighting, desktop no longer waits
  on every frame, Map my GPU)

## 2.0.4
- When the stick's disk number is gone at write time, the log now lists the USB disks Windows shows, so the cause
  can be found
- Bundles driver and Mac app 2.0.4 (Prepare this Mac for Tahoe is back; the AMD / Intel test driver turns on for an
  Intel or AMD GPU switched off in OpenCore)

## 2.0.3
- When Windows gives the stick a new disk number after you pick it, 1401 says so and reloads the list, instead of
  stopping with "the USB stick stopped accepting writes" on every retry
- A volume on the stick that Windows removes while the erase starts no longer stops the write
- When Apple's download server keeps cutting the connection, the stop says what to change on your network
- Intel PCs (12th gen and newer) that stop at EB.MM.AKM because no kernel slide fit: rebuilding with the stick plugged
  in reads its startup log and turns on DevirtualiseMmio for the next start
- Bundle driver 2.0.3: the driver saves and restores the GPU across system sleep, diagnostic sysctls are gone from
  normal builds, and the Mac app explains a hidden NVIDIA card, lets AMD/Intel-only Macs try the test GPU driver, and
  adds an opt-in laptop brightness switch

## 2.0.2
- A PC with no network adapter that works in the macOS installer gets its stick written, with a note to connect a
  supported Ethernet or Wi-Fi adapter before installing. 2.0.0 stopped the write and asked for a recovery image that
  would not have helped
- A stick that Windows gives a new disk number just before the erase is found again and written
- Bundle driver 2.0.2 (the same driver as 2.0.0)

## 2.0.1
- PCs with an NVIDIA card can build for macOS 26 Tahoe. 2.0.0 offered only macOS 15 for them, so picking
  Tahoe stopped the build
- Bundle driver 2.0.1 (the same driver as 2.0.0)

## 2.0.0
- Pick macOS 15 Sequoia or macOS 26 Tahoe before the build
- Bundle driver 2.0.0 (security fixes, GeForce RTX 50 compute, flicker, refresh-rate and black-screen fixes)
- Tahoe boots and updates on PC models Apple did not ship it for, and boards with a Realtek 2.5G/5G port and Intel or
  Broadcom Wi-Fi no longer stop at the Apple logo
- Hybrid-core Intel PCs that stopped at EXITBS:START boot, and Intel PCs that froze with "No slide values are usable"
  get the matching memory-map setting
- Every AMD graphics card is identified, with what macOS can do on it shown in the build summary
- Experimental drivers are off unless you tick "Include experimental drivers": the AMD RX 9070 display driver and the
  MediaTek MT7921/MT7922 Wi-Fi driver. With it off, the build says which one your PC could use
- MediaTek Bluetooth works on the OEM versions people have; PCs with no supported network adapter get the offline
  installer by default
- NVMe drives macOS cannot install to are named before you start
- A rebuild for the same PC keeps its serial number, board serial, UUID and ROM; ask for a new one if macOS Setup
  says the Mac belongs to an organization
- A PC with a NullMoth-driver card is built for macOS 15 even when the engine suggests Ventura
- A build that stopped in the EFI step no longer locks out every later build
- Apple download errors (403, 502, cut-off downloads, a bad chunk) are retried where they can be and explained where
  they cannot
- USB stick writing: sticks Windows could not format are erased with diskpart, a renumbered stick is found again, and
  files that read back wrong are written again
- The Remove NVIDIA driver startup entry stays visible in the boot picker

## 1.15.0
- Fix the build stopping on ACPI tables that declare a method twice (BIOSTAR B650 and similar)
- Bundle driver 1.15.0 (fixes the GTX 16 black screen that started in 1.14)

## 1.14.7
- Leave the optional boot logo off in new builds

## 1.14.6
- Retry Apple recovery downloads that return HTTP 403

## 1.14.3
- Check for a newer version of 1401 at start-up
- Let Windows pick any free drive letter for the stick
- Retry downloads when Apple's server keeps answering 502
- Wait for antivirus to release the OpenCore validator before erasing

## 1.14.2
- Fix an empty "UsbError:" on Windows set to Chinese and other languages
- Fix "IsADirectoryError" when the stick is not ready
- Fix "'NoneType' object has no attribute 'headers'" while downloading macOS

## 1.14.0
- Work with Windows Smart App Control
- Fix "OCB: DMG has been altered" from sticks that don't keep what is written
- Prepare desktops for macOS 26
- Fix the build stopping when Windows reports a graphics card without a PCI ID

## 1.13.0
- Fix Turing cards stuck at start-up
- Fix "Remove NVIDIA driver" hanging in the boot picker

## 1.12.0
- Keep the Intel GPU on for laptop panels macOS has no driver for
- Name the files that changed when an EFI no longer matches its machine profile

## 1.11.0
- Include Lilu and AMFIPass for supported NVIDIA cards
- Read the stick's last startup log on the next build
- Fix the build failing on laptops with Iris Xe

## 1.10.0
- Use the memory settings AM5 Ryzen CPUs boot with on the first build
- Drop the DMAR table on Intel Core Ultra
- Apply the CFG-lock fix only when the log shows it is needed

## 1.9.0
- Try one more memory setting on AM5 boards
- Erase stubborn sticks with diskpart

## 1.8.0
- Use known-good settings for boards that have booted before
- Fix "Format-Volume: Invalid property" and "WinError 2" when erasing

## 1.7.0
- Pass the board's DSDT to macOS again (was dropped on about 1 in 5 PCs)
- Keep writing when Windows re-mounts the stick mid-download

## 1.6.0
- Build an EFI from a Linux USB probe report
- Accept sticks whose serial number changes on every read
- Wait out longer network stalls during the macOS download

## 1.5.0
- Finish the macOS download on networks that cut connections

## 1.4.0
- Build on PCs whose ACPI tables crash the disassembler
- Accept partial hardware scans

## 1.3.0
- Resume downloads from the last byte
- Reuse a stick that already has macOS or Windows on it
- Step through boot fixes for PCs that freeze at EXITBS:START

## 1.0.x
First public releases.
