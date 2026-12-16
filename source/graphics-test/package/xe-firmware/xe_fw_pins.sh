# Pins for the Meteor Lake / Arrow Lake / Lunar Lake firmware xe loads (xe_fw_fetch.sh): one linux-firmware commit (the
# one package/dmc_pins.sh already pins), one SHA-256 per file. Hashes measured on download;
# i915/mtl_dmc.bin equals the existing dmc_pins.sh pin (positive control). Versions from that commit's WHENCE.
COMMIT=a42217fc9c813dfc2e0254f0ac21ff6034098a79
BASE="https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain"
# Meteor Lake and Arrow Lake (6.14 xe_uc_fw.c: METEORLAKE guc mtl 70.x, huc_gsc mtl, gsc mtl release 102)
FILES_MTL="i915/mtl_guc_70.bin i915/mtl_huc_gsc.bin i915/mtl_gsc_1.bin i915/mtl_dmc.bin"
# Lunar Lake (6.14 xe_uc_fw.c: LUNARLAKE guc lnl 70.x, huc lnl, gsc lnl release 104; intel_dmc.c display 20.00 xe2lpd)
FILES_LNL="xe/lnl_guc_70.bin xe/lnl_huc.bin xe/lnl_gsc_1.bin i915/xe2lpd_dmc.bin"
LICENSES="LICENSES/LICENSE.i915 LICENSES/LICENSE.xe"
xe_fw_sha() {
  case "$1" in
    i915/mtl_guc_70.bin)   echo 7794f0b6abe5fcd9c6f47035dafe2199f30a6e7d230bd5a53fbf8005a60e5911;;  # 320320 B, GuC 70.53.0
    i915/mtl_huc_gsc.bin)  echo 3ea23f39e946122d1446565d1a07c0866bf3e3c8819b43134925371d877ca4cd;;  # 561152 B, HuC 8.5.4
    i915/mtl_gsc_1.bin)    echo 01e8e2bb0eae90e3b4471703bb04d1bd13adb43373480fb10be6f101b877e0f3;;  # 1142784 B, GSC 102.1.15.1926
    i915/mtl_dmc.bin)      echo 1b3b826195d50fae6611d29e0eb348e641a3ada3e0436ee0b987124f47a0e0db;;  # 52712 B, DMC 2.23
    xe/lnl_guc_70.bin)     echo 0583117763d2721b1b3a96c84d610229c18e644dce3a624b4e0ccc32952f5eaa;;  # 348992 B, GuC 70.72.1
    xe/lnl_huc.bin)        echo 320e765cbe42b0f5f95333794a6a00a4e67246d6ad8393b59b64efdc3506cfe9;;  # 643072 B, HuC 9.4.13
    xe/lnl_gsc_1.bin)      echo b9a28846de2df43e8464cb783f965efe3a20df54da26392576583a4e0f4bbef1;;  # 1163264 B, GSC 104.0.5.1429
    i915/xe2lpd_dmc.bin)   echo eb6f1283f714b9a8af3492802d1478e774e7795e09d75b56865ddaca3ae07abc;;  # 60448 B, DMC 2.29
    LICENSES/LICENSE.i915) echo 8542aeabf2761935122d693561e16766ce1bcc2b0d003204f9040b7d6d929f2e;;  # 2080 B
    LICENSES/LICENSE.xe)   echo 26b3c946f1f378ff25bb3bb7c365d108a2bc0bf08619e5e08bc0e4f9aaa6ee1e;;  # 2041 B
    *) echo none;;
  esac
}
