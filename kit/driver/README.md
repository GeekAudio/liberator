# NullMoth Golden Gate: driver package (macOS 27.2, build 26B123)

Installs the NullMoth NVIDIA driver for macOS 27: the kernel extensions and their kernel collection, the loader that
hands the collection to the kernel at start-up, and the Metal driver with its Vulkan back end and settings.

1401 runs this for you in the last step of Golden Gate. By hand:

    sudo bash install-driver.sh              shows what it would do, changes nothing
    sudo bash install-driver.sh --apply      installs
    sudo bash install-driver.sh --uninstall  puts back every file it replaced and removes every file it added
    sudo bash install-driver.sh --system "/Volumes/X" --data "/Volumes/X - Data" [--dry-run | --apply | --uninstall]

Every file is checked against MANIFEST before anything is touched. A replaced file is kept first under
`/Library/NullMoth/golden-gate/driver/orig`. It writes one log, `/Library/NullMoth/golden-gate/driver/install.log`.
It refuses any macOS build but 26B123.

The auxiliary-collection loader runs under the kit's own names: job `com.nullmoth.auxkcload`
(`/System/Library/LaunchDaemons/com.nullmoth.auxkcload.plist`, which launchd starts early) and program
`/Library/NullMoth/bringup/auxkcload`. An earlier kit put them on Apple's names (`com.apple.kernelmanagement.auxkcload`,
`/usr/libexec/auxkcload`); an install removes those two files when, and only when, their content is the kit's own.
`auxkcload-job.sh` holds the shared logic.
