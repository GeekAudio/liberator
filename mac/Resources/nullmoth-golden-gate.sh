#!/bin/bash
# Prepare for Golden Gate: move a Mac that 1401 set up for macOS 26 to macOS 27.2, keeping the way back.
#
# Offered only with a NullMoth v3 kit (a local folder with v3-kit.json and the macOS 27 kexts). Without one every
# step stops before reading or changing anything, and no public build of 1401 carries a kit.
#
# The steps are the ones p1401/golden_gate.py defines, with the same folders and the same state file, so a
# partition staged by either can be finished, rolled back or cancelled by the other:
#   preflight  changes nothing: macOS 26, a card the macOS 27 driver takes, startup files made by 1401, room on the
#              startup partition and on the disk
#   stage      EFI/OC is copied to EFI/OC-27-staged and the kit turns the copy into the macOS 27 startup files;
#              the firmware still starts EFI/OC. The kit's two packages are checked and recorded, not copied:
#              finish runs them from the kit, and a driver package does not fit a startup partition
#   activate   with --confirm only: EFI/OC is kept as EFI/OC-26 and the staged folder becomes EFI/OC
#   rollback   the reverse of activate
#   cancel     rollback if needed, then everything stage made is removed
#   installer  lays macOS 27 down on its own volumes beside macOS 26 with the kit's lay-down script: its dry run,
#              then the real run (it downloads Apple's restore image from Apple, about 26 GB). The new system
#              starts at Apple's Setup Assistant unless --bring-account names an account to carry over
#   collections makes the Intel kernel collections for macOS 27 with the kit's maker (its dry run, then the real
#              run); refuses while the kit has none. It comes before installer, which hands them to the lay-down
#   finish     from macOS 26, after macOS 27 is laid down and before its first start: runs the kit's system
#              installer and then its v3 driver installer against the macOS 27 volumes, both dry runs first
#   local      on macOS 27 itself, for a newer kit or a repair: the kit's system installer and then its driver
#              installer against the macOS that is running. Dry runs only, unless --confirm is given
#   status     prints the state
#
# The kit is trusted only by where it is and who owns it, never by what it says about itself: this script runs as
# root, copies the kit's kexts into the startup files and runs the kit's installers. So the kit folder, every
# file in it and every folder above it must belong to root and be writable by root alone. The kit is then copied to
# a private folder, checked again there, and only that copy is read, copied from or run. What the manifest may put
# in the config is limited to the keys and boot arguments listed below; anything else is refused by name.
#
# usage: nullmoth-golden-gate.sh <step> --root <mounted startup partition> --kit <v3 kit> [--confirm] [--kit-model]
# --kit-model (stage): keep the model the kit sets instead of the model for this kind of machine; the second attempt
# when macOS 27 does not start with that model.
# --legacy-nvidia: the user asked for the experimental Maxwell/Pascal driver. A machine whose only NVIDIA cards are
# Maxwell or Pascal (device id 1340-1d7f) then passes preflight and stages as an NVIDIA machine when the kit's driver
# package carries the Maxwell/Pascal collection, and the driver installer gets GG_LEGACY_NVIDIA=1. Never chosen by
# detection alone. Setup's --gg-legacy-nvidia passes it in the environment.
# test-hook-begin
# In this source only, and removed from the copy the app carries (build.sh, tools/strip_test_hooks.py): options
# that replace what the script would measure on this Mac, so the tests can stand in for another PC.
#        [--macos-major N] [--gpu-id XXXX]... [--disk-free-gb N] [--device-id VVVV-PPPP]...
#        [--volumes DIR] [--cpu-vendor NAME] [--laptop yes|no]
# --diskutil: a stand-in for diskutil. --tools: a folder of stand-ins for the system tools the check probes.
# --kc-work: where the kernel collections go. --step-log: the step log (its folder also holds the records).
# test-hook-end
#
# What finish runs, from the private copy of the kit. The manifest names two packages, each a plain folder in the
# kit and a plain file in that folder:
#   "system": {"dir": ..., "installer": ...}   the interpreter and routes for Apple's arm64-only programs
#   "driver": {"dir": ..., "installer": ...}   the v3 NVIDIA driver
# Every run gets --payload <package folder> --system <volume> --data <volume> --esp <startup partition>. The dry
# runs add --dry-run and the real runs add --apply: an installer changes nothing unless it is told to. Order: system
# dry run, driver dry run, system, driver. A dry run must not need the other package installed. Finish refuses when
# either package is missing.
# --local-ai yes (the user's answer to the app's question) adds --local-ai to both driver runs, and only for the NVIDIA
# driver package: it stages Local AI, which the user installs for their account on macOS 27 after the restart.
# The local step runs the same four in the same order with --payload alone: an installer given no --system and
# --data works on the macOS it is started from, and macOS 27 cannot open the startup partition.
set -u
umask 022
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
PB=/usr/libexec/PlistBuddy
HERE=$(cd "$(dirname "$0")" && pwd)
STAGED=OC-27-staged; KEPT=OC-26; RENEWED=OC-27-old; CHOICES=golden-gate-drivers.txt; DRVLOG=golden-gate-drivers.log; DRIVER=NullMoth-v3; STATE=golden-gate.json; MANIFEST=v3-kit.json
FROM_MAJOR=26; TARGET=27.2
# One number for the room macOS 27 needs on the disk this macOS runs from, from the kit scripts' own figures: 35 GB
# for the new volumes, and 49 GB of work files while it runs (26 GB downloaded from Apple, 23 GB unpacked), which are
# removed afterwards. The lay-down script checks the container and its work folder again, exactly, before it starts.
# The kernel collections step needs 8 GB of work space of its own before that.
MIN_DISK_GB=92
# Where the kernel collections are made, and where the install step looks for them.
KCWORK="/Library/Application Support/1401/golden-gate/kernel-collections"
# Where the kit's lay-down keeps what it downloads (Apple's restore image, the Kernel Debug Kit) between runs.
LAYWORK="/Library/Application Support/1401/golden-gate/laydown"
DOWNLOAD_GB=27        # the most the downloads can take off the room that is still needed
PREBOOT=/System/Volumes/Preboot   # where the running macOS has its Preboot volume mounted
SIZE_GB=""            # the size the user chose for macOS 27 (--size-gb); empty = no limit
SYSTEM_GB=20          # chosen by us: the macOS 27.2 system volume measured 19 GB used on the first lay-downs
SIZE_MIN_GB=40        # chosen by us: the system plus 20 GB for an account, apps and updates
ESP_MARGIN_KB=8192    # kept free on the startup partition after the staged copy
NV=7C436110-AB2A-4BBB-A880-FE41995C9F82
# All a kit's manifest may set in config.plist, and all it may add to boot-args (p1401/v3_macos27.py has the same lists).
SET_ALLOWED="Misc/Security/SecureBootModel PlatformInfo/Generic/SystemProductName"
BOOT_ARGS_ALLOWED="-v -lilubetaall -vsmcbeta -no_compat_check a2x_conlive=1 pci_log=0x201 pci_log_mode=0x2 gfxrst=4 nvrmholdcap=180 nmxintel=3 nmxamd=3 nmxfb_pipe=1 a2x_pcibus=0x10010fe a2x_nondrv=1 a2xbootarm=1 debug=0x100100 arcxefb=1"
# The model a machine presents as on macOS 27 follows the kind of machine, not its graphics card: a desktop is a Mac
# Studio, a laptop on built-in graphics alone a MacBook Air, a laptop with a graphics card a MacBook Pro. Each entry is
# kind:model:board. The board is the board ID Apple's own device tree gives that model (its "target-type"); model and
# board are a pair and are never mixed across entries, and Apple's Software Update offers macOS 27 updates keyed on it.
# The two laptop rows are the 13-inch Air and 14-inch MacBook Pro: the scan gives no screen size, so the smaller model
# of each kind is used. p1401/v3_macos27.py IDENTITY is the same table.
IDENTITY_TABLE="desktop:Mac15,14:J575dAP air:Mac17,3:J813AP pro:Mac17,9:J714sAP"

STEP=${1:-}; [ $# -gt 0 ] && shift
ROOT=""; KIT=""; CONFIRM=0; DRVOFF=""; DRVON=""; MAJOR=""; GPUS=""; GPUS_GIVEN=0; GPUS_ARG=0; DISK_GB=""; DEVIDS=""; DEVIDS_GIVEN=0; ESPFREE=""; ESPBACKUP_GIVEN=""
PCITREE=""; DISPLAYS=""; DISPLAYS_GIVEN=0; APPLEIDS=""; APPLEIDS_GIVEN=0
ACCELTREE=""                            # a saved device tree, in place of reading this machine's (tests)
DRVROOT=""                              # a folder standing for / where driver folders are read (tests)
DISKUTIL=/usr/sbin/diskutil; TOOLS=""
KITMODEL=0; CPUV=""; LAPTOP=""; ACCOUNT=""
# --startlog yes: the startup log. The macOS 27 startup files get the boot arguments that make a failed start say why (the
# verbose screen, the platform driver's heartbeat, a power-button tap that breaks into a hung kernel). Off unless asked
# for, and made again without it on the next stage or refresh. Never the take-the-screen argument a Mac froze on.
STARTLOG=""; STARTLOG_ARGS="-v debug=0x104"
REPORT=""; KITTAG=""   # --report yes|no: the owner's answer about start reports from macOS 27; --kit-tag: the kit's release
LOCALAI=""; AIARGS=()  # --local-ai yes|no: the user's answer about Local AI on macOS 27 (only the exact word yes asks)
# Every step's lines also go to one log on this macOS: a step that stopped can be read afterwards, Send logs takes
# it, and the app shows its last line while a long step runs. Kept under 1 MB: past that the older half is dropped.
STEPLOG=/Library/NullMoth/golden-gate/steps.log
MODELGIVEN=""; HYBRID=0
# the Maxwell/Pascal choice: --legacy-nvidia, or GG_LEGACY_NVIDIA=1 from setup (--gg-legacy-nvidia)
LEGNV=0; [ "${GG_LEGACY_NVIDIA:-}" = 1 ] && LEGNV=1
while [ $# -gt 0 ]; do case "$1" in
  --root) ROOT=${2:-}; shift;; --kit) KIT=${2:-}; shift;; --confirm) CONFIRM=1;; --kit-model) KITMODEL=1;;
  --bring-account) ACCOUNT=${2:-}; shift;; --size-gb) SIZE_GB=${2:-}; shift;;
  --report) REPORT=${2:-}; shift;; --startlog) STARTLOG=${2:-}; shift;; --kit-tag) KITTAG=${2:-}; shift;;
  --local-ai) LOCALAI=${2:-}; shift;;
  --off) DRVOFF=${2:-}; shift;; --on) DRVON=${2:-}; shift;;
  --hybrid-igpu) HYBRID=1;;   # opt-in only (B7B-10): see not_for_this. Nothing detects a hybrid laptop and turns this on.
  --legacy-nvidia) LEGNV=1;;  # opt-in only: the experimental Maxwell/Pascal driver (see the usage above)
  # test-hook-begin
  --macos-major) MAJOR=${2:-}; shift;; --gpu-id) GPUS="$GPUS ${2:-}"; GPUS_GIVEN=1; GPUS_ARG=1; shift;; --pci-tree) PCITREE=${2:-}; shift;; --accel-tree) ACCELTREE=${2:-}; shift;;
  --disk-free-gb) DISK_GB=${2:-}; shift;; --esp-free-kb) ESPFREE=${2:-}; shift;; --esp-backup) ESPBACKUP_GIVEN=${2:-}; shift;; --device-id) DEVIDS="$DEVIDS ${2:-}"; DEVIDS_GIVEN=1; shift;;
  --diskutil) DISKUTIL=${2:-}; shift;; --tools) TOOLS=${2:-}; shift;; --kc-work) KCWORK=${2:-}; shift;; --lay-work) LAYWORK=${2:-}; shift;; --preboot) PREBOOT=${2:-}; shift;; --step-log) STEPLOG=${2:-}; shift;;
  --cpu-vendor) CPUV=${2:-}; shift;; --laptop) LAPTOP=${2:-}; shift;; --model) MODELGIVEN=${2:-}; shift;;
  --display) DISPLAYS="$DISPLAYS ${2:-}"; DISPLAYS_GIVEN=1; shift;; --apple-id) APPLEIDS="$APPLEIDS ${2:-}"; APPLEIDS_GIVEN=1; shift;;
  # test-hook-end
  *) echo "STOP unknown option $1"; echo "RESULT stop"; exit 2;; esac; shift; done
# >>> common.sh progress
step() { echo "STEP $*"; }
ok()   { echo "OK   $*"; }
note() { echo "NOTE $*"; }
# A refusal that is the running macOS's doing (a system tool is missing or cannot do what is needed) ends with code 3
# and one line starting "SYSTEM:".
system_stop() { echo "SYSTEM: $*"; echo "RESULT system"; exit 3; }
# <<< common.sh progress
# The owner's answer about start reports is carried onto the macOS 27 data volume ($1) with the kit's release tag. The
# reporter there (the kit's start-report.sh) collects and sends nothing without the consent file, so "no" and no answer
# both leave macOS 27 silent, and a later "no" takes an earlier "yes" back.
# report_drop <name>: remove one file of the report folder on the data volume, and only when no part of the path to
# it is a link; the file itself may be one, since removing a link never touches what it names
report_drop() {
  local cur=$DATA part
  [ -n "$DATA" ] && [ -d "$DATA" ] && [ ! -L "$DATA" ] || return 1
  for part in Library NullMoth report; do
    cur="$cur/$part"
    [ ! -L "$cur" ] || return 1
    [ -d "$cur" ] || return 0
  done
  rm -f "$cur/$1"
}
# report_choice <data volume>: both files are written by root onto a volume other software has also written to, so
# they go through put_on_data (no link anywhere on the path, a private temporary file, then a rename)
report_choice() {
  local DATA=$1 t
  if [ "$REPORT" = yes ]; then
    t=$(mktemp "${TMPDIR:-/tmp}/gg-report.XXXXXX") || { note "the start-report choice could not be written; macOS 27 will send nothing"; return 0; }
    : > "$t"
    if ! put_on_data "$t" Library/NullMoth/report/consent; then
      rm -f "$t"; note "the start-report choice could not be written; macOS 27 will send nothing"; return 0
    fi
    case "$KITTAG" in
      ''|*[!A-Za-z0-9._-]*) report_drop kit-tag || true;;
      *) printf '%s\n' "$KITTAG" > "$t"; put_on_data "$t" Library/NullMoth/report/kit-tag || note "the kit's tag could not be recorded for start reports";;
    esac
    rm -f "$t"
    ok "start reports from macOS 27: on (agreed during setup)"
  else
    if report_drop consent; then ok "start reports from macOS 27: off"
    else note "the start-report folder on the new volume is not a plain folder; it was left alone"; fi
  fi
}
step_log() {     # from here on everything this step prints is also appended to the step log; without the right to write it, nothing changes
  # Root writes the folder and the log; everyone may read them: the app, running as the user, follows the log to
  # show its progress bar. The setup that starts this runs with a umask that would leave both owner-only.
  mkdir -p "$(dirname "$STEPLOG")" 2>/dev/null && touch "$STEPLOG" 2>/dev/null || return 0
  chmod 755 "$(dirname "$STEPLOG")" 2>/dev/null; chmod 644 "$STEPLOG" 2>/dev/null
  if [ "$(stat -f %z "$STEPLOG" 2>/dev/null || echo 0)" -gt 1048576 ]; then tail -c 524288 "$STEPLOG" > "$STEPLOG.tmp" 2>/dev/null && mv -f "$STEPLOG.tmp" "$STEPLOG"; fi
  echo "== $(date '+%F %T') $STEP" >> "$STEPLOG" 2>/dev/null || return 0
  exec > >(tee -a "$STEPLOG") 2>&1
}
case "$STEP" in status|downloads|'') ;; *) step_log;; esac
PRIV=""
trap '[ -z "$PRIV" ] || rm -rf "$PRIV"; case "$STEP" in installer|collections|downloads|clear-downloads|remove) type dl_record >/dev/null 2>&1 && dl_record;; esac' EXIT
# >>> common.sh stopplain
stop() { echo "STOP $*"; echo "RESULT stop"; exit 1; }
# <<< common.sh stopplain
# The only owner a trusted file may have: root.
# test-hook-begin
# In this source only: when the script is itself not running as root it has no rights to lend, and the user running
# it is accepted too. That is how the tests run it. The copy the app carries accepts root alone.
ME=$(id -u)
# test-hook-end
# ship: ME=0
owner_ok() { [ "$1" = 0 ] || [ "$1" = "$ME" ]; }
tree_trusted() {   # every file and folder under $1 belongs to a trusted owner and is writable by its owner only
  [ -d "$1" ] && [ ! -L "$1" ] || return 1
  links_inside "$1" || return 1
  [ -z "$(find "$1" ! -user 0 ! -user "$ME" -print 2>/dev/null | head -n 1)" ] || return 1
  [ -z "$(find "$1" ! -type l \( -perm -020 -o -perm -002 \) -print 2>/dev/null | head -n 1)" ] || return 1
}
# A symbolic link is trusted by where it sits; what it names is checked only when that is inside the tree too. So a
# link in a kit may only name, by a relative path, something inside the kit (a bundle's Versions/Current, a library's
# short name). A link with a full path, one that climbs out of the kit, or one that names nothing would let a file
# outside the kit be copied, read or run as root, and is refused. A package's installer is never a link at all.
links_inside() {
  local root l t d b
  root=$(cd "$1" 2>/dev/null && pwd -P) || return 1
  while IFS= read -r l; do [ -n "$l" ] || continue
    t=$(readlink "$l") || return 1
    case "$t" in ''|/*) return 1;; esac
    b=$(basename "$t"); case "$b" in .|..) return 1;; esac
    d=$(cd "$(dirname "$l")" 2>/dev/null && cd "$(dirname "$t")" 2>/dev/null && pwd -P) || return 1
    case "$d/" in "$root"/*) ;; *) return 1;; esac
    [ -e "$d/$b" ] || return 1
  done < <(find "$1" -type l -print 2>/dev/null)
  return 0
}
# ro_mount DIR: DIR is / and the system volume is mounted read-only. Nobody can change a folder there without root
# remounting the volume, so the permission bits of / do not matter. A PC's macOS 27 system volume has / as 775
# root:admin (read-only, like every macOS since 10.15), and the check below refused every kit on that PC for it.
# Only / is excepted (only root mounts there), and the read-only flag comes from diskutil, not from mount's text,
# which a volume mounted at a crafted path could imitate.
ro_mount() {
  [ "$1" = / ] || return 1
  "${TOOLS:+$TOOLS}/usr/sbin/diskutil" info / 2>/dev/null | awk -F: '$1 ~ /^ *Volume Read-Only$/ { f = ($2 ~ /^ *Yes/) } END { exit !f }'
}
chain_trusted() {  # $1 and every folder above it, up to /
  local d depth=0; d=$(cd "$1" 2>/dev/null && pwd -P) || return 1
  while :; do
    depth=$((depth + 1)); [ "$depth" -le 64 ] || return 1   # a path is never this deep; never loop on a path that does not reach /
    owner_ok "$(stat -f %u "$d" 2>/dev/null)" || return 1
    case "$(stat -f %Lp "$d" 2>/dev/null)" in ''|*[2367]|*[2367]?) ro_mount "$d" || return 1;; esac
    [ "$d" = / ] && break; d=$(dirname "$d"); done
}
upper() { printf '%s' "$1" | tr '[:lower:]' '[:upper:]'; }

NOT_OFFERED="macOS 27 is not offered by this build of 1401. It needs the NullMoth v3 kit, which is not public."
# pex KEY FILE: one value of a plist, printed only when plutil found it. On macOS 15 a missing key makes
# `plutil -extract ... raw` print its error message on STDOUT, so a caller that captured the output read the message
# as the value: every kit entry without an executable or comment failed the text check and staging stopped with "a kit
# entry has a field 1401 will not write" (users on macOS 15, Beta 4 and Beta 5). macOS 26/27 print nothing there.
pex() { local v; v=$(plutil -extract "$1" raw -o - "$2" 2>/dev/null) || return 1; printf '%s' "$v"; }
kv() { pex "$1" "$KIT/$MANIFEST"; return 0; }      # one value of the kit's manifest (empty when absent)
khas() { plutil -extract "$1" raw -o - "$KIT/$MANIFEST" >/dev/null 2>&1; }
kit_ok() {
  # KIT_WHY names the first thing wrong, so a kit that is installed but not whole is not reported as "not public".
  KIT_WHY=""
  [ -n "$KIT" ] && [ -f "$KIT/$MANIFEST" ] || { KIT_WHY="the kit has no $MANIFEST"; return 1; }
  [ "$(kv darwin)" = 27 ] || { KIT_WHY="the kit's $MANIFEST is not for macOS 27 (darwin '$(kv darwin)')"; return 1; }
  local n i name
  n=$(kv kexts) || { KIT_WHY="the kit's $MANIFEST has no driver list"; return 1; }
  case "$n" in ''|*[!0-9]*|0) KIT_WHY="the kit's $MANIFEST lists no drivers"; return 1;; esac
  i=0; while [ "$i" -lt "$n" ]; do
    name=$(kv kexts.$i.name)
    printf '%s' "$name" | grep -Eq '^[A-Za-z0-9_.+-]{1,96}\.kext$' || { KIT_WHY="the kit lists a driver with an unusable name"; return 1; }
    [ -f "$KIT/Kexts/$name/Contents/Info.plist" ] || { KIT_WHY="the kit lists $name but does not hold it"; return 1; }
    i=$((i + 1)); done
  # -v is required: without it macOS 27.2 stops at the graphical progress screen on these PCs
  n=$(kv boot_args) || { KIT_WHY="the kit's $MANIFEST has no boot arguments"; return 1; }; i=0; local seen=0
  case "$n" in ''|*[!0-9]*) KIT_WHY="the kit's boot argument count is not a number"; return 1;; esac
  while [ "$i" -lt "$n" ]; do [ "$(kv boot_args.$i)" = "-v" ] && seen=1; i=$((i + 1)); done
  [ $seen = 1 ] || { KIT_WHY="the kit's boot arguments do not include -v"; return 1; }
}
kit_refusal() {  # the stop text: the plain "not offered" only when there is no kit at all
  if [ -n "$KIT" ] && [ -f "$KIT/$MANIFEST" ] && [ -n "${KIT_WHY:-}" ]; then
    printf '%s' "macOS 27 is not offered by this build of 1401: the v3 kit is installed but unusable ($KIT_WHY)."
  else printf '%s' "$NOT_OFFERED"; fi
}

case "$STEP" in preflight|stage|activate|rollback|cancel|installer|collections|finish|local|status|laid|kit-current|refresh|drivers|downloads|clear-downloads|remove) ;;
  *) echo "STOP the step must be preflight, stage, activate, rollback, cancel, installer, collections, finish, local, status, laid, kit-current, refresh, drivers, downloads, clear-downloads or remove"; echo "RESULT stop"; exit 2;; esac
# The way back (rollback, cancel) and status need no kit: they must work on a Mac whose kit is gone.
kit_allowed() {  # stops, naming it, on a config key or boot argument the manifest may not set
  local key a n i
  if khas set; then
    while IFS= read -r key; do [ -n "$key" ] || continue
      case " $SET_ALLOWED " in *" $key "*) ;; *) stop "the v3 kit sets a config key 1401 does not let a kit set: $key. Nothing was changed";; esac
    done <<EOF
$(kv set)
EOF
  fi
  n=$(kv boot_args); i=0
  while [ "$i" -lt "$n" ]; do a=$(kv boot_args.$i)
    case " $BOOT_ARGS_ALLOWED " in *" $a "*) ;; *) stop "the v3 kit adds a boot argument 1401 does not let a kit add: $a. Nothing was changed";; esac
    i=$((i + 1)); done
}
use_kit() {      # trust the kit by owner and place, then work only from a private copy of it
  [ -n "$KIT" ] && [ -f "$KIT/$MANIFEST" ] || stop "$NOT_OFFERED Nothing was changed"
  chain_trusted "$KIT" && tree_trusted "$KIT" \
    || stop "the v3 kit at $KIT is not trusted: it, everything in it and every folder above it must belong to root and be writable by root only, and no symbolic link in it may name anything outside it. Nothing was changed"
  PRIV=$(mktemp -d -t 1401-golden-gate) || stop "could not make a private folder for the kit. Nothing was changed"
  cp -R "$KIT" "$PRIV/kit" || stop "could not copy the kit. Nothing was changed"
  KIT="$PRIV/kit"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit did not come out as it must. Nothing was changed"
  kit_ok || stop "$(kit_refusal) Nothing was changed"
  kit_allowed
}
case "$STEP" in rollback|cancel|status|laid|downloads|clear-downloads|remove) ;; *) use_kit;; esac
[ "$STEP" = installer ] || [ "$STEP" = collections ] || [ "$STEP" = local ] || [ "$STEP" = laid ] || [ "$STEP" = downloads ] || [ "$STEP" = clear-downloads ] || { [ -n "$ROOT" ] && [ -d "$ROOT/EFI" ] || stop "no EFI folder at ${ROOT:-<none>}. Nothing was changed"; }
EFI="$ROOT/EFI"; C="$EFI/OC/config.plist"

read_state() {   # prints none, staged or active; fails on a state file 1401 did not write
  [ -e "$EFI/$STATE" ] || { echo none; return 0; }
  local s; s=$(pex state "$EFI/$STATE") || return 1
  case "$s" in staged|active) echo "$s";; *) return 1;; esac
}
layout_ok() {    # the folders must be the ones the state names
  local oc=0 st=0 kp=0
  [ -d "$EFI/OC" ] && oc=1; [ -d "$EFI/$STAGED" ] && st=1; [ -d "$EFI/$KEPT" ] && kp=1
  case "$1" in none) [ "$oc$st$kp" = 100 ];; staged) [ "$oc$st$kp" = 110 ];; active) [ "$oc$st$kp" = 101 ];; *) return 1;; esac
}
# What names a kit for the startup files: its manifest and every file of its Kexts folder, since those are what the
# startup files are made from. The manifest alone is not enough: a kit can carry a newer build of a kext under the
# same name with the same manifest, and the startup files would then never be made again.
kit_id() {
  { md5 -q "$KIT/$MANIFEST" 2>/dev/null || return 1
    (cd "$KIT/Kexts" 2>/dev/null && find . -type f | LC_ALL=C sort | while IFS= read -r f; do printf '%s %s\n' "$(md5 -q "$f")" "$f"; done)
  } | md5 -q
}
write_state() {  # $1 = state, $2 = driver note, $3 = driver installer, $4 = system package note
  # kit_md5 names the kit the startup files were staged from (its manifest's checksum). The stage step sets it; every
  # later write carries the recorded value on. A record without it was written by a release that did not keep it,
  # and is read as "another kit": that is how a newer release knows the startup files must be made again.
  local tmp="$EFI/$STATE.tmp" km="${STATE_KIT:-}"
  [ -n "$km" ] || km=$(pex kit_md5 "$EFI/$STATE")
  case "$km" in *[!0-9a-f]*) km="";; esac
  printf '{\n "state": "%s",\n "from_major": %s,\n "target": "%s",\n "staged_at": %s,\n "driver": "%s",\n "driver_installer": "%s",\n "system": "%s",\n "kit_md5": "%s"\n}\n' \
    "$1" "$FROM_MAJOR" "$TARGET" "$(date +%s)" "$2" "$3" "${4:-}" "$km" > "$tmp" && mv -f "$tmp" "$EFI/$STATE"
}
heal() {         # a swap stopped between its two renames leaves no EFI/OC: put macOS 26's files back (golden_gate.py _heal)
  # the refresh step's swap, stopped between its two renames: the startup files it had set aside go back
  if [ ! -d "$EFI/OC" ] && [ -d "$EFI/$RENEWED" ] && [ -d "$EFI/$KEPT" ]; then
    mv "$EFI/$RENEWED" "$EFI/OC" || stop "EFI/OC is missing and the macOS 27 startup files could not be put back from EFI/$RENEWED"
    note "a stopped run had left no EFI/OC; the macOS 27 startup files it had set aside are back as the default"
    return 0
  fi
  [ ! -d "$EFI/OC" ] && [ -d "$EFI/$STAGED" ] && [ -d "$EFI/$KEPT" ] || return 0
  mv "$EFI/$KEPT" "$EFI/OC" || stop "EFI/OC is missing and macOS 26's startup files could not be put back from EFI/$KEPT"
  note "a stopped run had left no EFI/OC; macOS 26's startup files are back as the default"
  if [ -e "$EFI/$STATE" ]; then
    write_state staged "$(pex driver "$EFI/$STATE")" "$(pex driver_installer "$EFI/$STATE")" "$(pex system "$EFI/$STATE")" \
      || stop "macOS 26's startup files are back, but the record could not be updated"
  fi
}
# A record whose folders are gone: new startup files were made over a partition Golden Gate had used (a fresh EFI,
# OpenCore Legacy Patcher), so only EFI/OC is there. When that EFI/OC is not macOS 27's (no a2xbootarm=1, which every
# macOS 27 config carries), the record is stale and the run starts as a first one; a 27 config keeps the stop, since
# taking it for macOS 26's would lose the way back. Beta 7-9 reports stopped here with "record says active".
stale_record() {
  case "$1" in staged|active) ;; *) return 1;; esac
  layout_ok none || return 1
  # only a config that reads can say it is not macOS 27's: an unreadable one keeps the stop
  plutil -lint "$C" >/dev/null 2>&1 || return 1
  plutil -extract NVRAM.Add.7C436110-AB2A-4BBB-A880-FE41995C9F82.boot-args raw -o - "$C" 2>/dev/null | grep -qw 'a2xbootarm=1' && return 1
  return 0
}
state_or_stop() {
  heal
  ST=$(read_state) || stop "the Golden Gate state file on this partition is not one 1401 wrote. Nothing was changed"
  # Only staging acts on a stale record (it starts the move over); every other step still refuses a partition that
  # does not match its record, and status only reads it as none.
  if [ "$STEP" = stage ] && stale_record "$ST"; then
    local old; old="$EFI/$STATE.stale-$(date -u +%Y%m%d%H%M%S)"
    mv "$EFI/$STATE" "$old" || stop "the Golden Gate record says $ST but its folders are gone, and the record could not be moved aside. Nothing was changed"
    note "the Golden Gate record said $ST, but this partition holds only EFI/OC and it is not macOS 27's: its startup files were made again. The old record is kept as ${old##*/} and this run starts as a first one"
    ST=none
  fi
  layout_ok "$ST" || stop "the startup partition is not in the state its Golden Gate record says ($ST). Nothing was changed"
}
is_1401_efi() {
  [ -f "$ROOT/.1401-build" ] && return 0
  [ -f "$C" ] || return 1
  plutil -convert xml1 -o - "$C" 2>/dev/null | grep -Eq '<string>1401( \||:)'
}
# A real Mac starts macOS 26 from OpenCore files 1401 did not build (OpenCore Legacy Patcher writes them). What tells
# a real Mac from a PC, in the files themselves: a PC cannot start macOS without a kext that stands in for Apple's
# SMC chip, and a Mac has the chip, so its config loads none. The config must still be a whole OpenCore config.
is_mac_efi() {
  [ -f "$C" ] || return 1
  plutil -extract Kernel.Add raw -o - "$C" >/dev/null 2>&1 || return 1
  plutil -extract PlatformInfo raw -o - "$C" >/dev/null 2>&1 || return 1
  ! plutil -convert xml1 -o - "$C" 2>/dev/null | awk '
      /<key>BundlePath<\/key>/ { getline; b = $0 } /<key>Enabled<\/key>/ { getline; if ($0 ~ /<true\/>/ && b ~ /(VirtualSMC|FakeSMC)\.kext<\/string>/) f = 1 }
      /<\/dict>/ { b = "" } END { exit !f }'
}
# machine_kind: "mac" or "pc", for the driver installers. A Mac's own OpenCore files say "mac". On macOS 27 itself
# (the local step) the startup partition is not opened, so the running system answers instead: a PC starts with an
# SMC emulator (VirtualSMC or FakeSMC) loaded and a Mac with its own SMC. Asking the startup partition there always
# said "pc", and a real Mac's update then carried graphics drivers only and stopped on "found no driver". When the
# list of loaded drivers cannot be read the answer is "pc", the narrower carry.
machine_kind() {
  if [ -f "$C" ]; then is_mac_efi && echo mac || echo pc; return 0; fi
  local loaded; loaded=$("${TOOLS:+$TOOLS}/usr/bin/kmutil" showloaded --list-only 2>/dev/null)
  if [ -z "$loaded" ] || printf '%s\n' "$loaded" | grep -qE 'as\.vit9696\.VirtualSMC|FakeSMC'; then echo pc; else echo mac; fi
}
# startup_why: why the files at $EFI/OC are neither a 1401 build nor a Mac's own OpenCore files, in words the owner can
# act on (an OpenCore Legacy Patcher config has the same place and shape as a Mac's own: this names what differs)
startup_why() {
  [ -d "$EFI/OC" ] || { printf '%s' "there is no OC folder in $EFI (OpenCore's files are expected at EFI/OC on this partition; if OpenCore Legacy Patcher put them on another disk's EFI partition, start from that disk or copy its EFI folder here)"; return; }
  [ -f "$C" ] || { printf '%s' "there is no config.plist in $EFI/OC"; return; }
  plutil -convert xml1 -o /dev/null "$C" 2>/dev/null || { printf '%s' "the config.plist in $EFI/OC cannot be read as a property list"; return; }
  plutil -extract Kernel.Add raw -o - "$C" >/dev/null 2>&1 || { printf '%s' "the config.plist in $EFI/OC is not a whole OpenCore config (it has no Kernel > Add list)"; return; }
  plutil -extract PlatformInfo raw -o - "$C" >/dev/null 2>&1 || { printf '%s' "the config.plist in $EFI/OC is not a whole OpenCore config (it has no PlatformInfo section)"; return; }
  printf '%s' "the config was not recognised"
}
# A PC's own OpenCore files that 1401 did not build (made by hand or with another tool): a whole config that loads an
# SMC stand-in. Testers who had one were refused and got past it by creating the .1401-build marker by hand, and the
# rest of the run took their files as it takes a 1401 build (every setting kept, macOS 27's added), so they are taken.
is_pc_efi() {
  [ -f "$C" ] || return 1
  plutil -extract Kernel.Add raw -o - "$C" >/dev/null 2>&1 || return 1
  plutil -extract PlatformInfo raw -o - "$C" >/dev/null 2>&1 || return 1
  ! is_mac_efi
}
startup_ok() {   # sets EFIKIND to 1401, mac or pc
  if is_1401_efi; then EFIKIND=1401; return 0; fi
  if is_mac_efi; then EFIKIND=mac; return 0; fi
  if is_pc_efi; then EFIKIND=pc; return 0; fi
  return 1
}
nvidia_ids() {   # device IDs of the NVIDIA cards on the PCI bus, upper-case
  ioreg -c IOPCIDevice -r -d 1 -l -w 0 2>/dev/null | awk '
    function flush() { if (v == "de100000" && d != "") print toupper(substr(d, 3, 2) substr(d, 1, 2)); v = ""; d = "" }
    /\+-o / { flush() }
    /"vendor-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); v = s }
    /"device-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); d = s }
    END { flush() }'
}
# >>> common.sh legacynv
# legacynv_pick <asked for: 1 or anything else> <NVIDIA device ids, four hex digits each...>: prints "legacy", or
# "standard: <why>". The Maxwell/Pascal collection is chosen only when the user asked for it, a Maxwell or Pascal card is
# present (device id 1340-1d7f, the bridge's own range), and no card the standard driver takes (1e00 and up) is in the
# machine too: the two resource managers are never put together. Kepler (below 1340) and Volta (1d80-1dff) never count.
legacynv_pick() {
  local opt=$1 id n lg="" std=""; shift
  for id in "$@"; do
    printf '%s' "$id" | grep -Eq '^[0-9A-Fa-f]{4}$' || continue
    n=$((16#$id))
    if [ "$n" -ge $((16#1340)) ] && [ "$n" -lt $((16#1d80)) ]; then lg=${lg:-$id}
    elif [ "$n" -ge $((16#1e00)) ]; then std=${std:-$id}; fi
  done
  if [ -z "$lg" ]; then echo "standard: no Maxwell or Pascal card"
  elif [ "$opt" != 1 ]; then echo "standard: the Maxwell/Pascal card $lg is here and its experimental driver was not asked for"
  elif [ -n "$std" ]; then echo "standard: the card $std that the standard driver takes is in this machine too, and the Maxwell/Pascal driver is never combined with it"
  else echo legacy; fi
}
# legacynv_ids: the device ids of the NVIDIA cards on the PCI bus, upper-case, one per line
legacynv_ids() {
  ioreg -c IOPCIDevice -r -d 1 -l -w 0 2>/dev/null | awk '
    function flush() { if (v == "de100000" && d != "") print toupper(substr(d, 3, 2) substr(d, 1, 2)); v = ""; d = "" }
    /\+-o / { flush() }
    /"vendor-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); v = s }
    /"device-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); d = s }
    END { flush() }'
}
# <<< common.sh legacynv
# >>> common.sh keplernv
# keplernv_pick <NVIDIA device ids, four hex digits each...>: prints "kepler" when Apple's own Kepler driver may have this
# machine's NVIDIA graphics, or "no: <why>". Kepler is device id 0fc0-103f, 1180-11ff or 1280-12bf: in the PCI ID
# Repository's list (upstream/Hardware-Sniffer/Scripts/datasets/pci.ids) every display id in those ranges is a GK chip
# and no other chip is, and the GK ids outside them are HDMI audio functions and engineering samples. Apple's driver
# matches every NVIDIA display device, so a newer card (1340 and up) beside it keeps its own route and the Kepler one is
# not taken. Older ids (Fermi and before) are not Kepler and count neither way.
keplernv_pick() {
  local id n kp="" nw=""
  for id in "$@"; do
    printf '%s' "$id" | grep -Eq '^[0-9A-Fa-f]{4}$' || continue
    n=$((16#$id))
    if { [ "$n" -ge $((16#0fc0)) ] && [ "$n" -le $((16#103f)) ]; } || { [ "$n" -ge $((16#1180)) ] && [ "$n" -le $((16#11ff)) ]; } \
       || { [ "$n" -ge $((16#1280)) ] && [ "$n" -le $((16#12bf)) ]; }; then kp=${kp:-$id}
    elif [ "$n" -ge $((16#1340)) ]; then nw=${nw:-$id}; fi
  done
  if [ -z "$kp" ]; then echo "no: no Kepler card"
  elif [ -n "$nw" ]; then echo "no: the newer NVIDIA card $nw is in this machine too and keeps its own route (Apple's Kepler driver would take every NVIDIA card)"
  else echo kepler; fi
}
# <<< common.sh keplernv
# prekepler_only <VVVV:DDDD display devices...>: prints the first NVIDIA display device id when every NVIDIA display device
# is older than Kepler (Tesla or Fermi: below 1340 and outside keplernv_pick's ranges); status 1 otherwise. No Metal
# driver exists for those cards from anyone. Display devices only, so a newer card's audio or USB function never counts.
prekepler_only() {
  local d id old=""
  for d in "$@"; do d=$(upper "$d"); case "$d" in 10DE:????) id=${d#10DE:};; *) continue;; esac
    printf '%s' "$id" | grep -Eq '^[0-9A-F]{4}$' || return 1
    [ $((16#$id)) -lt $((16#1340)) ] && [ "$(keplernv_pick "$id")" != kepler ] || return 1
    old=${old:-$id}
  done
  [ -n "$old" ] && echo "$old"
}
# intel_nometal VVVV:DDDD: Intel Ironlake or Sandy Bridge graphics (0042, 0046, 0100-012F; HD 2000/3000). Apple's last
# driver for them was OpenGL-only (macOS 10.13), so no Metal driver exists for them from anyone, and NMXGPU is kept off.
intel_nometal() { case "$(upper "$1")" in 8086:0042|8086:0046|8086:01[01]?|8086:012?) return 0;; esac; return 1; }
# nometal_only <VVVV:DDDD display devices...>: prints the first NVIDIA or Intel display device when every one of them is
# a chip no Metal driver exists for (prekepler_only, intel_nometal); status 1 otherwise. Other makers do not count.
nometal_only() {
  local d first=""
  for d in "$@"; do d=$(upper "$d")
    case "$d" in 10DE:*) prekepler_only "$d" >/dev/null || return 1;; 8086:*) intel_nometal "$d" || return 1;; *) continue;; esac
    first=${first:-$d}
  done
  [ -n "$first" ] && echo "$first"
}
prekepler_note() {
  local id d
  if id=$(prekepler_only $DISPLAYS); then
    note "NVIDIA card $id is older than Kepler (Tesla or Fermi) and no Metal driver exists for it: Liberator cannot accelerate it. A macOS 27 desktop without acceleration on the firmware's screen has started on one PC and has failed on a Mac, so it may not start here. Any other supported graphics chip in this machine is used"
  fi
  for d in $DISPLAYS; do intel_nometal "$d" || continue
    note "Intel graphics $(upper "${d#*:}") is Sandy Bridge or older (HD 2000/3000) and no Metal driver exists for it: Liberator cannot accelerate it. A macOS 27 desktop without acceleration on the firmware's screen has started on one PC and has failed on a Mac, so it may not start here. Any other supported graphics chip in this machine is used"
    break; done
}
# intel_all_nometal: this machine has Intel graphics and all of it is intel_nometal (DISPLAYS read first)
intel_all_nometal() {
  local d n=0
  for d in $DISPLAYS; do case "$(upper "$d")" in 8086:*) intel_nometal "$d" || return 1; n=1;; esac; done
  [ $n = 1 ]
}
# legacy_wanted: the user asked for the Maxwell/Pascal driver and this machine is one it is for (GPUS read first)
legacy_wanted() { [ "$LEGNV" = 1 ] && [ "$(legacynv_pick 1 $GPUS)" = legacy ]; }
# legacy_in_kit: the kit's NVIDIA driver package carries the Maxwell/Pascal collection ready made (MANIFEST-legacy and
# payload-legacy), or the bridge and the maker that build it on this machine (legacy/NVRMLegacy.kext, legacy-27.sh)
legacy_in_kit() { local d; d=$(kv driver.dir) || return 1; case "$d" in ''|*/*|.*) return 1;; esac
  { [ -f "$KIT/$d/MANIFEST-legacy" ] && [ -d "$KIT/$d/payload-legacy" ]; } \
    || { [ -d "$KIT/$d/legacy/NVRMLegacy.kext" ] && [ -f "$KIT/$d/legacy-27.sh" ] && [ ! -L "$KIT/$d/legacy-27.sh" ]; }; }
# legacy_prepare (finish, from macOS 26, after the macOS 27 kernel collections are this kit's): when the Maxwell/Pascal
# driver was asked for and this machine is one it is for, the package's maker downloads NVIDIA's web driver (checked
# against its pin), sets its OS lock to the macOS 27 build and links the collection with this macOS's kmutil, into a
# private copy of the driver package; the driver installer then runs from that copy (PAY), after a dry run of it
# passed. Any failure is one line and the standard driver is installed instead: GG_LEGACY_NVIDIA is taken back and the
# driver installer runs from the kit's own package, so macOS 27 never starts without a display driver.
legacy_off() { note "Maxwell/Pascal driver: $1. The standard driver is installed instead"; unset GG_LEGACY_NVIDIA; LEGNV=0; }
legacy_prepare() {
  local w out
  [ "$LEGNV" = 1 ] && [ "$dkey" = driver ] || return 0
  [ $GPUS_GIVEN = 1 ] || GPUS=$(nvidia_ids)
  legacy_wanted || { legacy_off "this machine is not one it is for ($(legacynv_pick 1 $GPUS | sed 's/^standard: //'))"; return 0; }
  if [ -f "$PAY/MANIFEST-legacy" ] && [ -d "$PAY/payload-legacy" ]; then ok "the kit carries the Maxwell/Pascal collection"; return 0; fi
  [ -f "$PAY/legacy-27.sh" ] && [ ! -L "$PAY/legacy-27.sh" ] && [ -d "$PAY/legacy/NVRMLegacy.kext" ] || { legacy_off "this kit carries no Maxwell/Pascal bridge"; return 0; }
  step "Making the Maxwell/Pascal collection for macOS 27 (downloads NVIDIA's web driver from NVIDIA, 64 MB)"
  w="$PRIV/legacy"; out="$w/driver"
  { rm -rf "$w" && mkdir -m 700 "$w"; } || { legacy_off "no private work folder"; return 0; }
  run_kit "$PAY/legacy-27.sh" --payload "$PAY" --system "$SYS" --out "$out"
  [ "$RC" = 0 ] && [ -f "$out/MANIFEST-legacy" ] && tree_trusted "$out" || { legacy_off "the collection could not be made"; rm -rf "$w"; return 0; }
  GG_EFIKIND=$(is_mac_efi && echo mac || echo pc) /bin/bash "$out/$inst" --payload "$out" --system "$SYS" --data "$DATA" --esp "$ROOT" --dry-run >/dev/null 2>&1 \
    || { legacy_off "the driver installer refused the collection that was made"; rm -rf "$w"; return 0; }
  PAY=$out
  ok "the Maxwell/Pascal collection is made; the driver is installed with it"
}
# Graphics other than NVIDIA. macOS 27 has no Intel-side graphics drivers of its own, so each chip needs a package
# in the kit, and there are two kinds: chips Apple's own drivers in this macOS run (every real Intel Mac that starts
# macOS 26 without added drivers, and the Radeon cards Apple shipped), and chips 1401's test drivers run on a PC
# (other Radeon cards, AMD and Intel processor graphics). Which chips Apple's drivers take is read from this
# macOS's own drivers, never from a list kept here: a list would go stale with the next macOS update.
display_ids() {  # VVVV:DDDD of every display-class PCI device (class 03), upper-case
  ioreg -r -c IOPCIDevice -l -w0 2>/dev/null | LC_ALL=C awk -F'<|>' '
    function out() { if (c == "03" && v != "" && d != "") print toupper(v ":" d) }
    /\+-o / { out(); c = ""; v = ""; d = "" }
    /"vendor-id" =/ { v = substr($2, 3, 2) substr($2, 1, 2) } /"device-id" =/ { d = substr($2, 3, 2) substr($2, 1, 2) }
    /"class-code" =/ { c = substr($2, 5, 2) }
    END { out() }' | sort -u
}
# AMD and Intel chips that an accelerator is running on in this macOS right now, whatever made the driver take them.
# Apple's driver lists do not name the chips a plug-in hands to Apple's drivers (NootedRed for Ryzen processor
# graphics, WhateverXe for Intel Xe), so by the lists alone such a machine read as a test-driver machine although
# its Tahoe is accelerated. A framebuffer alone does not count, and neither do NullMoth's own drivers.
accelerated_ids() {  # VVVV:DDDD, upper-case
  { if [ -n "$ACCELTREE" ]; then cat "$ACCELTREE"; else ioreg -r -c IOPCIDevice -l -w0 2>/dev/null; fi; } | LC_ALL=C awk '
    function out() { if (acc && c == "03" && (v == "1002" || v == "8086") && d != "") print toupper(v ":" d) }
    /\+-o / {
      if ($0 ~ /<class IOPCIDevice[,>]/) { out(); c = ""; v = ""; d = ""; acc = 0; self = 1; next }
      self = 0
      if ($0 ~ /<class [A-Za-z0-9_]*Accelerator[A-Za-z0-9_]*[,>]/ && $0 !~ /<class (NMX|NVAccel|NVRM|nv)/ && $0 ~ /registered, matched, active/) acc = 1
      next
    }
    self && /"vendor-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); v = substr(s, 3, 2) substr(s, 1, 2) }
    self && /"device-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); d = substr(s, 3, 2) substr(s, 1, 2) }
    self && /"class-code" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); c = substr(s, 5, 2) }
    END { out() }' | sort -u
}
apple_graphics_ids() {  # VVVV:DDDD of every AMD, Intel and older NVIDIA chip a graphics driver of this macOS matches
  local k
  # Older NVIDIA chips (Kepler: iMac14,x, MacBookPro11,3, GTX 600/700 cards) run on Tahoe only through Apple's macOS 11
  # NVIDIA kexts: put back by OpenCore Legacy Patcher's root patch (/System) or 1401's Kepler set (/Library). Those
  # match by chip architecture, not by PCI id (NVDAStartup takes every NVIDIA device, NVDAGK100Hal says NVArch GK100),
  # so Apple's Kepler HAL is listed as 10DE:GK100 and apple_runs reads it for Kepler ids.
  # 1401's Intel HD 4000 / Haswell / Broadwell set (package/inteligpu) puts Apple's macOS 12 accelerators in
  # /Library/Extensions, not /System: read there too, so a Tahoe that has the set installed but not yet running (no
  # restart since) still stages on the apple path. accelerated_ids catches it once Tahoe runs it.
  for k in "$DRVROOT"/System/Library/Extensions/AMD*.kext "$DRVROOT"/System/Library/Extensions/AppleIntel*Graphics*.kext \
           "$DRVROOT"/System/Library/Extensions/GeForce*.kext "$DRVROOT"/System/Library/Extensions/NVDA*.kext \
           "$DRVROOT"/Library/Extensions/GeForce*.kext "$DRVROOT"/Library/Extensions/NVDA*.kext \
           "$DRVROOT"/Library/Extensions/AppleIntel*Graphics*.kext; do
    [ -f "$k/Contents/Info.plist" ] && plutil -p "$k/Contents/Info.plist" 2>/dev/null
  done | grep -oE '0x[0-9A-Fa-f]{4}(1002|8086|10[dD][eE])' | awk '{ print toupper(substr($0, 7, 4) ":" substr($0, 3, 4)) }' | sort -u
  for k in "$DRVROOT"/System/Library/Extensions/NVDAGK100Hal.kext "$DRVROOT"/Library/Extensions/NVDAGK100Hal.kext; do
    [ "$(plutil -extract CFBundleIdentifier raw -o - "$k/Contents/Info.plist" 2>/dev/null)" = com.apple.nvidia.driver.NVDAGK100Hal ] \
      && { echo 10DE:GK100; break; }
  done
  return 0   # a machine without Apple's Kepler HAL is not a failure of the reader
}
# apple_runs VVVV:DDDD: a graphics driver of this macOS runs that chip (APPLEIDS and GPUS read first). A Kepler card
# counts when Apple's Kepler HAL is here and no newer NVIDIA card is in the machine (keplernv_pick).
apple_runs() {
  local ids; ids=$(printf '%s\n' $APPLEIDS | tr '[:lower:]' '[:upper:]')
  printf '%s\n' "$ids" | grep -qx "$1" && return 0
  case "$1" in 10DE:????) ;; *) return 1;; esac
  printf '%s\n' "$ids" | grep -qx 10DE:GK100 || return 1
  [ "$(keplernv_pick "${1#10DE:}")" = kepler ] && [ "$(keplernv_pick "${1#10DE:}" $GPUS)" = kepler ]
}
# kepler_hint: one line for a Kepler card that has no route here yet: Apple's Kepler drivers go into macOS 26 first
# (1401's older-card kit builds them from Apple's own installer), then macOS 27 carries them over on the apple path.
kepler_hint() {
  local g
  [ "$(keplernv_pick $GPUS)" = kepler ] || return 0
  for g in $GPUS; do [ "$(keplernv_pick "$g")" = kepler ] && break; done
  apple_runs "10DE:$(upper "$g")" && return 0
  note "NVIDIA card $(upper "$g") is a Kepler card (GTX 600/700, GT 710-730). macOS 27 runs it on Apple's own Kepler drivers carried over from macOS 26: in 1401, install the Kepler drivers under Older graphics card drivers, restart macOS 26, then run Golden Gate again"
}
# The ids Apple's macOS 12 HD 4000, Haswell and Broadwell accelerators match, which 1401's Intel set (package/inteligpu)
# installs in macOS 26; the same list as the Mac app's App.intelLegacyIds (tests/test_apple_graphics_ids_intel_set.py).
INTEL_SET_IDS="0152 0156 0162 0166 0412 0A26 0A2E 0D22 0D26 0BD1 0BD2 0BD3 1602 1606 160A 160B 160D 160E 1612 1616 161A 161B
 161D 161E 1622 1626 162A 162B 162D 162E 1632 1636 163A 163B 163D 163E"
# The Tiger Lake, Alder Lake and Raptor Lake ids b00t0x's WhateverXe selects a backend for: the same 60 as WhateverXe
# Graphics v0.4.6 tools/policy.json and p1401/intel_gpu.py WHATEVERXE_IDS (tests/test_xe_route_27.py keeps them equal).
# Rocket Lake (4C80 4C8A 4C8B 4C8C 4C90 4C9A) is not one: WhateverXe lists its display control as still to do.
XE_IDS="9A40 9A49 9A59 9A60 9A68 9A70 9A78 9AC0 9AC9 9AD9 9AF8 46D0 46D1 46D2
 46D3 46D4 4626 4628 462A 46A0 46A1 46A2 46A3 46A6 46A8 46AA 46B0 46B1
 46B2 46B3 46C0 46C1 46C2 46C3 A720 A7A0 A7A8 A7AA A7AB A721 A7A1 A7A9
 A7AC A7AD 4680 4682 4688 468A 468B 4690 4692 4693 A780 A781 A782 A783
 A788 A789 A78A A78B"
ROCKET_LAKE_IDS="4C80 4C8A 4C8B 4C8C 4C90 4C9A"
# intel_hint: one line saying which route an Intel chip got and, on the test path, how to get Apple's accelerated one.
# Ivy Bridge, Haswell and Broadwell are accelerated by Apple's macOS 12 drivers only once 1401's Intel set is in macOS 26.
# A Skylake chip (19xx) runs on Apple's Kaby Lake driver when macOS 26's startup files show it as a Kaby Lake chip
# (device-id 5916, as 1401's builds for macOS 13 and later write it); display_ids then reads 5916: the apple path.
intel_hint() {
  local d id inset xe
  for d in $DISPLAYS; do d=$(upper "$d"); case "$d" in 8086:????) id=${d#8086:};; *) continue;; esac
    case " $(echo $INTEL_SET_IDS) " in *" $id "*) inset=1;; *) inset=0;; esac
    case " $(echo $XE_IDS) " in *" $id "*) xe=1;; *) xe=0;; esac
    if apple_runs "$d"; then
      [ $xe = 0 ] || note "Intel graphics $id (Tiger Lake, Alder Lake or Raptor Lake Xe) runs on the WhateverXe graphics drivers in macOS 26, and macOS 27 carries them over with WhateverXe, which is expected to load on macOS 27 as it does in macOS 26. WhateverXe's author supports macOS 26.7 and not yet macOS 27, so this has not been seen to start on macOS 27"
      [ $inset = 0 ] || note "Intel graphics $id (Ivy Bridge, Haswell or Broadwell) runs on Apple's macOS 12 Intel drivers that 1401 installed in macOS 26, and macOS 27 carries them over"
      continue
    fi
    [ "$GFX" = test ] || continue
    if [ $xe = 1 ]; then
      note "Intel graphics $id (Tiger Lake, Alder Lake or Raptor Lake Xe) starts on macOS 27's test driver, which has not been seen to accelerate an Xe chip, so expect the firmware's display without acceleration. For an accelerated desktop, update macOS 26 to 26.7 or later, turn on Intel Xe graphics in the 1401 Mac app, restart macOS 26, then run Golden Gate again"
      continue
    fi
    case " $(echo $ROCKET_LAKE_IDS) " in *" $id "*)
      note "Intel graphics $id is a Rocket Lake chip: WhateverXe does not run it yet (its author lists Rocket Lake display control as still to do), so macOS 27 starts on the firmware's display without acceleration"
      continue;; esac
    if [ $inset = 1 ]; then
      note "Intel graphics $id (Ivy Bridge, Haswell or Broadwell) starts on macOS 27's test driver, which is not proven to accelerate it. For Apple's accelerated driver, install it in macOS 26 first: in 1401, Build and install under Older graphics card drivers (Intel HD 4000 - Iris Pro 6200), restart macOS 26, then run Golden Gate again"
    else case "$id" in
      19[0-3]?) note "Intel graphics $id is a Skylake chip (HD 510-580): macOS 27 starts it on the test driver, which is not proven to accelerate it. Apple's own Kaby Lake driver runs it when macOS 26's startup files show it as a Kaby Lake chip, as startup files built by 1401 do: build them with 1401, restart macOS 26, then run Golden Gate again";;
    esac; fi
  done
}
kit_carries() {  # $1 = nvidia, apple or test: does this kit carry macOS 27 graphics for that path
  local n i; n=$(kv graphics) || n=""
  # the kit's package for Apple's own drivers serves a real Mac (the whole Mac, from its own Tahoe) and a PC whose
  # Tahoe runs its built-in graphics on Apple's driver (that driver alone is carried over)
  case "$n" in ''|*[!0-9]*) [ "$1" = nvidia ]; return;; esac   # a kit that names none is an NVIDIA kit
  i=0; while [ "$i" -lt "$n" ]; do [ "$(kv graphics.$i)" = "$1" ] && return 0; i=$((i + 1)); done; return 1
}
kit_paths() { local n i out=""; n=$(kv graphics) || n=""; case "$n" in ''|*[!0-9]*) echo nvidia; return;; esac
  i=0; while [ "$i" -lt "$n" ]; do out="$out, $(kv graphics.$i)"; i=$((i + 1)); done; printf '%s' "${out#, }"; }
# ---- the kind of machine, for the model it presents as on macOS 27 ----
# laptop_or_not: LAPTOP becomes yes or no when nothing has set it: a laptop is a machine with a battery fitted.
laptop_or_not() {
  [ -n "$LAPTOP" ] || { if ioreg -rc AppleSmartBattery 2>/dev/null | grep -q '"BatteryInstalled" = Yes'; then LAPTOP=yes; else LAPTOP=no; fi; }
}
# gpu_kinds: HASDGPU and HASIGPU (0 or 1) from the display devices on the PCI bus. Every NVIDIA device is a graphics
# card and every Intel one is built-in graphics. An AMD device is told apart by its company, since its ID alone does
# not say: alone it is the processor's built-in graphics, and beside an Intel device or a second AMD one there is a card.
gpu_kinds() {
  local d nv=0 intel=0 amd=0
  [ $GPUS_GIVEN = 1 ] || GPUS=$(nvidia_ids)
  if [ $DISPLAYS_GIVEN = 0 ] && [ $GPUS_GIVEN = 0 ]; then DISPLAYS=$(display_ids); fi
  for d in $GPUS; do nv=1; done
  for d in $DISPLAYS; do
    case "$(upper "$d")" in 10DE:*) nv=1;; 8086:*) intel=1;; 1002:*) amd=$((amd + 1));; esac
  done
  HASDGPU=$nv; HASIGPU=$intel
  # shellcheck disable=SC2034 # assigned on purpose (a read field that is skipped, or a value kept for the log)
  [ $amd -eq 0 ] || HASIGPU=1
  if [ $amd -ge 2 ] || { [ $amd -eq 1 ] && [ $intel = 1 ]; }; then HASDGPU=1; fi
}
# identity_rule <laptop yes|no> <graphics card 0|1>: the kind of machine, one of the names in IDENTITY_TABLE (the
# builder's identity_rule gives the same answer). A desktop is a Mac Studio; a laptop with a card is a MacBook Pro
# whether or not it has built-in graphics too; a laptop with no card is a MacBook Air.
identity_rule() {
  [ "$1" = yes ] || { echo desktop; return 0; }
  if [ "$2" = 1 ]; then echo pro; else echo air; fi
}
identity_row() { local r; for r in $IDENTITY_TABLE; do case "$r" in "$1":*) echo "$r"; return 0;; esac; done; return 1; }   # $1 = kind
identity_row_of_model() {   # $1 = model
  local r m; for r in $IDENTITY_TABLE; do m=${r#*:}; [ "${m%%:*}" = "$1" ] && { echo "$r"; return 0; }; done; return 1
}

# carry_user_startup <config in use> <new OC folder>: what the user added to the macOS 27 startup files by hand, kept
# through a refresh. The new set is built from macOS 26's files plus the kit, so without this an update drops every
# kext the user enabled on macOS 27 only, and an identity the kit's table does not know (a hand-set model, serial and
# board) goes back to the kit's. Kept: each enabled Kernel.Add entry whose bundle the new set does not have, with its
# folder; and the whole PlatformInfo section when the model in use is not one of the table's. Prints what it kept.
carry_user_startup() {
  local old=$1 new=$2 oldk n i bp en m have tmp kept=0 model
  oldk=$(dirname "$old")/Kexts
  n=$(plutil -extract Kernel.Add raw -o - "$old" 2>/dev/null) || n=0
  i=0; while [ "$i" -lt "$n" ]; do
    bp=$(pex "Kernel.Add.$i.BundlePath" "$old"); en=$(pex "Kernel.Add.$i.Enabled" "$old")
    if [ "$en" = true ] && [ -n "$bp" ]; then
      m=$(plutil -extract Kernel.Add raw -o - "$new/config.plist" 2>/dev/null) || m=0
      have=0; local j=0; while [ "$j" -lt "$m" ]; do [ "$(pex "Kernel.Add.$j.BundlePath" "$new/config.plist")" = "$bp" ] && have=1; j=$((j + 1)); done
      if [ $have = 0 ] && [ -d "$oldk/${bp%%/*}" ]; then
        [ -d "$new/Kexts/${bp%%/*}" ] || cp -R "$oldk/${bp%%/*}" "$new/Kexts/" || return 1
        tmp=$(mktemp) || return 1
        plutil -extract "Kernel.Add.$i" xml1 -o "$tmp" "$old" && plutil -insert "Kernel.Add.$m" -xml "$(cat "$tmp")" "$new/config.plist" || { rm -f "$tmp"; return 1; }
        rm -f "$tmp"; kept=$((kept + 1)); note "kept the user's own kext: $bp"
      fi
    fi
    i=$((i + 1)); done
  model=$(pex PlatformInfo.Generic.SystemProductName "$old")
  if [ -n "$model" ] && ! identity_row_of_model "$model" >/dev/null; then
    tmp=$(mktemp) || return 1
    plutil -extract PlatformInfo xml1 -o "$tmp" "$old" && plutil -replace PlatformInfo -xml "$(cat "$tmp")" "$new/config.plist" || { rm -f "$tmp"; return 1; }
    rm -f "$tmp"; note "kept the user's own identity: $model"
  fi
  return 0
}

identity_name() {
  case "$1" in desktop) echo "Mac Studio";; air) echo "MacBook Air";; pro) echo "MacBook Pro";; esac
}
# board_of_model: the board ID paired with a model in IDENTITY_TABLE, or nothing. The macOS 27 system installer is
# given it as A2X_BOARD so it writes the matching board to the new system; a model this app does not set (a real Mac's
# own) has no row, so nothing is passed and the installer uses the kit's default board.
board_of_model() { local r; r=$(identity_row_of_model "$1") || return 0; r=${r#*:}; printf '%s' "${r#*:}"; }
chip_maker() { case "${1%%:*}" in 1002) echo AMD;; 8086) echo Intel;; 10DE) echo NVIDIA;; *) echo "${1%%:*}";; esac; }
bluetooth_ids() {  # VVVV-PPPP of USB devices in the wireless-controller class (224), which Bluetooth adapters use
  ioreg -p IOUSB -l -w 0 2>/dev/null | awk '
    function flush() { if (c == 224 && v != "") printf "%04X-%04X\n", v, p; v = ""; p = 0; c = -1 }
    /\+-o / { flush() }
    /"idVendor" = / { v = $NF + 0 } /"idProduct" = / { p = $NF + 0 } /"bDeviceClass" = / { c = $NF + 0 }
    END { flush() }'
}
# macOS 27 is offered for every card the driver takes: the same list the driver install for macOS 15 and 26 uses
# (nvidia_gsp_ids.json beside this script). The cards macOS 27 has actually been started on are fewer; they decide
# only what a passing check says, never whether it passes.
card_supported() {  # $1 = device ID
  local id; id=$(upper "$1")
  printf '%s' "$id" | grep -Eq '^[0-9A-F]{4}$' || return 1
  plutil -extract "ids.$id" raw -o - "$HERE/nvidia_gsp_ids.json" >/dev/null 2>&1
}
card_tried() {      # $1 = device ID: the kit's own list when it carries one, else the cards this app records as tried
  local id n i; id=$(upper "$1")
  if n=$(kv gpu_ids) && [ -n "$n" ] && [ "$n" != 0 ]; then
    i=0; while [ "$i" -lt "$n" ]; do [ "$(upper "$(kv gpu_ids.$i)")" = "$id" ] && return 0; i=$((i + 1)); done; return 1
  fi
  n=$(pex tested "$HERE/nvidia_gsp_ids.json") || return 1
  case "$n" in ''|*[!0-9]*) return 1;; esac
  i=0; while [ "$i" -lt "$n" ]; do [ "$(upper "$(pex "tested.$i" "$HERE/nvidia_gsp_ids.json")")" = "$id" ] && return 0; i=$((i + 1)); done
  return 1
}
card_name() { printf '%s' "$1" | grep -Eq '^[0-9A-F]{4}$' && pex "ids.$1" "$HERE/nvidia_gsp_ids.json"; }
cards_tried() {    # the cards macOS 27 has been started on, by name
  local n i id out=""
  if n=$(kv gpu_ids) && [ -n "$n" ] && [ "$n" != 0 ]; then
    i=0; while [ "$i" -lt "$n" ]; do id=$(upper "$(kv gpu_ids.$i)"); out="$out, $(card_name "$id" || echo "NVIDIA card") ($id)"; i=$((i + 1)); done
  else
    n=$(pex tested "$HERE/nvidia_gsp_ids.json"); i=0
    while [ "$i" -lt "${n:-0}" ]; do id=$(upper "$(pex "tested.$i" "$HERE/nvidia_gsp_ids.json")"); out="$out, $(card_name "$id" || echo "NVIDIA card") ($id)"; i=$((i + 1)); done
  fi
  printf '%s' "${out#, }"
}
stage_need_kb() {  # the copy of EFI/OC and the kit's kexts. The packages stay in the kit and need no room here.
  echo $(( $(du -sk "$EFI/OC" | awk '{print $1}') + $(du -sk "$KIT/Kexts" | awk '{print $1}') + ESP_MARGIN_KB ))
}
free_kb() { df -k "$1" 2>/dev/null | awk 'NR==2 {print $4}'; }
# Room on the startup partition. It is a small partition (100 or 200 MB on most PCs), and what users read as "disk
# space" in the first reports was this. OpenCore writes a start-up log there on every start when its logging is on,
# a quarter of a megabyte each; one test machine held 182 of them. Those are the one thing there that is safe to
# remove without asking: the three newest are kept for a report, the rest go when staging needs the room.
esp_free_kb() { case "$ESPFREE" in ''|*[!0-9]*) free_kb "$ROOT";; *) echo "$ESPFREE";; esac; }   # --esp-free-kb: a test's stand-in
esp_old_logs() {   # every OpenCore start-up log but the three newest; the names carry the date, so they sort by age
  local all n
  # shellcheck disable=SC2010 # these names are our own fixed file names, never user input
  all=$(ls -1 "$ROOT" 2>/dev/null | grep -E '^opencore-[0-9]{4}-[0-9]{2}-[0-9]{2}-[0-9]{6}\.txt$' | sort)
  n=$(printf '%s\n' "$all" | grep -c .); [ "$n" -gt 3 ] || return 0
  printf '%s\n' "$all" | head -n $((n - 3))
}
esp_old_logs_kb() { local f t=0; while IFS= read -r f; do [ -n "$f" ] && [ -f "$ROOT/$f" ] && [ ! -L "$ROOT/$f" ] && t=$((t + $(du -k "$ROOT/$f" | awk '{print $1}'))); done <<EOT
$(esp_old_logs)
EOT
  echo "$t"; }
esp_remove_old_logs() { local f; while IFS= read -r f; do [ -n "$f" ] && [ -f "$ROOT/$f" ] && [ ! -L "$ROOT/$f" ] && rm -f "$ROOT/$f"; done <<EOT
$(esp_old_logs)
EOT
}
# The other thing that fills it is our own: every refresh keeps the startup files it replaced as
# EFI/NullMoth-backups/OC-<date> (the two newest, about 37 MB each). After two updates a 200 MB partition that also
# holds EFI/OC and EFI/OC-26 is full, and the third update stopped for room (measured: 45 MB free, 63 MB needed).
# They are not removed: oldest first, each is copied to this macOS's own disk (ESPBACKUP), the copy is compared file
# by file (name and size; the "._" files FAT keeps for extended attributes are left out, the copy folds them in), and
# only then is it taken off the partition. Stops at the first one that does not copy whole, which stays where it is.
ESPBACKUP=${ESPBACKUP_GIVEN:-/Library/NullMoth/backups/esp}   # --esp-backup: a test's stand-in
esp_listing() { ( cd "$1" 2>/dev/null && find . -type f ! -name '._*' -exec stat -f '%z %N' {} + | sort ); }
esp_backups_kb() {     # KB of earlier startup-file backups esp_move_backups could move off the startup partition
  local b all=0
  for b in "$EFI"/NullMoth-backups/OC-*; do [ -d "$b" ] && [ ! -L "$b" ] && all=$((all + $(du -sk "$b" | awk '{print $1}'))); done
  echo "$all"
}
esp_move_backups() {   # $1 = KB wanted free; prints the KB moved
  local need=$1 moved=0 b n kb fr all=0
  [ -n "$ESPBACKUP" ] && [ ! -L "$ESPBACKUP" ] || { echo 0; return 0; }
  # when moving every one of them would still not make the room, none is moved: the step stops with nothing changed
  for b in "$EFI"/NullMoth-backups/OC-*; do [ -d "$b" ] && [ ! -L "$b" ] && all=$((all + $(du -sk "$b" | awk '{print $1}'))); done
  fr=$(esp_free_kb); [ $(( ${fr:-0} + all )) -ge "$need" ] || { echo 0; return 0; }
  while IFS= read -r b; do
    [ -n "$b" ] && [ -d "$b" ] && [ ! -L "$b" ] || continue
    fr=$(esp_free_kb); case "$ESPFREE" in ''|*[!0-9]*) ;; *) fr=$((fr + moved));; esac
    [ "${fr:-0}" -ge "$need" ] && break
    n=${b##*/}; kb=$(du -sk "$b" | awk '{print $1}')
    mkdir -p "$ESPBACKUP" && chmod 755 "$ESPBACKUP" || break
    [ ! -e "$ESPBACKUP/$n" ] || break
    cp -R "$b" "$ESPBACKUP/$n" 2>/dev/null || { rm -rf "${ESPBACKUP:?}/$n"; break; }
    [ "$(esp_listing "$b")" = "$(esp_listing "$ESPBACKUP/$n")" ] || { rm -rf "${ESPBACKUP:?}/$n"; break; }
    rm -rf "$b" || break
    moved=$((moved + kb))
  done <<EOT
$(ls -1d "$EFI"/NullMoth-backups/OC-* 2>/dev/null | sort)
EOT
  echo "$moved"
}
laydown_or_stop() {    # the kit's lay-down script, in its private copy: LDIR/linst
  local d; d=$(kv laydown.dir); linst=$(kv laydown.installer)
  case "$d" in ''|*/*|.*) stop "the v3 kit carries no lay-down step. Nothing was changed";; esac
  case "$linst" in ''|*/*|.*) stop "the v3 kit carries no lay-down step. Nothing was changed";; esac
  LDIR="$KIT/$d"
  [ -d "$LDIR" ] && [ ! -L "$LDIR" ] && [ -f "$LDIR/$linst" ] && [ ! -L "$LDIR/$linst" ] || stop "the v3 kit carries no lay-down step. Nothing was changed"
}
# Golden Gate starts from either macOS the driver supports: 15 or 26. No point release of them is refused by its
# number; a step that cannot do its job on the running system says so through system_stop.
from_ok() { [ -n "$MAJOR" ] || { MAJOR=$(sw_vers -productVersion 2>/dev/null); MAJOR=${MAJOR%%.*}; }; case "$MAJOR" in 15|26) return 0;; esac; return 1; }
from_26_or_stop() {    # $1 = what is being done
  from_ok || stop "$1 from macOS 15 or 26; this Mac runs macOS ${MAJOR:-?}. Nothing was changed"
}
# What the user reads when the running macOS cannot do a step's job: a system tool is missing or answers differently,
# or a kit script refused for a reason tied to the running system (it exits 3 and prints the reason after "SYSTEM: ").
os_version() { local v; v=$(sw_vers -productVersion 2>/dev/null); echo "${v:-${MAJOR:-?}}"; }
system_stop() {
  # A Mac that is already on 26.7.1 is not told to update to it: there the reason is ours to look at.
  if [ "$(os_version)" = 26.7.1 ]; then stop "This Mac's macOS 26.7.1 cannot prepare macOS 27. Reason: $1. Press Send logs so we can look at it. Nothing was changed"; fi
  stop "This Mac's macOS $(os_version) cannot prepare macOS 27. Update to macOS 26.7.1, then run Golden Gate again. Reason: $1. Nothing was changed"
}
# Only the two apply programs can use parallel transfers. They still run the
# pinned script and its own size, checksum, and progress checks.
run_kit_program() {
  local script=$1 helper="$HERE/nullmoth-download.sh"
  if [ -r "$helper" ] && [ "${!#}" = --apply ]; then
    case "${script##*/}" in
      lay-down-27.sh|make-kernel-collections.sh)
        shift
        /bin/bash -c '. "$1" || exit 1; nm_enable_kit_downloads; shift; . "$0"' "$script" "$helper" "$@"
        return $?;;
    esac
  fi
  /bin/bash "$@"
}
# run_kit <script> <args...>: runs a kit script, showing its lines; RC is its exit code and SYSWHY its "SYSTEM: " reason
run_kit() {
  local t="$PRIV/last-run.txt"
  run_kit_program "$@" 2>&1 | tee "$t"; RC=${PIPESTATUS[0]}
  SYSWHY=$(sed -n 's/^SYSTEM: //p' "$t" 2>/dev/null | tail -n 1); rm -f "$t"
  [ "$RC" != 3 ] || [ -n "$SYSWHY" ] || SYSWHY="a step of the kit cannot run on this macOS"
}
# system_probe: sets WHY and fails when the running macOS lacks something the later steps need. Nothing is changed.
system_probe() {
  local t p
  for t in usr/bin/bspatch usr/bin/aea usr/bin/hdiutil usr/sbin/pkgutil usr/sbin/diskutil usr/bin/plutil usr/bin/shasum usr/bin/curl; do
    p="${TOOLS:+$TOOLS}/$t"; [ -x "$p" ] || { WHY="the system tool ${t##*/} is missing"; return 1; }
  done
  # pkgutil does not list --expand-full in its usage text, so the option is tried: on a package that is not there a
  # pkgutil that knows the option says it could not open the package, and one that does not says the option is unknown.
  if "${TOOLS:+$TOOLS}/usr/sbin/pkgutil" --expand-full /nonexistent-package /nonexistent-folder 2>&1 | grep -q -i -E 'unrecognized option|illegal option|invalid option'; then
    WHY="pkgutil on this macOS cannot open a package in full (--expand-full)"; return 1
  fi
  "${TOOLS:+$TOOLS}/usr/sbin/diskutil" apfs addVolume 2>&1 | grep -qE -- '-group(With|\[With\])' || { WHY="diskutil on this macOS cannot add a volume to a volume group (-groupWith)"; return 1; }
  [ "$(printf '{"a":"b"}' | "${TOOLS:+$TOOLS}/usr/bin/plutil" -extract a raw -o - - 2>/dev/null)" = b ] || { WHY="plutil on this macOS cannot read one value (-extract ... raw)"; return 1; }
  return 0
}
# --- the macOS 27 this app laid down: found by what was recorded, never by looking at what is mounted ---
# A volume that merely says it is macOS 27 (a mounted disk image, a volume someone attached) must never be handed to
# the installers, read, or written to as root. When the install step lays macOS 27 down it records the two new
# volumes' identifiers; every later step asks diskutil where those two are, and takes them only when both are APFS
# volumes in the same container as the running system and both are mounted. Anything else is a refusal with WHY set.
GGDIR="${STEPLOG%/*}"                       # the records are kept beside the step log, in a folder only root can write
# What is kept between tries so that a second try does not download again: Apple's restore image and the Kernel Debug
# Kit in the lay-down's folder, and the kernel collections made from the kit. Both folders belong to root and nobody
# else can write them; every kept file is checked against its known checksum again before it is used (the lay-down
# and the collections maker do that), so a kept file saves the download and nothing else.
dl_bytes() {     # the bytes of the plain files in the two folders; links are never followed
  local d s t=0
  for d in "$LAYWORK" "$KCWORK"; do
    [ -d "$d" ] && [ ! -L "$d" ] || continue
    while IFS= read -r s; do case "$s" in ''|*[!0-9]*) ;; *) t=$((t + s));; esac; done <<EOF
$(find "$d" -type f -exec stat -f %z {} + 2>/dev/null)
EOF
  done
  echo "$t"
}
# The app's page runs as the user and cannot look into those folders, so the figure it shows is written beside the
# step log, readable by everyone. It is only ever shown; nothing is decided from it.
dl_record() {
  [ -d "$GGDIR" ] || mkdir -p "$GGDIR" 2>/dev/null || return 0
  printf 'bytes %s\n' "$(dl_bytes)" > "$GGDIR/downloads.tmp" 2>/dev/null && chmod 644 "$GGDIR/downloads.tmp" 2>/dev/null \
    && mv -f "$GGDIR/downloads.tmp" "$GGDIR/downloads" 2>/dev/null
  return 0
}
gb1() { awk -v b="$1" 'BEGIN { printf "%.1f", b / 1073741824 }'; }     # bytes as GB with one decimal
vfield() { local v; v=$(printf '%s' "$1" | plutil -extract "$2" raw -o - - 2>/dev/null) || return 1; printf '%s' "$v"; }
mac27_volumes() {
  local rec="$GGDIR/macos27-volumes" su du here si di
  SYS=""; DATA=""; WHY=""; SYSID=""; DATAID=""
  chain_trusted "$GGDIR" || { WHY="the folder of Golden Gate's records ($GGDIR) is not one only root can write"; return 1; }
  [ -f "$rec" ] && [ ! -L "$rec" ] || { WHY="no macOS 27 has been laid down by this app on this Mac (there is no record of its volumes)"; return 1; }
  su=$(sed -n 's/^system //p' "$rec" | head -n 1); du=$(sed -n 's/^data //p' "$rec" | head -n 1)
  printf '%s\n%s\n' "$su" "$du" | grep -Ev '^[0-9A-Fa-f]{8}(-[0-9A-Fa-f]{4}){3}-[0-9A-Fa-f]{12}$' >/dev/null && { WHY="the record of the macOS 27 volumes is not one this app wrote"; return 1; }
  here=$(vfield "$("$DISKUTIL" info -plist / 2>/dev/null)" APFSContainerReference)
  [ -n "$here" ] || { WHY="the disk this macOS runs from could not be read"; return 1; }
  si=$("$DISKUTIL" info -plist "$su" 2>/dev/null); di=$("$DISKUTIL" info -plist "$du" 2>/dev/null)
  [ -n "$si" ] && [ -n "$di" ] || { WHY="the macOS 27 volumes this app laid down are no longer on this Mac"; return 1; }
  [ "$(vfield "$si" FilesystemType)" = apfs ] && [ "$(vfield "$di" FilesystemType)" = apfs ] \
    && [ "$(vfield "$si" APFSContainerReference)" = "$here" ] && [ "$(vfield "$di" APFSContainerReference)" = "$here" ] \
    || { WHY="the recorded macOS 27 volumes are not APFS volumes on the disk this macOS runs from"; return 1; }
  SYS=$(vfield "$si" MountPoint); DATA=$(vfield "$di" MountPoint); SYSID=$su; DATAID=$du
  # The lay-down step leaves both volumes unmounted. A step that works on them (asked with "mount") mounts the two
  # recorded volumes itself; a step that only reports does not change what is mounted.
  if [ "${1:-}" = mount ] && { [ -z "$SYS" ] || [ -z "$DATA" ]; }; then
    [ -n "$SYS" ] || "$DISKUTIL" mount "$su" >/dev/null 2>&1
    [ -n "$DATA" ] || "$DISKUTIL" mount "$du" >/dev/null 2>&1
    si=$("$DISKUTIL" info -plist "$su" 2>/dev/null); di=$("$DISKUTIL" info -plist "$du" 2>/dev/null)
    SYS=$(vfield "$si" MountPoint); DATA=$(vfield "$di" MountPoint)
  fi
  [ -n "$SYS" ] && [ -d "$SYS/System/Library/CoreServices" ] || { WHY="the macOS 27 volume is not mounted (mount it in Disk Utility)"; SYS=""; DATA=""; return 1; }
  [ -n "$DATA" ] && [ -d "$DATA" ] && [ "$DATA" != "$SYS" ] || { WHY="the macOS 27 data volume is not mounted (mount it in Disk Utility)"; SYS=""; DATA=""; return 1; }
  return 0
}
# mac27_laid_down: yes when the volumes this app recorded are there and hold macOS 27, the same test the "laid" step
# makes. It is asked from preflight, which only reports, so a volume it had to mount to read the version is unmounted
# again afterwards and the Mac is left as it was found.
mac27_laid_down() {
  local pre_s="" pre_d="" ver id
  if ! mac27_volumes; then
    [ -n "$SYSID" ] && [ -n "$DATAID" ] || return 1
    pre_s=$(vfield "$("$DISKUTIL" info -plist "$SYSID" 2>/dev/null)" MountPoint)
    pre_d=$(vfield "$("$DISKUTIL" info -plist "$DATAID" 2>/dev/null)" MountPoint)
    if mac27_volumes mount; then
      ver=$(pex ProductVersion "$SYS/System/Library/CoreServices/SystemVersion.plist")
    fi
    for id in $([ -n "$pre_s" ] || echo "$SYSID") $([ -n "$pre_d" ] || echo "$DATAID"); do
      "$DISKUTIL" unmount "$id" >/dev/null 2>&1
    done
  else
    ver=$(pex ProductVersion "$SYS/System/Library/CoreServices/SystemVersion.plist")
  fi
  case "$ver" in 27.*) return 0;; esac
  return 1
}
# kc_refresh: the Intel kernel collections on an already laid-down macOS 27 are the ones THIS kit's maker pins. The
# lay-down places them only on a first install, so an update kept the old ones while the driver installer put on this
# kit's auxiliary collection, which is linked against this kit's boot collection: macOS 27 then refused the driver
# ("auxkcload: aux KC _BootKCID ... != booted KC", no NVIDIA display; a user's code report, Beta 3 -> 4). When
# they differ the maker runs (dry run, then real) into the root-only work folder and both files are placed on the
# system volume and in its Preboot group folder, where the lay-down puts them, each copy compared byte for byte.
kc_pin() { local LDIR=$KC_LDIR; sed -n "s/^[a-z]* [0-9]* [0-9a-f]* [0-9]* \([0-9a-f]\{64\}\) $1\"\{0,1\}$/\1/p; s/^KINDS=\"[a-z]* [0-9]* [0-9a-f]* [0-9]* \([0-9a-f]\{64\}\) $1$/\1/p" "$LDIR/make-kernel-collections.sh" | head -n 1; }
# On an AMD processor every kernel patch that covers macOS 26 is there because the kernel does not start without it, so
# one left behind at macOS 26 is how a PC reaches EXITBS:START and stops with no sign of why. Two machines (a 7800X3D and
# a 5700X, issues #39 and #63) started only after raising those caps by hand. The kit raises the cap of a patch it has
# checked against this macOS 27 kernel; anything else stops the staging rather than hand over a PC that cannot start.
# Reads PATCH_OFF, PATCH_OFF_NAMES and PATCH_BUILD; sets WHY through bad().
# What an AMD processor is told about a kernel patch left at macOS 26. Staging goes on - that is the contract the
# result's own lines and mac/tools/test_golden_gate.py describe, and a patch the kit has not judged is not a reason to
# refuse a machine that may well start - but the warning names them and says what to do, because a machine that stops
# at EXITBS:START used to say nothing at all (issues 39, 63, 47, 23). Raising their limit by hand is NOT advised: one
# of the patches the kit rules out would change unrelated code on macOS 27.
patches_left_warning() {
  [ "${PATCH_OFF:-0}" = 0 ] && return 0
  note "macOS 27 may not start on this AMD processor: $PATCH_OFF kernel patch(es) that macOS 26 uses are not checked\
 against macOS 27 and stay off there$([ -z "${PATCH_BUILD:-}" ] || echo " (this volume is build $PATCH_BUILD, which the\
 kit's patches were not checked against)") - $PATCH_OFF_NAMES. Do not raise their limit by hand: one of the patches the\
 kit leaves out changes unrelated code on macOS 27. If macOS 27 does not reach the desktop, start macOS 26 and send the\
 logs with this message"
  return 0
}
# The macOS 27 build the kit was made against. The kernel patches the kit carries were checked against that build's
# kernel; on another build the same bytes can sit in other code, so the check does not speak for it.
kit_build27() {
  local d
  d=$(kv laydown.dir); case "$d" in ''|*/*|.*) return 0;; esac
  sed -n 's/^BUILD=\([0-9A-Za-z]\{1,12\}\)$/\1/p' "$KIT/$d/make-kernel-collections.sh" 2>/dev/null | head -n 1
}
kc_refresh() {
  local d k want have stale="" grp prev pmp mounted="" g KM
  # finish does not look up the lay-down step; the maker lives in its folder. A kit without one has nothing to refresh.
  d=$(kv laydown.dir); case "$d" in ''|*/*|.*) return 0;; esac
  KC_LDIR="$KIT/$d"; KM="$KC_LDIR/make-kernel-collections.sh"
  [ -d "$KC_LDIR" ] && [ ! -L "$KC_LDIR" ] && [ -f "$KM" ] && [ ! -L "$KM" ] || return 0
  for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do
    want=$(kc_pin "$k"); printf '%s' "$want" | grep -Eq '^[0-9a-f]{64}$' || { WHY="the kit's collections maker pins no checksum for $k"; return 1; }
    have=$(shasum -a 256 "$SYS/System/Library/KernelCollections/$k" 2>/dev/null | cut -c1-64)
    [ "$have" = "$want" ] || stale="$stale $k"
  done
  [ -n "$stale" ] || { ok "the macOS 27 kernel collections are this kit's"; return 0; }
  step "The macOS 27 kernel collections are not this kit's ($stale): making and placing this kit's"
  { [ -d "$KCWORK" ] || { mkdir -p "$KCWORK" 2>/dev/null && chmod 755 "$KCWORK"; }; } && kc_folder_trusted || { WHY="the folder for the kernel collections ($KCWORK) is not one only root can write"; return 1; }
  tree_trusted "$KIT" || { WHY="the private copy of the v3 kit changed"; return 1; }
  run_kit "$KM" --out "$KCWORK" --dry-run; [ "$RC" = 0 ] || { WHY="the kernel collections maker refused its dry run"; return 1; }
  run_kit "$KM" --out "$KCWORK" --apply; [ "$RC" = 0 ] || { WHY="the kernel collections could not be made"; return 1; }
  for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do
    [ -f "$KCWORK/$k" ] && [ ! -L "$KCWORK/$k" ] && [ "$(shasum -a 256 "$KCWORK/$k" | cut -c1-64)" = "$(kc_pin "$k")" ] || { WHY="the maker left no $k with the pinned checksum"; return 1; }
  done
  grp=$(vfield "$("$DISKUTIL" info -plist "$SYSID" 2>/dev/null)" APFSVolumeGroupID)
  printf '%s' "$grp" | grep -Eq '^[0-9A-Fa-f-]{36}$' || { WHY="the macOS 27 volume's group could not be read"; return 1; }
  prev=$("$DISKUTIL" apfs list "$(vfield "$("$DISKUTIL" info -plist "$SYSID" 2>/dev/null)" APFSContainerReference)" 2>/dev/null \
    | awk '/APFS Volume Disk \(Role\)/ && /\(Preboot\)/ {for (i=1;i<=NF;i++) if ($i ~ /^disk[0-9]+s[0-9]+$/) {print $i; exit}}')
  [ -n "$prev" ] || { WHY="the macOS 27 container has no Preboot volume"; return 1; }
  pmp=$(vfield "$("$DISKUTIL" info -plist "$prev" 2>/dev/null)" MountPoint)
  if [ -z "$pmp" ]; then pmp=$(mktemp -d /private/var/tmp/gg-preboot.XXXXXX) && mount -t apfs -o nobrowse "/dev/$prev" "$pmp" || { [ -z "$pmp" ] || rmdir "$pmp"; WHY="could not mount Preboot ($prev)"; return 1; }; mounted=$pmp; fi
  g="$pmp/$grp/boot/System/Library/KernelCollections"
  [ -d "$g" ] && [ ! -L "$g" ] && [ ! -L "$pmp/$grp" ] || { [ -z "$mounted" ] || { umount "$mounted"; rmdir "$mounted"; }; WHY="Preboot has no boot folder for the macOS 27 group $grp"; return 1; }
  for k in BootKernelExtensions.kc SystemKernelExtensions.kc; do
    [ ! -L "$SYS/System/Library/KernelCollections/$k" ] && [ ! -L "$g/$k" ] || { [ -z "$mounted" ] || { umount "$mounted"; rmdir "$mounted"; }; WHY="a kernel collection on macOS 27 is a symbolic link"; return 1; }
    # The system volume is mounted read-only, and nothing here made it writable: "could not place
    # BootKernelExtensions.kc on macOS 27" six times in the field. install-apple.sh does this first for the same volume.
    /sbin/mount -uw "$SYS" 2>/dev/null
    cp -p "$KCWORK/$k" "$SYS/System/Library/KernelCollections/$k.new" && mv -f "$SYS/System/Library/KernelCollections/$k.new" "$SYS/System/Library/KernelCollections/$k" \
      && cmp -s "$KCWORK/$k" "$SYS/System/Library/KernelCollections/$k" \
      && cp -p "$KCWORK/$k" "$g/$k.new" && mv -f "$g/$k.new" "$g/$k" && cmp -s "$KCWORK/$k" "$g/$k" \
      || { [ -z "$mounted" ] || { umount "$mounted"; rmdir "$mounted"; }; WHY="could not place $k on macOS 27"; return 1; }
  done
  [ -z "$mounted" ] || { umount "$mounted"; rmdir "$mounted"; }   # rmdir removes only the empty mount folder
  ok "this kit's kernel collections are on macOS 27 and its Preboot folder"
}
# The two macOS 27 volumes must keep file owners. A volume can be mounted with owners ignored (macOS does that to a
# volume it treats as external, and remembers the choice per volume): every file then reads back as owner 99, the
# change of owner reports success and does nothing, and the kernel refuses a shared cache that is not root's. The
# first PC this happened on stopped in the middle of the system package. So owners are switched on here, before
# anything is written, and the answer is read back.
owners_or_stop() {
  local id name
  for id in "$SYSID" "$DATAID"; do
    [ "$(vfield "$("$DISKUTIL" info -plist "$id" 2>/dev/null)" GlobalPermissionsEnabled)" = false ] || continue
    name=$(vfield "$("$DISKUTIL" info -plist "$id" 2>/dev/null)" MountPoint)
    "$DISKUTIL" enableOwnership "$id" >/dev/null 2>&1
    [ "$(vfield "$("$DISKUTIL" info -plist "$id" 2>/dev/null)" GlobalPermissionsEnabled)" != false ] \
      || stop "the macOS 27 volume at $name ignores file owners and that could not be changed. In Terminal run: sudo diskutil enableOwnership \"$name\" - then run this step again. Nothing was changed"
    note "file owners were switched off on $name; they are on now"
  done
}
# put_on_data <file> <path below the data volume>: a root write onto the new data volume. No part of the path may be
# a symbolic link (a link there would send the write anywhere), folders are made root-owned 0755, and the file is
# written under a fresh name in its folder and renamed into place.
put_on_data() {
  local src=$1 rel=$2 dir cur part tmp
  [ -n "$DATA" ] && [ -d "$DATA" ] && [ ! -L "$DATA" ] || return 1
  dir=${rel%/*}; cur=$DATA
  local IFS=/
  for part in $dir; do [ -n "$part" ] || continue
    cur="$cur/$part"
    [ ! -L "$cur" ] || return 1
    if [ ! -e "$cur" ]; then mkdir "$cur" && chmod 755 "$cur" || return 1; fi
    [ -d "$cur" ] || return 1
  done
  unset IFS
  [ ! -L "$DATA/$rel" ] || return 1
  tmp=$(mktemp "$cur/.gg.XXXXXX") || return 1
  cat "$src" > "$tmp" && chmod 644 "$tmp" && mv -f "$tmp" "$DATA/$rel" || { rm -f "$tmp"; return 1; }
}
# kc_folder_trusted: the folder the kernel collections are kept in belongs to root all the way up, and holds no link
kc_folder_trusted() { [ -d "$KCWORK" ] && [ ! -L "$KCWORK" ] && chain_trusted "$KCWORK" && tree_trusted "$KCWORK"; }
kc_sums() { ( cd "$KCWORK" 2>/dev/null && shasum -a 256 BootKernelExtensions.kc SystemKernelExtensions.kc 2>/dev/null ); }
packages_or_stop() {   # the kit's two packages, in its private copy: PAY/inst the driver's, SPAY/sinst the system's
  # the graphics package follows the graphics this machine starts on: the NVIDIA driver's, or the one the kit
  # carries for Apple's own AMD and Intel drivers (driver_apple) or for the test drivers (driver_test)
  dkey=driver; stage_path
  case "$GFX" in apple|test) khas "driver_$GFX.dir" || stop "the v3 kit carries no macOS 27 graphics package for this Mac's graphics ($GFX). Nothing was changed"; dkey="driver_$GFX";; esac
  [ "$GFX" = apple ] && rdna4_here && dkey=driver_rdna4   # the RX 9000 package runs the Apple-path installer itself
  [ "$GFX" = apple ] && ! rdna4_here && arc_here && dkey=driver_arcxe   # so does the Arc package (an RX 9000 card wins a Mac with both)
  ddir=$(kv $dkey.dir); inst=$(kv $dkey.installer)
  case "$ddir" in ''|*/*|.*) stop "the v3 kit carries no driver package. Nothing was changed";; esac
  case "$inst" in ''|*/*|.*) stop "the v3 kit carries no driver package. Nothing was changed";; esac
  PAY="$KIT/$ddir"
  [ -d "$PAY" ] && [ ! -L "$PAY" ] && [ -f "$PAY/$inst" ] && [ ! -L "$PAY/$inst" ] || stop "the v3 kit carries no driver package. Nothing was changed"
  # the Maxwell/Pascal choice reaches the NVIDIA driver's installer only, through its environment (GG_LEGACY_NVIDIA=1, as
  # GG_EFIKIND): the other packages' installers never see it
  if [ "$LEGNV" = 1 ] && [ "$dkey" = driver ]; then export GG_LEGACY_NVIDIA=1; else unset GG_LEGACY_NVIDIA; fi
  sdir=$(kv system.dir); sinst=$(kv system.installer)
  case "$sdir" in ''|*/*|.*) stop "the v3 kit carries no system package. Nothing was changed";; esac
  case "$sinst" in ''|*/*|.*) stop "the v3 kit carries no system package. Nothing was changed";; esac
  SPAY="$KIT/$sdir"
  [ -d "$SPAY" ] && [ ! -L "$SPAY" ] && [ -f "$SPAY/$sinst" ] && [ ! -L "$SPAY/$sinst" ] || stop "the v3 kit carries no system package. Nothing was changed"
}
# driver_dry_or_stop: the driver package's dry run, through $1 (a function that runs the installer with the arguments it
# is given). The package for Apple's drivers ends a dry run with code 3 when this machine's drivers do not link against
# macOS 27.2. A PC whose kit carries the test graphics drivers then takes those, and its staged startup files are made
# again for them the way the stage step makes them (their take-the-screen arguments are only staged for the test path).
# That is done only by finish on staged files, from macOS 26: files in use, or macOS 27 itself, are not renewed for
# these graphics here, so there it stops before anything is installed. Any other refusal stops as before.
LINKFALLBACK=0
driver_dry_or_stop() {
  local rc=0 m
  "$1" --dry-run || rc=$?
  [ $rc = 0 ] && return 0
  [ $rc = 3 ] && [ "$dkey" = driver_apple ] && [ "$(machine_kind)" = pc ] && khas driver_test.dir ||
    stop "the v3 driver installer refused its dry run. Nothing was changed"
  [ "$STEP" = finish ] && [ "$ST" = staged ] ||
    stop "this PC's graphics drivers from macOS 26 do not link against macOS 27.2, and the startup files macOS 27 starts with here are made for them. Start macOS 26, cancel Golden Gate there and run Install again: it then sets up the kit's test graphics drivers. Nothing was changed"
  note "this PC's graphics drivers from macOS 26 do not link against macOS 27.2, so the kit's test graphics drivers are installed instead and the staged startup files are made again for them"
  LINKFALLBACK=1; packages_or_stop; ai_args
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  "$1" --dry-run || stop "the v3 driver installer refused its dry run. Nothing was changed"
  startup_ok || stop "the startup files here are not a whole OpenCore config: $(startup_why). Nothing was changed"
  [ "$(esp_free_kb)" -ge "$(stage_need_kb)" ] 2>/dev/null || stop "the startup partition has no room to stage the startup files again for the test graphics drivers. Nothing was changed"
  # the model the stage step chose stays: one from the table is kept as it is, any other came from the kit (--kit-model)
  m=$(pex PlatformInfo.Generic.SystemProductName "$EFI/$STAGED/config.plist")
  if identity_row_of_model "$m" >/dev/null; then KEEPMODEL=$m; else KITMODEL=1; fi
  SCR="$EFI/.golden-gate-scratch"; rm -rf "$SCR"
  mkdir "$SCR" && cp -R "$EFI/OC" "$SCR/OC" || { rm -rf "$SCR"; stop "could not copy the startup files. Nothing was changed"; }
  stage_path
  apply_kit "$SCR/OC" || { rm -rf "$SCR"; stop "the startup files could not be staged for the test graphics drivers ($WHY). Nothing was changed"; }
  mv "$EFI/$STAGED" "$SCR/apple" && mv "$SCR/OC" "$EFI/$STAGED" ||
    { [ -d "$EFI/$STAGED" ] || mv "$SCR/apple" "$EFI/$STAGED"; rm -rf "$SCR"; stop "could not place the staged folder. Nothing was changed"; }
  rm -rf "$SCR"
  note "graphics path: $GFX$(graphics_path_caveat)"
}
# kdk_args <mode>: the package for Apple's drivers can download Apple's Kernel Debug Kit (about 1.2 GB) in its dry run.
# It keeps the image in this run's private folder, and the install is given that image (its Apple signature is checked
# again there), so it is downloaded once. Other packages get nothing.
kdk_args() {
  local k; KARGS=(); apple_pkg || return 0
  if [ "$1" = --dry-run ]; then KARGS=(--kdk-keep "$PRIV/kdk"); return 0; fi
  for k in "$PRIV"/kdk/*.dmg; do [ -f "$k" ] && KARGS=(--kdk "$k"); done; return 0
}
# ai_args: the driver installer's --local-ai when the user asked for Local AI. Only the NVIDIA driver package carries it
# (it runs on the NVIDIA card); on a PC staged for Apple's or the test graphics drivers it is said once and left out.
ai_args() {
  AIARGS=(); [ "$LOCALAI" = yes ] || return 0
  if [ "$dkey" = driver ]; then AIARGS=(--local-ai)
  else note "Local AI runs on an NVIDIA card that the driver takes; this PC gets the $dkey package, so Local AI is left out"; fi
}

# ---- the kit applied to one OC folder: the same changes, in the same order, as p1401/v3_macos27.py apply() ----
WHY=""
bad() { WHY=$*; return 1; }
cget() { pex "$1" "$AC"; }
# builtin_paths: the firmware device path of each storage and network controller on this PC's PCI bus, one per line.
# Read from the I/O registry: a controller's path is the PCI root it hangs from (its ACPI _UID) and the device and
# function numbers of every PCI device above it and of itself. Storage is PCI class 01 and network class 02; a disk or
# adapter on USB sits behind a USB controller (class 0c) and is never listed. A controller whose root has no numeric
# _UID, or whose address does not read as hex, is left out. --pci-tree gives the registry text for a test; with the
# other test inputs given and no tree, nothing is scanned.
builtin_paths() {
  # Only GPU ids given on the command line (a test without this machine's registry) skip the registry. The check
  # stage sets GPUS_GIVEN itself once it has read the cards, and testing that here made every real PC skip this
  # step: nothing was ever marked built-in (a user's code report: no "built-in:" lines, empty DeviceProperties).
  if [ -n "$PCITREE" ]; then cat "$PCITREE"
  elif [ $GPUS_ARG = 1 ]; then return 0
  else ioreg -p IOService -l -w0 2>/dev/null; fi | awk '
    /^[ |]*\+-o / {
      d = index($0, "+-o"); while (top > 0 && sd[top] >= d) top--
      line = $0; sub(/^[ |]*\+-o /, "", line)
      name = line; sub(/  <class .*/, "", name)
      cls = line; sub(/.*<class /, "", cls); sub(/,.*/, "", cls)
      top++; sd[top] = d; sc[top] = cls; sa[top] = ""; su[top] = ""
      if (cls == "IOPCIDevice") { a = name; if (a ~ /@/) sub(/.*@/, "", a); else a = "0"; sa[top] = a }
      next
    }
    top > 0 && sc[top] == "IOACPIPlatformDevice" && /^[ |]*"_UID" = / { v = $0; sub(/.*"_UID" = /, "", v); gsub(/[" ]/, "", v); su[top] = v }
    top > 0 && sc[top] == "IOPCIDevice" && /^[ |]*"class-code" = <[0-9a-f]+>/ {
      v = $0; sub(/.*</, "", v); sub(/>.*/, "", v); c = substr(v, 5, 2)
      if (c != "01" && c != "02") next
      path = ""; uid = ""; good = 1
      for (i = 1; i <= top; i++) {
        if (sc[i] == "IOACPIPlatformDevice" && path == "") uid = su[i]
        if (sc[i] != "IOPCIDevice") continue
        n = split(sa[i], q, ","); dev = q[1]; fn = (n > 1) ? q[2] : "0"
        if (n > 2 || dev !~ /^[0-9A-Fa-f]+$/ || fn !~ /^[0-9A-Fa-f]+$/) good = 0
        path = path "/Pci(0x" toupper(dev) ",0x" toupper(fn) ")"
      }
      if (good && uid ~ /^[0-9]+$/) printf "PciRoot(0x%X)%s\n", uid + 0, path
    }' | sort -u
}
# builtin_devices: this PC's own storage and network controllers are marked built-in ("built-in" = 01 under
# DeviceProperties), the way a Mac's are. Without it macOS 27 reads the internal disk as external and the wired port
# as neither built-in nor primary, and the Apple account cannot sign in. A value already there is kept. A Mac needs none.
builtin_devices() {
  local path k
  [ "$EFIKIND" != mac ] || return 0
  [ "$(plutil -type DeviceProperties "$AC" 2>/dev/null)" = dictionary ] || plutil -insert DeviceProperties -json '{}' "$AC" || { bad "the config has no room for device properties"; return 1; }
  [ "$(plutil -type DeviceProperties.Add "$AC" 2>/dev/null)" = dictionary ] || plutil -insert DeviceProperties.Add -json '{}' "$AC" || { bad "the config has no room for device properties"; return 1; }
  builtin_paths | while IFS= read -r path; do
    printf '%s' "$path" | grep -Eq '^PciRoot\(0x[0-9A-F]+\)(/Pci\(0x[0-9A-F]+,0x[0-9A-F]+\))+$' || continue
    k="DeviceProperties.Add.$path"
    [ "$(plutil -type "$k" "$AC" 2>/dev/null)" = dictionary ] || plutil -insert "$k" -json '{}' "$AC" || { echo "NOTE could not mark $path built-in"; continue; }
    plutil -type "$k.built-in" "$AC" >/dev/null 2>&1 && continue
    plutil -insert "$k.built-in" -data AQ== "$AC" && echo "built-in: $path" || echo "NOTE could not mark $path built-in"
  done
}
bundle_at() { local b; b=$(cget "Kernel.Add.$1.BundlePath") || return 1; echo "${b##*/}"; }
# The name of one kernel patch of the config being written: a digest of what OpenCore matches on. The kit's maker
# computes the same digest (tools/build/kernel_patches_27.py mark): the fields joined with '|', data as base64, numbers in
# decimal, an absent field empty. What the patch writes is not part of it: one patch carries the user's own core count.
patch_mark() {
  local k out=""
  for k in Identifier Base Find Mask Count Limit Skip; do out="$out$(cget "Kernel.Patch.$1.$k")|"; done
  out=$(printf '%s' "$out" | shasum -a 256 2>/dev/null | cut -c1-64)
  printf '%s' "$out" | grep -Eq '^[0-9a-f]{64}$' || return 1
  printf '%s' "$out"
}
# One of the kit's own macOS 27 patches ($1 = its index in patches_27_own), added at the end of the patch list. It is
# bounded to kernel 27, so macOS 26 starts exactly as before.
add_own_patch() {
  local k="patches_27_own.$1.patch" at ident base comment count limit f
  ident=$(kv "$k.identifier"); base=$(kv "$k.base"); comment=$(kv "$k.comment"); count=$(kv "$k.count"); limit=$(kv "$k.limit")
  safe "$ident" && safe "$base" && safe "$comment" && [ -n "$ident" ] || { bad "a kit kernel patch has a field 1401 will not write"; return 1; }
  case "$count$limit" in ''|*[!0-9]*) bad "a kit kernel patch has a count that is not a number"; return 1;; esac
  for f in find replace mask replace_mask; do
    case "$(kv "$k.$f")" in *[!A-Za-z0-9+/=]*) bad "a kit kernel patch has bytes that are not base64"; return 1;; esac
  done
  [ -n "$(kv "$k.find")" ] && [ -n "$(kv "$k.replace")" ] || { bad "a kit kernel patch has nothing to find or to write"; return 1; }
  at=$(cget Kernel.Patch)
  plutil -insert "Kernel.Patch.$at" -json "{\"Arch\":\"x86_64\",\"Base\":\"$base\",\"Comment\":\"$comment\",\"Count\":$count,\"Enabled\":true,\"Identifier\":\"$ident\",\"Limit\":$limit,\"MaxKernel\":\"27.99.99\",\"MinKernel\":\"27.0.0\",\"Skip\":0}" "$AC" \
    || { bad "could not add the kit's kernel patch"; return 1; }
  plutil -insert "Kernel.Patch.$at.Find" -data "$(kv "$k.find")" "$AC" && plutil -insert "Kernel.Patch.$at.Replace" -data "$(kv "$k.replace")" "$AC" \
    && plutil -insert "Kernel.Patch.$at.Mask" -data "$(kv "$k.mask")" "$AC" && plutil -insert "Kernel.Patch.$at.ReplaceMask" -data "$(kv "$k.replace_mask")" "$AC" \
    || { bad "could not write the kit's kernel patch bytes"; return 1; }
}
index_of() {     # first Kernel.Add index whose bundle is $1
  local n i; n=$(cget Kernel.Add); i=0
  while [ "$i" -lt "$n" ]; do [ "$(bundle_at "$i")" = "$1" ] && { echo "$i"; return 0; }; i=$((i + 1)); done; return 1
}
safe() { [ -z "$1" ] || printf '%s' "$1" | grep -Eq "^[A-Za-z0-9 _./|:+-]+\$"; }   # what may go into an entry's text fields
entry_json() {   # $1 = kit kext index
  local name exe min max com
  name=$(kv kexts.$1.name); exe=$(kv kexts.$1.executable); min=$(kv kexts.$1.min_kernel); max=$(kv kexts.$1.max_kernel); com=$(kv kexts.$1.comment)
  safe "$exe" && safe "$min" && safe "$max" && safe "$com" || return 1
  printf '{"Arch":"x86_64","BundlePath":"%s","Comment":"%s","Enabled":true,"ExecutablePath":"%s","MaxKernel":"%s","MinKernel":"%s","PlistPath":"Contents/Info.plist"}' \
    "$name" "$com" "$exe" "$max" "$min"
}
sets() { plutil -replace "$1" -string "$2" "$AC" 2>/dev/null || plutil -insert "$1" -string "$2" "$AC"; }
# Which graphics this machine starts macOS 27 on, for staging: nvidia, apple, test, or empty when none is known
# (an empty answer stages as an NVIDIA PC does, which is what every kit before these paths did).
stage_path() {
  local g d; GFX=""
  [ "$LINKFALLBACK" = 1 ] && { GFX=test; return 0; }   # driver_dry_or_stop found that Apple's drivers do not link here
  [ $GPUS_GIVEN = 1 ] || GPUS=$(nvidia_ids)
  for g in $GPUS; do card_supported "$(upper "$g")" && { GFX=nvidia; return 0; }; done
  # a Maxwell/Pascal card with its driver asked for is an NVIDIA machine (its Tahoe may run it on NVIDIA's web driver,
  # which would otherwise read as Apple's own graphics)
  legacy_wanted && { GFX=nvidia; return 0; }
  if [ $DISPLAYS_GIVEN = 0 ] && [ $GPUS_GIVEN = 0 ]; then DISPLAYS=$(display_ids); fi
  if [ $APPLEIDS_GIVEN = 0 ] && [ $GPUS_GIVEN = 0 ]; then APPLEIDS="$(apple_graphics_ids) $(accelerated_ids)"; fi
  rdna4_here && { GFX=apple; return 0; }
  arc_here && { GFX=apple; return 0; }
  for d in $DISPLAYS; do d=$(upper "$d")
    case "$d" in 1002:*) ;; 8086:*) intel_nometal "$d" && continue;; 10DE:*) apple_runs "$d" || continue;; *) continue;; esac   # NVIDIA only when a Tahoe driver here runs it
    if apple_runs "$d"; then GFX=apple; return 0; fi
    # shellcheck disable=SC2209 # the value is the command name itself, not its output
    [ -n "$GFX" ] || GFX=test
  done
  # nothing else to start on but an NVIDIA card older than Kepler or Sandy Bridge graphics: the test path, whose firmware
  # framebuffer gives the desktop and which never stages NVRM (nor NMXGPU's take-the-screen argument: not_for_this)
  [ -n "$GFX" ] || ! nometal_only $DISPLAYS >/dev/null || GFX=test
  # On macOS 27 itself (the local step) the Tahoe drivers this Mac runs on were linked into its auxiliary collection,
  # not copied to /System/Library/Extensions, so the list above finds none and the Mac read as a test-driver machine.
  # The package for Apple's drivers keeps its record in this macOS 27's data volume: a Mac it set up stays on it.
  if [ "$GFX" != apple ] && [ -s "${GG_APPLE_RECORD:-/Library/NullMoth/golden-gate/apple/added.list}" ]; then GFX=apple; fi
  return 0
}
# What the chosen graphics path means for this machine, in one clause. A PC whose card has no driver of ours and
# none of Apple's is staged on the test drivers, which have brought a desktop up on some Intel graphics and on no
# AMD card yet: 18 of the 28 machines that never reached a desktop in the week of 2026-12-08 had no supported card,
# and nothing in the staging had told them so.
# Every AMD id Apple's macOS 26.7.1 controllers and accelerators match (Polaris, Vega, Navi 10/12/14/21/23). The test
# driver leaves exactly these to Apple's driver (nmx_amdgpu_safe.c apple_native_ids), so on the test path such a card
# gets no driver at all and macOS 27 runs on the firmware's display.
amd_apple_native() {
  case "$1" in
    1002:67C[0124789ACF]|1002:67D0|1002:67DF|1002:67E[013789BF]|1002:67FF) return 0;;
    1002:686[0-4789A-F]|1002:687F|1002:69A[0-3F]|1002:66A[0-37F]) return 0;;
    1002:731[0289ABF]|1002:734[0137F]|1002:736[02]|1002:73A[023BEF]|1002:73BF|1002:73E[03]|1002:73FF) return 0;;
  esac
  return 1
}
# AMD graphics that only a third-party plug-in drives in macOS 26, none of which runs on macOS 27: RDNA 4 (Navi 48 and
# Navi 44, the ranges p1401/amd_gpu.py names; AMDRadeonRDNA4 on macOS 26) and Ryzen processor graphics (amd_gpu.py's
# APU ids; NootedRed on macOS 26). A Ryzen desktop on 27 also needs a NootedRed built for 27 and Metal adapters for
# Apple's macOS 26 AMD user space, neither of which NullMoth has or may carry.
amd_plugin_kind() {
  case "$1" in
    1002:75[5-6]?|1002:759?|1002:75A?) echo rdna4;;
    1002:15DD|1002:15D8|1002:15E7|1002:1636|1002:164C|1002:1638|1002:163F|1002:1506|1002:1681|1002:164E|1002:13C0|\
    1002:15BF|1002:15C8|1002:150E|1002:1586|1002:1900) echo apu;;
    *) return 1;;
  esac
}
# rdna4_here: this machine has an RX 9000 card and the kit carries the driver package for it (DISPLAYS read first).
# Such a machine stages on the apple path, whose installer links the card's kernel drivers from the kit; never on the
# test path, where the test driver would claim the same card.
rdna4_here() {
  local d; khas driver_rdna4.dir || return 1
  # only the three ids the package's own kexts match (RX 9070, 9070 XT, 9060 XT): another RX 9000 id would get drivers that never attach
  for d in $(printf '%s' "${DISPLAYS:-}" | tr '[:lower:]' '[:upper:]'); do case "$d" in 1002:7550|1002:7551|1002:7590) return 0;; esac; done
  return 1
}
# intel_arc_id: an Intel Arc A-series (DG2) card: the 25 ids ArcXe's own kext matches (ArcXe 0.30.0, ArcXe.kext's
# IOPCIPrimaryMatch): 5690-5697, 56A0-56A6, 56B0-56B3, 56BA-56BF. Intel's built-in graphics (Gen 11 and newer, Xe-LP) is
# not one of them.
intel_arc_id() { case "$(upper "$1")" in 8086:569[0-7]|8086:56A[0-6]|8086:56B[0-3]|8086:56B[A-F]) return 0;; esac; return 1; }
# arc_here: this machine has an Arc card and the kit carries the driver package for it (DISPLAYS read first). Such a
# machine stages on the apple path, whose installer links the card's kernel drivers from the kit; never on the test
# path, where the test driver would claim the same card. Beside an RX 9000 card the RX 9000 package wins (one package).
arc_here() {
  local d; khas driver_arcxe.dir || return 1
  for d in $(printf '%s' "${DISPLAYS:-}" | tr '[:lower:]' '[:upper:]'); do intel_arc_id "$d" && return 0; done
  return 1
}
# apple_pkg: the package in hand is linked by the Apple-path installer (its own, or the RX 9000 or Arc package that runs it)
apple_pkg() { [ "$dkey" = driver_apple ] || [ "$dkey" = driver_rdna4 ] || [ "$dkey" = driver_arcxe ]; }
graphics_path_caveat() {
  local d native=0 plugin="" other=0 arc=0 running=0
  local RDNA4_27="A community macOS 27 package for the RX 9070 and 9070 XT, made for Liberator by others and not checked by NullMoth, is at github.com/ekremx25/9070XT-Hackintosh-macOS27"
  for d in $(printf '%s' "${DISPLAYS:-}" | tr '[:lower:]' '[:upper:]'); do
    amd_apple_native "$d" && native=1
    intel_arc_id "$d" && arc=1
    if amd_plugin_kind "$d" >/dev/null; then plugin=${plugin:-$(amd_plugin_kind "$d")}
      [ "$GFX" = apple ] && apple_runs "$d" && running=1
    elif [ "$GFX" = apple ] && apple_runs "$d"; then other=1; fi
  done
  case "$GFX" in
    test) if [ "$arc" = 1 ]; then
            printf '%s' " (the test drivers: macOS 27 has no driver for this Intel Arc card from Apple or NullMoth, and this kit carries no Arc package, so expect the firmware's display without acceleration)"
          elif [ "$plugin" = rdna4 ]; then
            printf '%s' " (the test drivers: macOS 27 has no driver for this RX 9000 card from Apple or NullMoth, and the test driver has never run on one, so expect the firmware's display without acceleration. $RDNA4_27)"
          elif [ "$plugin" = apu ]; then
            printf '%s' " (the test drivers: macOS 27 has no driver for this AMD processor graphics from Apple or NullMoth, and the test driver has never run on one, so expect the firmware's display without acceleration. Send the logs if it does not reach the desktop)"
          elif [ "$native" = 1 ]; then
            if [ "${LINKFALLBACK:-0}" = 1 ]; then printf '%s' " (the test drivers: Apple's drivers for this AMD card from macOS 26 do not link against macOS 27.2,"
            else printf '%s' " (the test drivers: this macOS 26 has none of Apple's drivers for this AMD card,"; fi
            printf '%s' " and the test driver leaves a card Apple's drivers cover alone, so macOS 27 starts on the firmware's display without acceleration. Send the logs if it does not reach the desktop)"
          else printf '%s' " (the test drivers: this PC has no card the NullMoth driver supports and none that Apple's own drivers cover, so macOS 27 may start without graphics. Send the logs if it does not reach the desktop)"; fi;;
    apple) if [ "$arc" = 1 ] && arc_here && ! rdna4_here; then
             printf '%s' " (the ArcXe driver for Intel Arc A-series cards that this kit carries: a community driver under the MIT licence, not written by NullMoth, tried by its authors on macOS 26 only and not run on NullMoth's own hardware. It needs the card's Resizable BAR off, or OpenCore's Booter > Quirks > ResizeAppleGpuBars set to 0, and Kernel > Quirks > DisableIoMapper on, which this app does not set. Send the logs if macOS 27 does not reach the desktop)"
           elif rdna4_here; then   # whichever AMD id was listed first: beside Ryzen graphics, plugin can read apu
             printf '%s' " (the RDNA4 driver for Radeon RX 9000 cards that this kit carries: a community driver under the MIT licence, not written by NullMoth and not run on NullMoth's own hardware. Send the logs if macOS 27 does not reach the desktop)"
           elif [ "$plugin" = rdna4 ] && [ "$other" = 0 ]; then
             printf '%s' " (this RX 9000 card is accelerated in macOS 26 by the AMDRadeonRDNA4 plug-in, which does not run on macOS 27, so macOS 27 starts on the firmware's display without acceleration. $RDNA4_27)"
           elif [ "$plugin" = apu ] && [ "$running" = 1 ] && [ "$other" = 0 ]; then
             printf '%s' " (this AMD processor graphics runs on Apple's AMD drivers in this macOS 26 through a plug-in you installed yourself. NullMoth carries Apple's drivers into macOS 27 but neither provides nor checks that plug-in and has not seen one work there, so the plug-in stays off on macOS 27 until you turn it on in the drivers list, and macOS 27 starts on the firmware's display without acceleration if it does not work. Send the logs either way)"
           elif [ "$plugin" = apu ] && [ "$other" = 0 ]; then
             printf '%s' " (this AMD processor graphics is accelerated in macOS 26 by a plug-in such as NootedRed, which does not run on macOS 27 and which NullMoth cannot carry, so macOS 27 starts on the firmware's display without acceleration)"
           else printf '%s' " (Apple's own graphics drivers, taken from this machine's macOS 26)"; fi;;
  esac
}
in_kit_list() {  # $1 = manifest key of a list of strings, $2 = the string
  local n i; n=$(kv "$1") || return 1
  case "$n" in ''|*[!0-9]*) return 1;; esac
  i=0; while [ "$i" -lt "$n" ]; do [ "$(kv "$1.$i")" = "$2" ] && return 0; i=$((i + 1)); done; return 1
}
# A kit kext or boot argument the kit marks for another kind of machine is left out: the NVIDIA kernel driver and its
# arguments on a machine that starts on other graphics, and what only a PC needs (its SMC stand-in's argument) on a Mac.
not_for_this() {
  case "$GFX" in apple|test) in_kit_list only.nvidia "$1" && return 0;; esac
  # the RX 9000 card's start-up driver goes only to a machine that has the card and gets its package
  { [ "$GFX" = apple ] && rdna4_here; } || { in_kit_list only.rdna4 "$1" && return 0; }
  # the Arc card's framebuffer argument likewise: only on a machine that has the card and gets its package
  { [ "$GFX" = apple ] && arc_here && ! rdna4_here; } || { in_kit_list only.arcxe "$1" && return 0; }
  # the AMD/Intel driver's take-the-screen arguments belong to the built-in graphics path only: on an NVIDIA PC (or a
  # Mac on Apple's drivers) they would hand a working iGPU's outputs to a test driver
  [ "$GFX" = test ] || { in_kit_list only.test "$1" && return 0; }
  # Sandy Bridge graphics has no driver of ours either: NMXGPU is not asked to take it, so the firmware keeps the screen
  case "$1" in nmxintel=*) intel_all_nometal && return 0;; esac
  # The built-in graphics driver (only.igpu) is not staged on an NVIDIA PC. A hybrid laptop that asked for it
  # (--hybrid-igpu, never chosen by detection) keeps it, and still leaves out the take-the-screen arguments above, so
  # the NVIDIA card keeps the console. UNVERIFIED on hardware; who owns the panel (iGPU-wired or muxed) is the owner's call.
  [ "$GFX" != nvidia ] || [ "$HYBRID" = 1 ] || { in_kit_list only.igpu "$1" && return 0; }
  [ "$EFIKIND" = mac ] && in_kit_list only.pc "$1" && return 0
  # the Mac Pro (Late 2013) arguments give its PCIe switch the bus numbers Tahoe uses; on any other machine they
  # would renumber buses that are already right
  in_kit_list only.macpro6 "$1" && ! is_macpro6 && return 0
  return 1
}
# What macOS 27 itself needs in the boot arguments on every machine, whatever the macOS 26 config carried. 1401 writes
# the first three into a PC's macOS 26 config with its driver, so a PC set up by 1401 already has them. A real Mac set up
# by another tool (OpenCore Legacy Patcher) does not: on an iMac19,1 macOS 27 then stopped with AMFI killing the
# interpreter's first process, and started once the user added them by hand. A name the config already gives is
# left at the user's value. Prints the boot arguments with what was missing added.
# a2xbootarm=1 arms the exec hook at start. Without it the first program macOS 27 runs is never handed to the
# interpreter and the machine resets about 20 seconds in (a Mac Pro (Late 2013) whose config lacked it did exactly that).
NEED27_ARGS="amfi=0x80 amfi_get_out_of_my_way=0x1 ipc_control_port_options=0 a2xbootarm=1"
need27_args() {   # $1 = boot arguments
  local out=$1 a t has
  for a in $NEED27_ARGS; do
    has=0; for t in $out; do case "$t" in "${a%%=*}="*) has=1;; esac; done
    [ $has = 1 ] || out="$out $a"
  done
  # The VT-d mapper of the platform driver is proven on one real Mac, the Mac Pro (Late 2013). On an iMac19,1 no USB
  # disk appeared while it was on (a2x_vtdusb=0 alone was not enough; a2x_vtdmap=0 was). On every other real Mac it
  # is off unless the config already says otherwise. PCs keep the driver's own default.
  if [ "${EFIKIND:-}" = mac ] && ! is_macpro6; then
    has=0; for t in $out; do case "$t" in a2x_vtdmap=*) has=1;; esac; done
    [ $has = 1 ] || out="$out a2x_vtdmap=0"
  fi
  printf '%s' "${out# }"
}
# is_macpro6: this Mac is a Mac Pro (Late 2013): its own board ID, else the model OpenCore Legacy Patcher recorded
# for it, else the model macOS reports (OpenCore may report another model on a Mac it set up, so that comes last).
# --model gives the answer for a test.
is_macpro6() {
  local m="$MODELGIVEN"
  [ -n "$m" ] || m=$(ioreg -rd1 -c IOPlatformExpertDevice 2>/dev/null | awk -F'"' '/"board-id"/{print $4}')
  case "$m" in Mac-F60DEB81FF30ACF6|MacPro6,1) return 0;; esac
  [ -n "$MODELGIVEN" ] && return 1
  case "$(nvram 4D1FDA02-38C7-4A6A-9CC6-4BCCA8B30102:OCLP-Model 2>/dev/null | awk '{print $2}')" in MacPro6,1) return 0;; esac
  [ "$(sysctl -n hw.model 2>/dev/null)" = MacPro6,1 ]
}
# A kext's upper kernel limit lets it load on macOS 27 when it is empty or names kernel 27 or later. A config made
# by OpenCore Legacy Patcher gives its kexts the limit 27.99.99 as a matter of course, which says nothing about
# whether they were ever run on macOS 27: on the first real Mac this let six kernel-patching kexts into the macOS 27
# kernel, and it never reached its first service. So a limit that reaches 27 is treated like no limit at all.
reaches_27() { case "${1%%.*}" in '') return 0;; *[!0-9]*) return 1;; esac; [ "${1%%.*}" -ge 27 ]; }
# IDFORM and IDBOARD: the kind of machine and the board ID apply_kit chose (empty when the model was not chosen here).
# KEEPMODEL: a model already in use that apply_kit keeps, with its board ID, instead of reading the machine again.
IDFORM=""; IDBOARD=""; KEEPMODEL=""
NOT27=""; DEP27=""; NOTABLES=0     # what apply_kit reports: kexts kept off macOS 27 (DEP27: codeless ones held with
                                   # their driver, "kext>driver"), and identity tables it could not write
PATCH_ON=0; PATCH_OWN=0; PATCH_OFF=0; PATCH_OFF_NAMES=""; PATCH_LEFT=0; PATCH_LEFT_NAMES=""; PATCH_AMD=0; PATCH_BUILD=""   # kernel patches: carried to 27, replaced by the kit's own, left at 26
kit_brings() { local n j; n=$(kv kexts) || return 1; j=0; while [ "$j" -lt "$n" ]; do [ "$(kv kexts.$j.name)" = "$1" ] && return 0; j=$((j + 1)); done; return 1; }
choice_of() { [ -f "$EFI/$CHOICES" ] && [ ! -L "$EFI/$CHOICES" ] && awk -F'\t' -v k="$1" '$2 == k { v = $1 } END { print v }' "$EFI/$CHOICES"; }
# apu_plugin_at: Kernel.Add entry $1 of $AC is a Lilu plug-in of the user's own (its Info.plist lists Lilu among its
# libraries) on a machine with Ryzen processor graphics. Such a plug-in is the user's own way of getting Apple's AMD drivers
# to take the chip in macOS 26. It is never named here and never carried: it may be turned on for macOS 27 only by an
# explicit choice, because nothing says it works there and a start that fails must still leave the firmware's display.
apu_plugin_at() {
  local d ok=1 p
  for d in $(printf '%s' "${DISPLAYS:-$(display_ids)}" | tr '[:lower:]' '[:upper:]'); do [ "$(amd_plugin_kind "$d")" = apu ] && ok=0; done
  [ "$ok" = 0 ] || return 1
  p="$(dirname "$AC")/Kexts/$(cget "Kernel.Add.$1.BundlePath")/$(cget "Kernel.Add.$1.PlistPath")"
  [ -f "$p" ] && [ ! -L "$p" ] && plutil -p "$p" 2>/dev/null | grep -q '"as.vit9696.Lilu" =>'
}
# What the user chose for single drivers on this partition, applied to the config at $AC. It comes after every rule
# of the kit and wins: "off" stops a driver at macOS 26 (never one the kit itself brings); "on" lets a driver the kit
# holds back by default but allows to be tried (may_27) load on macOS 27. A driver with no choice goes back to the
# kit's default, so taking a choice away is the same as never having made it. Fills TRY27 (not proven on macOS 27
# and on), OFF27 and ON27 (the choices that took effect) for the step's notes.
TRY27=""; OFF27=""; ON27=""
apply_choices() {
  local n i name verb mx
  TRY27=""; OFF27=""; ON27=""
  n=$(cget Kernel.Add) || n=0; i=0
  while [ "$i" -lt "$n" ]; do
    name=$(bundle_at "$i")
    if [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -n "$(cget "Kernel.Add.$i.ExecutablePath")" ] && ! kit_brings "$name"; then
      verb=$(choice_of "$name"); mx=$(cget "Kernel.Add.$i.MaxKernel")
      if [ "$verb" = off ]; then
        if reaches_27 "$mx"; then sets "Kernel.Add.$i.MaxKernel" 26.99.99 || { bad "could not turn $name off"; return 1; }; fi
        OFF27="$OFF27 $name"
      elif [ "$verb" = on ] && { in_kit_list may_27 "$name" || apu_plugin_at "$i"; }; then
        if [ "$mx" = 26.99.99 ]; then sets "Kernel.Add.$i.MaxKernel" "" || { bad "could not turn $name on"; return 1; }; fi
        ON27="$ON27 $name"
      elif in_kit_list try_27 "$name" && [ "$mx" = 26.99.99 ]; then
        sets "Kernel.Add.$i.MaxKernel" "" || { bad "could not turn $name back on"; return 1; }
      elif in_kit_list may_27 "$name" && reaches_27 "$mx"; then
        sets "Kernel.Add.$i.MaxKernel" 26.99.99 || { bad "could not hold $name back"; return 1; }
      fi
      if in_kit_list try_27 "$name" && reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")"; then TRY27="$TRY27 $name"; fi
    fi
    i=$((i + 1)); done
  return 0
}
drv_log() {   # one dated line in the drivers log on the startup partition; the newest 200 lines are kept
  local f="$EFI/$DRVLOG"
  [ ! -L "$f" ] || return 0
  printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >> "$f" 2>/dev/null && tail -n 200 "$f" > "$f.tmp" 2>/dev/null && mv -f "$f.tmp" "$f"
}
# The older Broadcom Wi-Fi cards (AirPortBrcmNIC) need the older IO80211 and IOSkywalk families, and macOS 27 has its
# own families of those names, so the old stack cannot load there as it is. When this machine's own macOS 26 setup loads
# all three of the old kexts, the kit's nmwifirename makes renamed copies of them (same-length class prefixes, machine
# code checked unchanged) and they are added for macOS 27 only. Nothing of Apple's is in the kit: the copies are made
# here from this machine's own files. Measured: from a Mac Pro 6,1's own macOS 26 kexts the copies are byte-equal to
# the ones it runs with working Wi-Fi on 27.2. Part of the stack: left alone, with a note. None of it: nothing happens.
# One real-time clock driver. A Mac (or a PC) that already starts macOS 27 with AppleRTC (an earlier kit put it there;
# the kit no longer carries it) keeps it, and this kit's own NMXRTC is left out: two clocks fight over the same chip.
# Measured on a Mac Pro 6,1 updating to Beta 8: both loaded when this rule was only in the PC builder.
one_clock() {     # $1 = the OC folder being made (its config is $AC)
  local a n i
  AC="$1/config.plist"
  a=$(index_of AppleRTC.kext) || return 0
  [ "$(cget "Kernel.Add.$a.Enabled")" = true ] || return 0
  case "$(cget "Kernel.Add.$a.MaxKernel")" in ''|2[7-9]*|[3-9]*) ;; *) return 0;; esac
  n=$(index_of NMXRTC.kext) || return 0
  plutil -replace "Kernel.Add.$n.Enabled" -bool false "$AC" || { bad "could not leave NMXRTC out"; return 1; }
  note "kept this machine's AppleRTC; NullMoth's clock driver (NMXRTC) is left out so only one clock runs"
}
# NVRM.kext drives only the cards in nvidia_gsp_ids.json. With only older NVIDIA cards (the Maxwell/Pascal route) it still
# claims the card and refuses it at go(2) (kIOReturnUnsupported), and NVAccel and the userland driver then use it, since
# they look for NVRMLegacy only when no NVRM is there. Its entry stays, turned off, so a renewal does not carry it back.
open_rm_off_without_its_card() {
  local g n
  [ "$GFX" = nvidia ] && [ -n "${GPUS:-}" ] || return 0
  for g in $GPUS; do card_supported "$g" && return 0; done
  n=$(index_of NVRM.kext) || return 0
  plutil -replace "Kernel.Add.$n.Enabled" -bool false "$AC" || { bad "could not turn NVRM off"; return 1; }
  note "no NVIDIA card here is one NullMoth's resource manager (NVRM) drives ($GPUS): it is left out, so NVIDIA's own driver has the card"
}
legacy_wifi() {   # $1 = the Kexts folder of the copy being changed
  local kd=$1 s i have=0 tool="$KIT/driver_apple/nmwifirename" tmp pair b e n
  for s in IOSkywalkFamily.kext IO80211FamilyLegacy.kext AirPortBrcmNIC-Tahoe.kext; do
    i=$(index_of "$s") || i=""
    [ -n "$i" ] && [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -d "$kd/$s" ] && have=$((have + 1))
  done
  [ "$have" = 0 ] && return 0
  if [ "$have" != 3 ]; then
    note "older Broadcom Wi-Fi: this setup loads only part of its stack; the macOS 27 copies need all three, so Wi-Fi on that card is left as it is"
    return 0
  fi
  [ -x "$tool" ] || { bad "the kit has no nmwifirename for the older Broadcom Wi-Fi"; return 1; }
  tmp=$(mktemp -d -t 1401-nmwifi) || { bad "could not make a folder for the Wi-Fi copies"; return 1; }
  cp -R "$kd/IOSkywalkFamily.kext" "$tmp/NMSkywalkFamily.kext" && cp -R "$kd/IO80211FamilyLegacy.kext" "$tmp/NM80211FamilyLegacy.kext" \
    && cp -R "$kd/AirPortBrcmNIC-Tahoe.kext" "$tmp/NMAirPortBrcmNIC.kext" && rm -rf "$tmp/NM80211FamilyLegacy.kext/Contents/PlugIns" \
    || { rm -rf "$tmp"; bad "could not copy the older Broadcom Wi-Fi kexts"; return 1; }
  # the old family's own copy of the card driver (its PlugIns) stays out: the card driver goes in on its own
  if ! "$tool" "$tmp/NMSkywalkFamily.kext" "$tmp/NM80211FamilyLegacy.kext" "$tmp/NMAirPortBrcmNIC.kext" \
      --id com.apple.iokit.IOSkywalkFamily=com.apple.iokit.NMSkywalkFamily >"$tmp/log" 2>&1; then
    WHY="the older Broadcom Wi-Fi could not be made for macOS 27: $(tail -1 "$tmp/log")"; rm -rf "$tmp"; return 1
  fi
  for pair in NMSkywalkFamily:IOSkywalkFamily NM80211FamilyLegacy:IO80211FamilyLegacy NMAirPortBrcmNIC:AirPortBrcmNIC; do
    b=${pair%%:*}.kext; e=${pair#*:}
    [ -f "$tmp/$b/Contents/MacOS/$e" ] || { rm -rf "$tmp"; bad "the Wi-Fi rename left no $e in $b"; return 1; }
    rm -rf "${kd:?}/$b"; cp -R "$tmp/$b" "$kd/$b" || { rm -rf "$tmp"; bad "could not place $b"; return 1; }
    if ! index_of "$b" >/dev/null; then
      n=$(cget Kernel.Add)
      plutil -insert "Kernel.Add.$n" -json "{\"Arch\":\"x86_64\",\"BundlePath\":\"$b\",\"Comment\":\"renamed-legacy-wifi\",\"Enabled\":true,\"ExecutablePath\":\"Contents/MacOS/$e\",\"MaxKernel\":\"\",\"MinKernel\":\"27.0.0\",\"PlistPath\":\"Contents/Info.plist\"}" "$AC" \
        || { rm -rf "$tmp"; bad "could not add $b"; return 1; }
    fi
  done
  rm -rf "$tmp"
  note "older Broadcom Wi-Fi: renamed copies of this machine's own macOS 26 Wi-Fi kexts added for macOS 27"
}
apply_kit() {    # $1 = the OC folder to change
  local oc=$1 n i name when pos idx have p m li j key type val parent args a added s0 u0 hex fresh k b cid c ixml capids=""
  AC="$oc/config.plist"; local kd="$oc/Kexts"
  local first="" end="" after=""
  n=$(kv kexts); i=0
  while [ "$i" -lt "$n" ]; do
    name=$(kv kexts.$i.name); when=$(kv kexts.$i.when); [ -n "$when" ] || when=always
    pos=$(kv kexts.$i.position); [ -n "$pos" ] || pos=end
    if not_for_this "$name"; then i=$((i + 1)); continue; fi
    idx=$(index_of "$name") || idx=""
    if [ "$when" = present ] && [ -z "$idx" ]; then i=$((i + 1)); continue; fi
    if [ "$when" = ids ] && [ -z "$idx" ]; then
      [ "$(kv kexts.$i.section)" = Bluetooth ] || { bad "$name follows a device list this Mac cannot check ($(kv kexts.$i.section))"; return 1; }
      [ $DEVIDS_GIVEN = 1 ] || DEVIDS=$(bluetooth_ids)
      have=0; m=$(kv kexts.$i.ids); j=0
      while [ "$j" -lt "$m" ]; do p=$(upper "$(kv kexts.$i.ids.$j)")
        for a in $DEVIDS; do case "$(upper "$a")" in "$p"*) have=1;; esac; done; j=$((j + 1)); done
      [ $have = 1 ] || { i=$((i + 1)); continue; }
    fi
    rm -rf "${kd:?}/$name"; cp -R "$KIT/Kexts/$name" "$kd/$name" || { bad "could not copy $name"; return 1; }
    if [ -n "$idx" ]; then
      plutil -replace "Kernel.Add.$idx.Enabled" -bool true "$AC" || { bad "could not change $name"; return 1; }
      safe "$(kv kexts.$i.min_kernel)" && safe "$(kv kexts.$i.max_kernel)" && safe "$(kv kexts.$i.executable)" || { bad "$name has a field 1401 will not write"; return 1; }
      sets "Kernel.Add.$idx.MinKernel" "$(kv kexts.$i.min_kernel)"; sets "Kernel.Add.$idx.MaxKernel" "$(kv kexts.$i.max_kernel)"
      khas kexts.$i.executable && sets "Kernel.Add.$idx.ExecutablePath" "$(kv kexts.$i.executable)"
    else
      case "$pos" in first) first="$first $i";; end) end="$end $i";; after-lilu) after="$after $i";; *) bad "$name: unknown position $pos"; return 1;; esac
    fi
    i=$((i + 1)); done
  if [ -n "$after" ]; then
    li=$(index_of Lilu.kext) || { bad "the kit places kexts after Lilu, and these startup files have no Lilu"; return 1; }
    j=1; for i in $after; do p=$(entry_json "$i") || { bad "a kit entry has a field 1401 will not write"; return 1; }
      plutil -insert "Kernel.Add.$((li + j))" -json "$p" "$AC" || { bad "could not add an entry after Lilu"; return 1; }; j=$((j + 1)); done
  fi
  j=0; for i in $first; do p=$(entry_json "$i") || { bad "a kit entry has a field 1401 will not write"; return 1; }
    plutil -insert "Kernel.Add.$j" -json "$p" "$AC" || { bad "could not add an entry first"; return 1; }; j=$((j + 1)); done
  for i in $end; do p=$(entry_json "$i") || { bad "a kit entry has a field 1401 will not write"; return 1; }
    plutil -insert "Kernel.Add.$(cget Kernel.Add)" -json "$p" "$AC" || { bad "could not add an entry last"; return 1; }; done

  # kexts the macOS 26 startup files carry that must not load on 27
  m=$(kv caps); [ -n "$m" ] || m=0; j=0
  while [ "$j" -lt "$m" ]; do name=$(kv caps.$j.name); val=$(kv caps.$j.max_kernel)
    printf '%s' "$val" | grep -Eq '^[0-9]{1,2}\.[0-9]{1,2}\.[0-9]{1,2}$' || { bad "bad cap for $name"; return 1; }
    n=$(cget Kernel.Add); i=0
    # an upper limit the PC's own config already gives is kept: it is never raised
    while [ "$i" -lt "$n" ]; do [ "$(bundle_at "$i")" = "$name" ] && reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")" && sets "Kernel.Add.$i.MaxKernel" "$val"; i=$((i + 1)); done
    j=$((j + 1)); done

  # a block that takes Apple's own kext away for an injected one stops where the injected one stops
  m=$(kv block_caps); [ -n "$m" ] || m=0; j=0
  while [ "$j" -lt "$m" ]; do name=$(kv block_caps.$j.identifier); val=$(kv block_caps.$j.max_kernel)
    printf '%s' "$val" | grep -Eq '^[0-9]{1,2}\.[0-9]{1,2}\.[0-9]{1,2}$' || { bad "bad block cap for $name"; return 1; }
    n=$(cget Kernel.Block); [ -n "$n" ] || n=0; i=0
    while [ "$i" -lt "$n" ]; do
      [ "$(cget "Kernel.Block.$i.Identifier")" = "$name" ] && [ "$(cget "Kernel.Block.$i.Enabled")" = true ] && reaches_27 "$(cget "Kernel.Block.$i.MaxKernel")" && sets "Kernel.Block.$i.MaxKernel" "$val"
      i=$((i + 1)); done
    j=$((j + 1)); done

  # Kernel patches. A patch list is bounded by kernel version, and one written for macOS 26 ends at 25.99.99, so the
  # macOS 27 kernel would start without it: on a PC with an AMD processor that is a stop before the first line.
  # Raising every limit is not the answer either. One patch of the usual AMD list matches loosely, and in the macOS 27
  # kernel its first match is in other code. So a patch is carried to macOS 27 only when the kit names it: the kit's
  # maker found its bytes in this macOS 27 kernel, in the same functions as in macOS 26. Where the kit holds its own
  # patch(es) for one that cannot be carried, each of them is added for macOS 27 (one user patch can stand for several
  # places, each with its own entry). Any other patch keeps its limit and is named.
  local added=" " nown j
  n=$(cget Kernel.Patch); case "$n" in ''|*[!0-9]*) n=0;; esac
  if [ "$n" -gt 0 ] && khas patches_27; then
    local marks=" " owns=" " lefts=" " nleft mk mx mn pcount o hit key val kb vb
    m=$(kv patches_27); case "$m" in ''|*[!0-9]*) m=0;; esac
    # A carried patch was checked against one macOS 27 build's kernel. If the volume holds another build, the check does
    # not speak for it: carry nothing, and the count below says so (on AMD that stops the staging).
    kb=$(kit_build27)
    vb=$([ -n "${SYS:-}" ] && pex ProductBuildVersion "${SYS}/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
    if [ -n "$kb" ] && [ -n "$vb" ] && [ "$kb" != "$vb" ]; then
      m=0; PATCH_BUILD="$vb"
      note "this macOS 27 volume is build $vb and the kit's kernel patches were checked against $kb: none is carried"
    fi
    j=0; while [ "$j" -lt "$m" ]; do marks="$marks$(kv patches_27.$j) "; j=$((j + 1)); done
    nown=$(kv patches_27_own) || nown=0; case "$nown" in ''|*[!0-9]*) nown=0;; esac
    j=0; while [ "$j" -lt "$nown" ]; do owns="$owns$(kv patches_27_own.$j.for):$j "; j=$((j + 1)); done
    # The patches the kit's checker looked at and ruled out. One of these is a decision of ours, not an unknown: it
    # stays at macOS 26 and the staging goes on. Only a patch the checker has never seen stops an AMD machine.
    nleft=$(kv patches_27_left) || nleft=0; case "$nleft" in ''|*[!0-9]*) nleft=0;; esac
    j=0; while [ "$j" -lt "$nleft" ]; do lefts="$lefts$(kv patches_27_left.$j.mark) "; j=$((j + 1)); done
    pcount=$n; i=0
    while [ "$i" -lt "$pcount" ]; do
      mx=$(cget "Kernel.Patch.$i.MaxKernel"); mn=$(cget "Kernel.Patch.$i.MinKernel")
      # only a patch that is on, applies to macOS 26 (kernel 25) and ends before 27 is a question at all
      if [ "$(cget "Kernel.Patch.$i.Enabled")" = true ] && [ -n "$mx" ] && ! reaches_27 "$mx" \
         && printf '%s' "${mx%%.*}" | grep -Eq '^[0-9]+$' && [ "${mx%%.*}" -ge 25 ] \
         && { [ -z "$mn" ] || { printf '%s' "${mn%%.*}" | grep -Eq '^[0-9]+$' && [ "${mn%%.*}" -le 25 ]; }; }; then
        mk=$(patch_mark "$i") || { bad "could not read kernel patch $i"; return 1; }
        case "$marks" in *" $mk "*)
          sets "Kernel.Patch.$i.MaxKernel" 27.99.99 || { bad "could not carry kernel patch $i"; return 1; }
          PATCH_ON=$((PATCH_ON + 1));;
        *) case "$owns" in *" $mk:"*)
            hit=0
            for o in $owns; do
              if [ "${o%%:*}" = "$mk" ]; then
                case "$added" in *" ${o#*:} "*) ;; *) add_own_patch "${o#*:}" || return 1; added="$added${o#*:} ";; esac
                hit=1; fi
            done
            [ $hit = 1 ] || { bad "could not find the kit's own patches for kernel patch $i"; return 1; }
            PATCH_OWN=$((PATCH_OWN + 1));;
          *) val=$(cget "Kernel.Patch.$i.Comment" | tr -c 'A-Za-z0-9 _.,|:+()/-' ' ' | cut -c1-90)
            case "$lefts" in
              *" $mk "*) PATCH_LEFT=$((PATCH_LEFT + 1))
                PATCH_LEFT_NAMES="$PATCH_LEFT_NAMES${PATCH_LEFT_NAMES:+; }${val:-patch $i}";;
              *) PATCH_OFF=$((PATCH_OFF + 1))
                PATCH_OFF_NAMES="$PATCH_OFF_NAMES${PATCH_OFF_NAMES:+; }${val:-patch $i}";;
            esac;; esac;; esac
      fi
      i=$((i + 1)); done
  fi
  # An AMD processor gets the kit's own macOS 27 patches even when this PC's config has no patch they stand in for
  # (a trimmed list): without them a core whose time-stamp counter runs behind another's stops macOS 27 with
  # "Non-monotonic time". AMD processors have no IA32_TSC_ADJUST, so no kext can line the counters up. Each own
  # patch is added once.
  [ -n "$CPUV" ] || CPUV=$(sysctl -n machdep.cpu.vendor 2>/dev/null)
  case "$CPUV" in *AMD*)
    if khas patches_27_own; then
      nown=$(kv patches_27_own) || nown=0; case "$nown" in ''|*[!0-9]*) nown=0;; esac
      j=0; while [ "$j" -lt "$nown" ]; do
        case "$added" in *" $j "*) ;; *) add_own_patch "$j" || return 1; added="$added$j "; PATCH_AMD=$((PATCH_AMD + 1));; esac
        j=$((j + 1)); done
    fi
    patches_left_warning;; esac

  # system kexts the injected NVIDIA driver links against: in the boot collection on macOS 27
  m=$(kv force); [ -n "$m" ] || m=0; j=0
  while [ "$j" -lt "$m" ]; do
    local fid fbp fex fpl fmin fmax
    fid=$(kv force.$j.identifier); fbp=$(kv force.$j.bundle_path); fex=$(kv force.$j.executable); fpl=$(kv force.$j.plist_path)
    fmin=$(kv force.$j.min_kernel); fmax=$(kv force.$j.max_kernel)
    safe "$fid" && safe "$fbp" && safe "$fex" && safe "$fpl" && [ -n "$fid" ] && [ -n "$fbp" ] && [ -n "$fpl" ] || { bad "a forced kext has a field 1401 will not write"; return 1; }
    case "$fbp$fex$fpl" in *..*) bad "a forced kext names a path with '..'"; return 1;; esac
    case "$fbp" in /*) bad "a forced kext names an absolute path"; return 1;; esac
    printf '%s' "$fmin" | grep -Eq '^[0-9]{1,2}\.[0-9]{1,2}\.[0-9]{1,2}$' || { bad "bad kernel range for the forced kext $fid"; return 1; }
    [ -z "$fmax" ] || printf '%s' "$fmax" | grep -Eq '^[0-9]{1,2}\.[0-9]{1,2}\.[0-9]{1,2}$' || { bad "bad kernel range for the forced kext $fid"; return 1; }
    [ "$(plutil -type Kernel.Force "$AC" 2>/dev/null)" = array ] || plutil -insert Kernel.Force -json '[]' "$AC" || { bad "the config has no Kernel section to force kexts in"; return 1; }
    n=$(cget Kernel.Force); [ -n "$n" ] || n=0; i=0; have=0
    while [ "$i" -lt "$n" ]; do [ "$(cget "Kernel.Force.$i.Identifier")" = "$fid" ] && [ "$(cget "Kernel.Force.$i.Enabled")" = true ] && have=1; i=$((i + 1)); done
    if [ $have = 0 ]; then
      p=$(printf '{"Arch":"x86_64","BundlePath":"%s","Comment":"macOS 27: in the boot collection for the injected driver","Enabled":true,"ExecutablePath":"%s","Identifier":"%s","MaxKernel":"%s","MinKernel":"%s","PlistPath":"%s"}' "$fbp" "$fex" "$fid" "$fmax" "$fmin" "$fpl")
      plutil -insert "Kernel.Force.$n" -json "$p" "$AC" || { bad "could not add the forced kext $fid"; return 1; }
    fi
    j=$((j + 1)); done

  # a kext whose personality matches on a provider class macOS 27.2 does not publish moves to the class the kit names
  m=$(kv personality); [ -n "$m" ] || m=0; j=0
  while [ "$j" -lt "$m" ]; do
    name=$(kv personality.$j.name); local from to info changed=0 already=0
    from=$(kv personality.$j.from); to=$(kv personality.$j.to); info="$kd/$name/Contents/Info.plist"
    idx=$(index_of "$name") || idx=""
    if [ -n "$idx" ] && [ "$(cget "Kernel.Add.$idx.Enabled")" = true ]; then
      [ -f "$info" ] || { bad "$name is in the config but its Info.plist is not in the startup files"; return 1; }
      safe "$to" || { bad "$name: a provider class 1401 will not write"; return 1; }
      while IFS= read -r key; do [ -n "$key" ] || continue
        val=$($PB -c "Print :IOKitPersonalities:$key:IOProviderClass" "$info" 2>/dev/null) || continue
        if [ "$val" = "$from" ]; then $PB -c "Set :IOKitPersonalities:$key:IOProviderClass $to" "$info" || { bad "could not change $name"; return 1; }; changed=1
        elif [ "$val" = "$to" ]; then already=1; fi
      done <<EOF
$(pex IOKitPersonalities "$info")
EOF
      [ $changed = 1 ] || [ $already = 1 ] || { bad "$name has no personality on $from to move to $to"; return 1; }
    fi
    j=$((j + 1)); done

  args=$(cget "NVRAM.Add.$NV.boot-args"); added=""
  # a2xbusydump is a Mac Pro-only boot diagnostic: on the Mac Pro its address is a real USB controller, but on some
  # PCs that same address is ordinary RAM and the kernel panics when it recycles the page. It is no longer written,
  # and any machine that already carries it in its boot-args (an earlier install, or the old startup-log toggle) has
  # it removed here on the next refresh.
  if [ -n "$args" ]; then stripped=""; for t in $args; do case "$t" in a2xbusydump*) ;; *) stripped="$stripped $t";; esac; done; args=${stripped# }; fi
  m=$(kv boot_args); j=0
  while [ "$j" -lt "$m" ]; do a=$(kv boot_args.$j)
    if not_for_this "$a"; then j=$((j + 1)); continue; fi
    case " $BOOT_ARGS_ALLOWED " in *" $a "*) ;; *) bad "a boot argument 1401 will not write"; return 1;; esac
    # name=value: a value the PC's own config gives that name is replaced, so the name is there once
    case "$a" in *=*) local kept="" t; for t in $args; do case "$t" in "${a%%=*}="*) [ "$t" = "$a" ] && kept="$kept $t";; *) kept="$kept $t";; esac; done; args=${kept# };; esac
    case " $args $added " in *" $a "*) ;; *) added="$added $a";; esac; j=$((j + 1)); done
  if [ "$STARTLOG" = yes ]; then
    for a in $STARTLOG_ARGS; do
      case "$a" in *=*) local kept2="" t2; for t2 in $args $added; do case "$t2" in "${a%%=*}="*) ;; *) kept2="$kept2 $t2";; esac; done; args=${kept2# }; added="";; esac
      case " $args $added " in *" $a "*) ;; *) added="$added $a";; esac
    done
    note "startup log: on (boot arguments: $STARTLOG_ARGS)"
  fi
  args="$args$added"; args=$(need27_args "${args# }")
  plutil -extract "NVRAM.Add.$NV" raw -o - "$AC" >/dev/null 2>&1 || plutil -insert "NVRAM.Add.$NV" -json '{}' "$AC" || { bad "the config has no NVRAM section to set boot-args in"; return 1; }
  sets "NVRAM.Add.$NV.boot-args" "$args" || { bad "could not set boot-args"; return 1; }
  # OpenCore Legacy Patcher patches Apple's boot loader for macOS 26: one patch skips its board ID check and one its
  # logo. macOS 27's boot loader has other bytes there and a list with no Mac board IDs at all, and on an iMac19,1 it
  # hung with both on; with both off it showed the "not supported" sign and went on into the kernel. They stay on for
  # macOS 26 (its own config is not touched) and are turned off in the macOS 27 copy only.
  if [ "$EFIKIND" = mac ]; then
    local bp=0 bc
    while plutil -extract "Booter.Patch.$bp" xml1 -o - "$AC" >/dev/null 2>&1; do
      bc=$(cget "Booter.Patch.$bp.Comment") || bc=""
      case "$bc" in *"Skip Board ID"*|*SkipLogo*)
        if [ "$(cget "Booter.Patch.$bp.Enabled")" = true ]; then
          plutil -replace "Booter.Patch.$bp.Enabled" -bool false "$AC" || { bad "could not turn off the boot loader patch '$bc'"; return 1; }
          note "the boot loader patch '$bc' is off for macOS 27 (macOS 27's boot loader hangs with it); macOS 26 keeps it"
        fi;;
      esac
      bp=$((bp + 1))
    done
  fi

  if khas set; then
    while IFS= read -r key; do [ -n "$key" ] || continue
      # a real Mac keeps the model its own firmware gives it: the kit's model is the identity a PC is given
      if [ "$EFIKIND" = mac ] && [ "$key" = PlatformInfo/Generic/SystemProductName ]; then continue; fi
      p=$(printf '%s' "$key" | tr / .); parent=${p%.*}
      [ "$(plutil -type "$parent" "$AC" 2>/dev/null)" = dictionary ] || { bad "the config has no $(printf '%s' "$parent" | tr . /) to set ${p##*.} in"; return 1; }
      type=$(plutil -type "set.$key" "$KIT/$MANIFEST" 2>/dev/null); val=$(kv "set.$key")
      case "$type" in
        string) sets "$p" "$val";;
        bool|integer) plutil -replace "$p" "-$type" "$val" "$AC" 2>/dev/null || plutil -insert "$p" "-$type" "$val" "$AC";;
        *) bad "the kit sets $key to a kind of value 1401 will not write here ($type)"; return 1;;
      esac || { bad "could not set $key"; return 1; }
    done <<EOF
$(kv set)
EOF
  fi
  # A PC on an NVIDIA card: OpenCore caps the GPU BAR macOS is given at 256 MB (ResizeAppleGpuBars 8). The NVIDIA kernel
  # driver sizes the card's BAR itself later in the start; a full-size BAR from the firmware is moved by the PCI setup
  # under the boot console, and the verbose text then stops until the window server starts. Measured on macOS 27.2
  # with an RTX 50-series card: with the cap the text runs to the login window.
  # That is one card; others reached a desktop only without the cap (-1). So a value someone chose is kept. On a renewal
  # that is a value in the macOS 27 files in use other than the 8 written here (changed by hand since). At staging it is
  # a value in this PC's own files other than -1 (OpenCore's default, and what the Mac app sets with its driver) and 0
  # (1401's installer sets that); an absent key is not a choice either.
  BARKEPT=""
  if [ "$EFIKIND" != mac ] && [ "$GFX" != apple ] && [ "$GFX" != test ]; then
    [ "$(plutil -type Booter "$AC" 2>/dev/null)" = dictionary ] || plutil -insert Booter -dictionary "$AC" || { bad "could not add Booter to the config"; return 1; }
    [ "$(plutil -type Booter.Quirks "$AC" 2>/dev/null)" = dictionary ] || plutil -insert Booter.Quirks -dictionary "$AC" || { bad "could not add Booter/Quirks to the config"; return 1; }
    if [ "$STEP" = refresh ]; then val=$(pex Booter.Quirks.ResizeAppleGpuBars "$EFI/OC/config.plist"); case "$val" in -1|[0-79]|1[0-9]) BARKEPT=$val;; esac
    else val=$(cget Booter.Quirks.ResizeAppleGpuBars); case "$val" in [1-79]|1[0-9]) BARKEPT=$val;; esac; fi
    plutil -replace Booter.Quirks.ResizeAppleGpuBars -integer "${BARKEPT:-8}" "$AC" || { bad "could not set ResizeAppleGpuBars"; return 1; }
  fi

  # model identity follows the kind of machine (the same rule as the builder's): a desktop is a Mac Studio, a laptop
  # on built-in graphics a MacBook Air, a laptop with a graphics card a MacBook Pro. With --kit-model the model the kit
  # sets is kept: the one its reference configuration started macOS 27 with. A real Mac keeps its own model.
  local idrow="" idmodel="" idboard=""
  IDFORM=""; IDBOARD=""
  # test-hook-begin
  [ -n "$LAPTOP" ] || [ $GPUS_GIVEN = 0 ] || LAPTOP=no   # a test that names the cards and not the kind of machine means a desktop
  # test-hook-end
  if [ $KITMODEL = 0 ] && [ "$EFIKIND" != mac ] && ! idrow=$(identity_row_of_model "$KEEPMODEL"); then
    laptop_or_not; gpu_kinds
    idrow=$(identity_row "$(identity_rule "$LAPTOP" "$HASDGPU")") || { bad "no model for this kind of machine"; return 1; }
  fi
  [ $GPUS_GIVEN = 1 ] || { GPUS=$(nvidia_ids); GPUS_GIVEN=1; }
  if [ -n "$idrow" ]; then
    IDFORM=${idrow%%:*}; idmodel=${idrow#*:}; idboard=${idmodel#*:}; idmodel=${idmodel%%:*}
    printf '%s' "$idmodel" | grep -Eq '^Mac[0-9]+,[0-9]+$' && printf '%s' "$idboard" | grep -Eq '^J[0-9]+[a-z]?AP$' || { bad "no model for this kind of machine"; return 1; }
    # A serial names the model it was made for: when the model changes the serial follows it, worked out from this
    # PC's old serial, its UUID and the new model so that staging again gives the same one (p1401/v3_macos27.py
    # serial_for_model computes the same value). With neither a serial nor a UUID it is left as it is.
    if [ "$(cget PlatformInfo.Generic.SystemProductName)" != "$idmodel" ]; then
      s0=$(cget PlatformInfo.Generic.SystemSerialNumber | sed 's/^[[:space:]]*//; s/[[:space:]]*$//'); u0=$(cget PlatformInfo.Generic.SystemUUID | sed 's/^[[:space:]]*//; s/[[:space:]]*$//')
      if [ -n "$s0" ] || [ -n "$u0" ]; then
        hex=$(printf '%s\n%s\n%s' "$s0" "$u0" "$idmodel" | /usr/bin/shasum -a 256 | cut -c1-20); fresh=""; k=1
        while [ $k -le 19 ]; do b=$((16#$(printf '%s' "$hex" | cut -c$k-$((k + 1))))); fresh="$fresh$(printf '%s' 0123456789ABCDEFGHJKLMNPQRSTUVWXYZ | cut -c$((b % 34 + 1)))"; k=$((k + 2)); done
        [ ${#fresh} = 10 ] || { bad "could not work out the serial for the new model"; return 1; }
        sets PlatformInfo.Generic.SystemSerialNumber "$fresh" || { bad "could not set the serial"; return 1; }
      fi
    fi
    sets PlatformInfo.Generic.SystemProductName "$idmodel" || { bad "could not set the model"; return 1; }
    IDBOARD=$idboard
  fi
  # The board ID is not written into the config: it is handed to the macOS 27 system installer at finish time as
  # A2X_BOARD, and so follows whatever model the config carries. IDFORM and IDBOARD are left for the stage note only.

  # a kext of the PC's own build that has code, that the kit neither brings nor knows, and that has no upper limit of
  # its own, stops at macOS 26; the result names each one
  m=$(kv known_27); [ -n "$m" ] || m=0
  if [ "$m" -gt 0 ]; then
    local keep=" " exe
    j=0; while [ "$j" -lt "$m" ]; do keep="$keep$(kv known_27.$j) "; j=$((j + 1)); done
    n=$(kv kexts); j=0; while [ "$j" -lt "$n" ]; do keep="$keep$(kv kexts.$j.name) "; j=$((j + 1)); done
    # a Mac's own hardware kexts the kit names as known to load on macOS 27 (its Ethernet, its processor's power management)
    if [ "$EFIKIND" = mac ]; then n=$(kv known_27_mac) || n=0; case "$n" in ''|*[!0-9]*) n=0;; esac
      j=0; while [ "$j" -lt "$n" ]; do keep="$keep$(kv known_27_mac.$j) "; j=$((j + 1)); done; fi
    # drivers that link against the macOS 27 kernel but have not been proven there are kept on as well (try_27):
    # a laptop without its keyboard, trackpad and battery drivers cannot be used on macOS 27 at all
    n=$(kv try_27) || n=0; case "$n" in ''|*[!0-9]*) n=0;; esac
    j=0; while [ "$j" -lt "$n" ]; do keep="$keep$(kv try_27.$j) "; j=$((j + 1)); done
    # on Apple's-driver graphics the plug-ins that let Apple's driver take this GPU (WhateverGreen, WhateverXe) have to
    # load on macOS 27 as well: the driver is carried over from this machine's Tahoe and attaches only through them
    if [ "$GFX" = apple ]; then n=$(kv gfx_27) || n=0; case "$n" in ''|*[!0-9]*) n=0;; esac
      j=0; while [ "$j" -lt "$n" ]; do keep="$keep$(kv gfx_27.$j) "; j=$((j + 1)); done; fi
    n=$(cget Kernel.Add); i=0
    while [ "$i" -lt "$n" ]; do
      name=$(bundle_at "$i"); exe=$(cget "Kernel.Add.$i.ExecutablePath")
      if [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -n "$exe" ] && reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")"; then
        case "$keep" in *" $name "*) ;; *)
          sets "Kernel.Add.$i.MaxKernel" 26.99.99 || { bad "could not limit $name"; return 1; }
          NOT27="$NOT27 $name"
          cid=$(pex CFBundleIdentifier "$kd/$(cget "Kernel.Add.$i.BundlePath")/$(cget "Kernel.Add.$i.PlistPath")") \
            && capids="$capids $cid=$name";; esac
      fi
      i=$((i + 1)); done
    # A kext with no code of its own only adds matching entries for a driver. When that driver stops at macOS 26
    # above, the kext stops with it: a codeless I2C kext with no limit, on a laptop whose I2C driver was held at 26,
    # matched on macOS 27 with no driver to finish it, and WindowServer waited forever for those devices to go quiet.
    # The driver is found by its bundle identifier anywhere in the kext's Info.plist (its personalities or libraries).
    # Apple's ACPI platform driver is one such driver on every machine: on macOS 27 NullMoth's platform driver takes its
    # place, so an entry that names Apple's (CPUFriendDataProvider's does, on each processor) waits for a driver that never
    # loads, and the processors never go quiet.
    capids="$capids com.apple.driver.AppleACPIPlatform=@acpi"
    # Apple's Broadcom Wi-Fi drivers are not in macOS 27 at all (read from 27.2's own Extensions folder): an injector that
    # names one holds the card the same way.
    capids="$capids com.apple.driver.AirPort.BrcmNIC=@gone com.apple.driver.AirPort.Brcm4360=@gone com.apple.driver.AirPort.Brcm4331=@gone"
    i=0
    while [ "$i" -lt "$n" ]; do
      name=$(bundle_at "$i"); exe=$(cget "Kernel.Add.$i.ExecutablePath")
      if [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -z "$exe" ] && reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")"; then
        case "$keep" in *" $name "*) ;; *)
          ixml=$(plutil -convert xml1 -o - "$kd/$(cget "Kernel.Add.$i.BundlePath")/$(cget "Kernel.Add.$i.PlistPath")" 2>/dev/null) || ixml=""
          for c in $capids; do
            case "$ixml" in *">${c%%=*}<"*)
              sets "Kernel.Add.$i.MaxKernel" 26.99.99 || { bad "could not limit $name"; return 1; }
              DEP27="$DEP27 $name>${c#*=}"; break;; esac
          done;; esac
      fi
      i=$((i + 1)); done
  fi

  apply_choices || return 1

  # the system-protection value the reference configuration runs macOS 27 with
  if khas csr_active_config; then
    val=$(kv csr_active_config)
    printf '%s' "$val" | grep -Eq '^[0-9a-f]{8}$' || { bad "bad system-protection value in the kit"; return 1; }
    b=$(printf '%s' "$val" | xxd -r -p | base64) || { bad "could not encode the system-protection value"; return 1; }
    plutil -replace "NVRAM.Add.$NV.csr-active-config" -data "$b" "$AC" 2>/dev/null || plutil -insert "NVRAM.Add.$NV.csr-active-config" -data "$b" "$AC" || { bad "could not set the system-protection value"; return 1; }
  fi

  # The identity as hand-written tables, with this PC's own numbers. OpenCore's automatic mode needs a model it has
  # data for; it has none for an Apple-silicon model name, and the Mac then starts with no Apple identity at all.
  if khas platform; then
    local pf sect xml ser uid mlb rom mdl
    pf=$(kv platform); [ "$pf" = platform.plist ] && [ -f "$KIT/$pf" ] && [ ! -L "$KIT/$pf" ] || { bad "the kit's identity tables are missing"; return 1; }
    ser=$(cget PlatformInfo.Generic.SystemSerialNumber); uid=$(cget PlatformInfo.Generic.SystemUUID)
    mlb=$(cget PlatformInfo.Generic.MLB); rom=$(cget PlatformInfo.Generic.ROM); mdl=$(cget PlatformInfo.Generic.SystemProductName)
    if [ -n "$ser" ] && [ -n "$uid" ]; then
      # a model name has a comma in it ("Mac15,14"), which the general filter does not allow
      safe "$ser" && safe "$uid" && safe "$mlb" && printf '%s' "$mdl" | grep -Eq '^[A-Za-z0-9,]{1,32}$' || { bad "this PC's identity has a value 1401 will not write"; return 1; }
      for sect in DataHub PlatformNVRAM SMBIOS; do
        xml=$(plutil -extract "$sect" xml1 -o - "$KIT/$pf" 2>/dev/null) || { bad "the kit's identity tables have no $sect"; return 1; }
        plutil -replace "PlatformInfo.$sect" -xml "$xml" "$AC" 2>/dev/null || plutil -insert "PlatformInfo.$sect" -xml "$xml" "$AC" || { bad "could not write the $sect table"; return 1; }
      done
      for key in DataHub.SystemSerialNumber PlatformNVRAM.SystemSerialNumber SMBIOS.SystemSerialNumber SMBIOS.ChassisSerialNumber; do
        plutil -extract "PlatformInfo.$key" raw -o - "$AC" >/dev/null 2>&1 && { sets "PlatformInfo.$key" "$ser" || { bad "could not write the serial"; return 1; }; }
      done
      for key in DataHub.SystemUUID PlatformNVRAM.SystemUUID SMBIOS.SystemUUID; do
        plutil -extract "PlatformInfo.$key" raw -o - "$AC" >/dev/null 2>&1 && { sets "PlatformInfo.$key" "$uid" || { bad "could not write the UUID"; return 1; }; }
      done
      for key in PlatformNVRAM.MLB SMBIOS.BoardSerialNumber; do
        plutil -extract "PlatformInfo.$key" raw -o - "$AC" >/dev/null 2>&1 && { sets "PlatformInfo.$key" "$mlb" || { bad "could not write the board serial"; return 1; }; }
      done
      if plutil -extract PlatformInfo.PlatformNVRAM.ROM raw -o - "$AC" >/dev/null 2>&1 && [ -n "$rom" ]; then
        plutil -replace PlatformInfo.PlatformNVRAM.ROM -data "$rom" "$AC" || { bad "could not write the ROM value"; return 1; }
      fi
      for key in DataHub.SystemProductName SMBIOS.SystemProductName SMBIOS.BoardVersion; do
        plutil -extract "PlatformInfo.$key" raw -o - "$AC" >/dev/null 2>&1 && { sets "PlatformInfo.$key" "$mdl" || { bad "could not write the model"; return 1; }; }
      done
      plutil -replace PlatformInfo.Automatic -bool false "$AC" || { bad "could not switch the identity to the tables"; return 1; }
    else
      NOTABLES=1
    fi
  fi

  # nothing that needs Lilu may load before it
  li=$(index_of Lilu.kext) || li=""
  if [ -n "$li" ] && [ "$(cget "Kernel.Add.$li.Enabled")" = true ]; then
    n=$(kv kexts); i=0
    while [ "$i" -lt "$n" ]; do
      if [ "$(kv kexts.$i.needs_lilu)" = true ]; then
        idx=$(index_of "$(kv kexts.$i.name)") || idx=""
        [ -z "$idx" ] || [ "$idx" -gt "$li" ] || [ "$(cget "Kernel.Add.$idx.Enabled")" != true ] || { bad "$(kv kexts.$i.name) would load before Lilu"; return 1; }
      fi
      i=$((i + 1)); done
  fi
  legacy_wifi "$kd" || return 1
  open_rm_off_without_its_card || return 1
  builtin_devices || return 1
  plutil -lint "$AC" >/dev/null || { bad "the changed config is not a valid property list"; return 1; }
}

main() {

case "$STEP" in
status)
  ST=$(read_state) || stop "the Golden Gate state file on this partition is not one 1401 wrote"
  # status writes nothing: a stale record reads as none here, and the next step that writes moves it aside
  if stale_record "$ST"; then note "the Golden Gate record says $ST, but only EFI/OC is here and it is not macOS 27's: read as none"; ST=none; fi
  ok "Golden Gate state: $ST"; echo "RESULT ok"; exit 0;;

preflight)
  step "Checking this Mac for macOS 27"
  fails=0; check() { if [ "$1" = 0 ]; then ok "$2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }
  [ -n "$MAJOR" ] || { MAJOR=$(sw_vers -productVersion 2>/dev/null); MAJOR=${MAJOR%%.*}; }
  from_ok; check $? "this Mac runs macOS ${MAJOR:-?}; Golden Gate starts from macOS 15 or 26"
  [ $GPUS_GIVEN = 1 ] || GPUS=$(nvidia_ids)
  hit=""; for g in $GPUS; do g=$(upper "$g"); card_supported "$g" && { hit=$g; break; }; done
  UNTRIED=""; ESPHELP=""
  GFX=""
  if [ -n "$hit" ]; then check 0 "NVIDIA card $(card_name "$hit") ($hit) is one the driver takes"
    card_tried "$hit" || UNTRIED="macOS 27 has not been run on $(card_name "$hit") yet (so far: $(cards_tried)). This is a beta: it may not start"
    GFX=nvidia
  elif legacy_wanted; then
    lg=""; for g in $GPUS; do printf '%s' "$g" | grep -Eq '^[0-9A-Fa-f]{4}$' || continue
      [ $((16#$g)) -ge $((16#1340)) ] && [ $((16#$g)) -lt $((16#1d80)) ] && { lg=$(upper "$g"); break; }; done
    if legacy_in_kit; then
      check 0 "NVIDIA card $lg is a Maxwell or Pascal card: it gets the experimental Maxwell/Pascal driver you asked for"
      UNTRIED="the Maxwell/Pascal driver for macOS 27 (NVIDIA's own resource manager behind NullMoth's bridge) is experimental and has not been started on a card yet. It may not start, and macOS 27 may start without graphics acceleration"
      GFX=nvidia
    else check 1 "NVIDIA card $lg is a Maxwell or Pascal card, and this kit carries no Maxwell/Pascal driver for macOS 27"
    fi
  else
    # No NVIDIA card the driver takes: an AMD or Intel chip may still be one macOS 27 can be offered for. A chip on
    # Apple's own driver is preferred over one on a test driver (a Mac with both starts on Apple's).
    GFX=""; CHIP=""
    if [ $DISPLAYS_GIVEN = 0 ] && [ $GPUS_GIVEN = 0 ]; then DISPLAYS=$(display_ids); fi
    if [ $APPLEIDS_GIVEN = 0 ] && [ $GPUS_GIVEN = 0 ]; then APPLEIDS="$(apple_graphics_ids) $(accelerated_ids)"; fi
    RDNA4CHIP=""; ARCCHIP=""
    if ! rdna4_here && arc_here; then
      for d in $DISPLAYS; do d=$(upper "$d"); intel_arc_id "$d" && { GFX=apple; CHIP=$d; ARCCHIP=$d; break; }; done
    fi
    if rdna4_here; then
      for d in $DISPLAYS; do d=$(upper "$d"); [ "$(amd_plugin_kind "$d")" = rdna4 ] && { GFX=apple; CHIP=$d; RDNA4CHIP=$d; break; }; done
    fi
    for d in $DISPLAYS; do d=$(upper "$d"); [ -z "$RDNA4CHIP$ARCCHIP" ] || break
      case "$d" in 1002:*) ;; 8086:*) intel_nometal "$d" && continue;; 10DE:*) apple_runs "$d" || continue;; *) continue;; esac   # NVIDIA only when a Tahoe driver here runs it
      if apple_runs "$d"; then GFX=apple; CHIP=$d; break; fi
      # shellcheck disable=SC2209 # the value is the command name itself, not its output
      [ -n "$GFX" ] || { GFX=test; CHIP=$d; }
    done
    [ -n "$GFX" ] || ! CHIP=$(nometal_only $DISPLAYS) || GFX=test
    case "$GFX" in
      apple) what="$(chip_maker "$CHIP") graphics ($CHIP), which Apple's own driver in this macOS runs"
             [ -z "$RDNA4CHIP" ] || what="a Radeon RX 9000 card ($CHIP), which the community RDNA4 driver in this kit is meant to run"
             [ -z "$ARCCHIP" ] || what="an Intel Arc card ($CHIP), which the community ArcXe driver in this kit is meant to run";;
      test)  what="$(chip_maker "$CHIP") graphics ($CHIP), which 1401's test driver runs"
             case "$CHIP" in 10DE:*) what="an NVIDIA card older than Kepler ($CHIP), which no driver accelerates";; esac
             intel_nometal "$CHIP" && what="Intel graphics older than Ivy Bridge ($CHIP), which no driver accelerates";;
    esac
    if [ -z "$GFX" ]; then check 1 "no NVIDIA card the driver takes was found (found:${GPUS:- none}${DISPLAYS:+; other graphics:$DISPLAYS})"
    elif kit_carries "$GFX"; then check 0 "this Mac has $what, and this kit carries macOS 27 graphics for it"
      UNTRIED="macOS 27 has not been started on $(chip_maker "$CHIP") graphics with this kit yet. This is a beta: it may not start"
    else check 1 "this Mac has $what; this kit has no macOS 27 graphics for it yet (it carries: $(kit_paths)). No NVIDIA card the driver takes was found (found:${GPUS:- none})"
    fi
  fi
  [ -z "$GFX" ] || note "graphics path: $GFX$(graphics_path_caveat)"
  [ "$GFX" = nvidia ] || kepler_hint
  case "$GFX" in test|apple) intel_hint;; esac
  prekepler_note
  # A kind of PC macOS 27 has not been started on yet is said, not refused: every PC that 1401 builds for and the
  # driver runs on under macOS 26 may try it.
  [ -n "$CPUV" ] || CPUV=$(sysctl -n machdep.cpu.vendor 2>/dev/null)
  case "$CPUV" in *AMD*) UNTRIED="${UNTRIED:+$UNTRIED. }macOS 27 with this kit has not been started on a PC with an AMD processor yet";; esac
  laptop_or_not
  [ "$LAPTOP" != yes ] || UNTRIED="${UNTRIED:+$UNTRIED. }macOS 27 with this kit has not been started on a laptop yet; its built-in screen and its switch between two graphics chips are untried"
  EFIKIND=""
  if [ -f "$C" ] && startup_ok; then
    if [ "$EFIKIND" = mac ]; then check 0 "the startup files at $EFI/OC are a Mac's own OpenCore files (not a 1401 build)"
      UNTRIED="${UNTRIED:+$UNTRIED. }macOS 27 with this kit has not been started on a real Mac yet"
    elif [ "$EFIKIND" = pc ]; then check 0 "the startup files at $EFI/OC are this PC's own OpenCore files (not a 1401 build); every setting in them is kept"
      UNTRIED="${UNTRIED:+$UNTRIED. }macOS 27 with this kit has not been started from OpenCore files 1401 did not build; if it does not start, build the startup files with 1401"
    else check 0 "the startup files at $EFI/OC are a 1401 build"; fi
  else check 1 "the startup files at $EFI/OC are not a whole OpenCore config: $(startup_why)"; fi
  if [ -f "$C" ]; then
    need=$(stage_need_kb); free=$(esp_free_kb); gain=$(esp_old_logs_kb)
    if [ -n "$free" ] && [ "$free" -ge "$need" ]; then check 0 "room on the startup partition: $(( free / 1024 )) MB free, $((need / 1024)) MB needed"
    elif [ -n "$free" ] && [ $((free + gain)) -ge "$need" ]; then
      check 0 "room on the startup partition: $(( free / 1024 )) MB free, $((need / 1024)) MB needed; staging removes old OpenCore start-up logs there ($((gain / 1024)) MB) to make the room"
    else
      check 1 "room on the startup partition: $(( ${free:-0} / 1024 )) MB free, $((need / 1024)) MB needed. This is the small EFI partition OpenCore starts from ($ROOT), not the disk macOS is on"
      ESPHELP="to make room on the startup partition: remove what you do not need from $ROOT (old copies of the EFI folder, another boot loader's files), or put OpenCore on an EFI partition of 200 MB or more. A second macOS 27 copy of EFI/OC is kept beside the macOS 26 one, which is why it needs $((need / 1024)) MB"
    fi
  fi
  [ -n "$DISK_GB" ] || DISK_GB=$(( $(free_kb /System/Volumes/Data) / 1048576 ))
  # What an earlier run already downloaded is on the disk now and is not downloaded again, so its size comes off the
  # room that is still needed. Without this a second try with the downloads kept was refused for the very space the
  # downloads were using. Only plain files in the lay-down's own root-only folder count, and never more than the
  # downloads can be.
  have_gb=0
  if [ -d "$LAYWORK" ] && [ ! -L "$LAYWORK" ] && chain_trusted "$LAYWORK"; then
    have_kb=0
    for f in "$LAYWORK"/UniversalMac_*_Restore.ipsw "$LAYWORK"/Kernel_Debug_Kit_*.dmg; do
      [ -f "$f" ] && [ ! -L "$f" ] || continue
      have_kb=$((have_kb + $(stat -f %z "$f" 2>/dev/null || echo 0) / 1024))
    done
    have_gb=$((have_kb / 1048576)); [ "$have_gb" -le "$DOWNLOAD_GB" ] || have_gb=$DOWNLOAD_GB
  fi
  need_gb=$((MIN_DISK_GB - have_gb))
  # The room is for downloading macOS 27 and laying it down. On a Mac where this app already laid it down (an update
  # to a newer release of this app) neither happens again, and the first such PC was refused for room it did not
  # need. The volumes are asked about only when the room is short, and only a yes from mac27_laid_down skips the
  # room check: anything it cannot decide falls back to the room check as before.
  room=1; [ "${DISK_GB%%.*}" -ge "$need_gb" ] 2>/dev/null && room=0
  if [ $room != 0 ] && mac27_laid_down; then
    check 0 "room for macOS 27: macOS 27 is already on its own volumes, so no download room is needed (${DISK_GB} GB free)"
  else
    check $room "room for macOS 27: ${DISK_GB} GB free, $need_gb GB needed$([ "$have_gb" = 0 ] || echo " ($have_gb GB is already downloaded)")"
  fi
  if ST=$(read_state) && layout_ok "$ST"; then check 0 "Golden Gate state: $ST"; else check 1 "the startup partition matches its Golden Gate record"; fi
  [ -z "$ESPHELP" ] || note "$ESPHELP"
  [ $fails = 0 ] || stop "$fails check(s) failed. Nothing was changed"
  # What the later steps need from this macOS is asked for now, before anything is staged: the system tools, and
  # then the two kit scripts' own dry runs. A failure that is the running system's is said in one fixed sentence.
  system_probe || system_stop "$WHY"
  ok "this macOS has the system tools the later steps use"
  if [ "$(kv laydown.dir)" != "" ]; then
    laydown_or_stop
    # The lay-down runs once per Mac. Where macOS 27 is already on its volumes (an update to a newer release of this
    # app) it is not run again, and its dry run refuses there for the very volumes it made: the first such PC was
    # stopped by that. So the dry run is asked only where the lay-down will really run.
    if mac27_laid_down; then
      ok "macOS 27 is already laid down, so the lay-down step is not asked"
    else
      step "Asking the lay-down step whether it can run here (dry run)"
      run_kit "$LDIR/$linst" --no-user --dry-run
      [ "$RC" != 3 ] || system_stop "$SYSWHY"
      [ "$RC" = 0 ] || stop "the lay-down step refused its dry run; see its lines above. Nothing was changed"
    fi
    if [ -f "$LDIR/make-kernel-collections.sh" ] && [ ! -L "$LDIR/make-kernel-collections.sh" ]; then
      { [ -d "$KCWORK" ] || { mkdir -p "$KCWORK" 2>/dev/null && chmod 755 "$KCWORK"; }; } && kc_folder_trusted || stop "the folder for the kernel collections ($KCWORK) is not one only root can write. Nothing was changed"
      step "Asking the kernel collections step whether it can run here (dry run)"
      run_kit "$LDIR/make-kernel-collections.sh" --out "$KCWORK" --dry-run
      [ "$RC" != 3 ] || system_stop "$SYSWHY"
      [ "$RC" = 0 ] || stop "the kernel collections step refused its dry run; see its lines above. Nothing was changed"
    fi
  fi
  # What passing does not say. macOS 27 with this kit has been started on one desktop PC so far, so on another
  # board or another processor generation it is untried, and so is the model the PC is given for its kind of machine.
  note "macOS 27 has been started on one desktop PC so far. On a different board or processor generation it is untried and may not start; Cancel Golden Gate puts the startup files back, and the 1401 USB stick still starts macOS 26"
  [ -z "$UNTRIED" ] || note "$UNTRIED. If macOS 27 does not reach its desktop, start macOS 26 from the 1401 USB stick and press Send logs there: 1401 reads the macOS 27 volume's logs from macOS 26, and that is how the failure reaches us"
  ok "this Mac is ready for Golden Gate"; echo "RESULT ok"; exit 0;;

stage)
  step "Staging the macOS 27 startup files beside the macOS 26 ones"
  state_or_stop
  [ "$ST" = none ] || stop "Golden Gate is already $ST on this partition; cancel it first to stage again"
  startup_ok || stop "the startup files here are not a whole OpenCore config: $(startup_why). Nothing was changed"
  need=$(stage_need_kb); free=$(esp_free_kb)
  if [ -n "$free" ] && [ "$free" -lt "$need" ]; then
    gain=$(esp_old_logs_kb)
    # the logs go when they and the backups that can be moved make the room together (each alone may not)
    if [ "$gain" -gt 0 ] && [ $((free + gain + $(esp_backups_kb))) -ge "$need" ]; then
      esp_remove_old_logs; note "removed old OpenCore start-up logs from the startup partition ($((gain / 1024)) MB); the three newest are kept"
      # a given free figure (tests) moves with what was freed, so the next room check reads the same number
      case "$ESPFREE" in ''|*[!0-9]*) free=$(free_kb "$ROOT");; *) free=$((free + gain)); ESPFREE=$free;; esac
    fi
  fi
  [ -n "$free" ] && [ "$free" -ge "$need" ] || stop "the startup partition (the small EFI partition OpenCore starts from, $ROOT - not the disk macOS is on) has $(( ${free:-0} / 1024 )) MB free and the macOS 27 copy needs $((need / 1024)) MB. Nothing was changed"
  # the copy is changed in a scratch folder and moved into place in one rename, so a stopped run leaves no half-made folder
  SCR="$EFI/.golden-gate-scratch"; rm -rf "$SCR"
  undo() { rm -rf "$SCR" "${EFI:?}/$STAGED" "${ROOT:?}/$DRIVER"; }
  mkdir "$SCR" && cp -R "$EFI/OC" "$SCR/OC" || { undo; stop "could not copy the startup files. EFI/OC is unchanged"; }
  stage_path
  apply_kit "$SCR/OC" || { undo; stop "the macOS 27 startup files could not be staged ($WHY). EFI/OC is unchanged"; }
  mv "$SCR/OC" "$EFI/$STAGED" || { undo; stop "could not place the staged folder. EFI/OC is unchanged"; }
  rm -rf "$SCR"
  # Neither package is copied to the startup partition: finish runs both from the private copy of the kit and never
  # from this partition, and the driver package (several hundred MB) is larger than a startup partition has room for.
  # An older 1401 left a copy at NullMoth-v3; it is removed.
  rm -rf "${ROOT:?}/$DRIVER"
  DNOTE="not in the kit: finish will refuse until the kit carries a driver package"; DINST=""
  ddir=$(kv driver.dir); dinst=$(kv driver.installer)
  if [ -n "$ddir" ] && [ -n "$dinst" ]; then
    case "$ddir" in */*|.*) undo; stop "the v3 kit's driver entry is not a plain folder and file name. EFI/OC is unchanged";; esac
    case "$dinst" in */*|.*) undo; stop "the v3 kit's driver entry is not a plain folder and file name. EFI/OC is unchanged";; esac
    safe "$ddir" && safe "$dinst" || { undo; stop "the v3 kit's driver entry is not a plain folder and file name. EFI/OC is unchanged"; }
    [ ! -L "$KIT/$ddir" ] && [ -f "$KIT/$ddir/$dinst" ] && [ ! -L "$KIT/$ddir/$dinst" ] || { undo; stop "the v3 kit names a driver installer that is not there. EFI/OC is unchanged"; }
    DNOTE="in the kit with its installer $dinst"; DINST=$dinst
  fi
  SNOTE="not in the kit: finish will refuse until the kit carries a system package"
  sdir=$(kv system.dir); sinst=$(kv system.installer)
  if [ -n "$sdir" ] && [ -n "$sinst" ]; then
    case "$sdir" in */*|.*) undo; stop "the v3 kit's system entry is not a plain folder and file name. EFI/OC is unchanged";; esac
    case "$sinst" in */*|.*) undo; stop "the v3 kit's system entry is not a plain folder and file name. EFI/OC is unchanged";; esac
    safe "$sdir" && safe "$sinst" || { undo; stop "the v3 kit's system entry is not a plain folder and file name. EFI/OC is unchanged"; }
    [ ! -L "$KIT/$sdir" ] && [ -f "$KIT/$sdir/$sinst" ] && [ ! -L "$KIT/$sdir/$sinst" ] || { undo; stop "the v3 kit names a system installer that is not there. EFI/OC is unchanged"; }
    SNOTE="in the kit with its installer $sinst"
  fi
  STATE_KIT=$(kit_id)
  write_state staged "$DNOTE" "$DINST" "$SNOTE" || { undo; stop "could not record the state. EFI/OC is unchanged"; }
  ok "macOS 27 startup files staged at EFI/$STAGED; this Mac still starts from EFI/OC"
  if [ "$EFIKIND" = mac ]; then note "model: this Mac's own (not changed)"
  elif [ -z "$IDBOARD" ]; then note "model: $(pex PlatformInfo.Generic.SystemProductName "$EFI/$STAGED/config.plist")$([ $KITMODEL = 0 ] || echo ' (kept from the kit, as asked)')"
  else note "model: $(pex PlatformInfo.Generic.SystemProductName "$EFI/$STAGED/config.plist") ($(identity_name "$IDFORM"), board ID $IDBOARD, which Apple's Software Update keys its macOS 27 updates on). The model follows the kind of machine: a desktop is a Mac Studio, a laptop on built-in graphics a MacBook Air, a laptop with a graphics card a MacBook Pro"; fi
  [ -z "$GFX" ] || note "graphics path: $GFX$(graphics_path_caveat)"
  [ -z "$BARKEPT" ] || note "GPU BAR: this PC's own setting is kept (ResizeAppleGpuBars $BARKEPT); without one 1401 sets 8"
  for k in $NOT27; do note "$k was never run on macOS 27: it stays on macOS 26 and does not load on macOS 27"; done
  for k in $DEP27; do case "$k" in
    *">@acpi") note "${k%%>*} has no code of its own and only serves Apple's ACPI platform driver, which macOS 27 does not load here (NullMoth's platform driver takes its place): it stays on macOS 26, or macOS 27 would wait forever at the wallpaper";;
    *">@gone") note "${k%%>*} has no code of its own and only serves an Apple driver that macOS 27 no longer has: it stays on macOS 26, or macOS 27 would wait forever at the wallpaper";;
    *) note "${k%%>*} has no code of its own and only serves ${k#*>}, which stays on macOS 26: it stays on macOS 26 too";; esac; done
  [ -z "$TRY27" ] || note "not proven on macOS 27 yet, and on:$TRY27. If macOS 27 does not reach its desktop, start macOS 26 and turn them off there (Drivers on macOS 27), then send the logs"
  [ -z "$OFF27" ] || note "off on macOS 27 by your choice:$OFF27"
  [ -z "$ON27" ] || note "on for macOS 27 by your choice:$ON27"
  [ $((PATCH_ON + PATCH_OWN)) = 0 ] || note "kernel patches for macOS 27: $PATCH_ON carried as they are (checked against this macOS 27 kernel)$([ $PATCH_OWN = 0 ] || echo ", $PATCH_OWN replaced by the kit's own")"
  [ "$PATCH_AMD" = 0 ] || note "kernel patches for macOS 27: $PATCH_AMD of the kit's own added for this AMD processor (the non-monotonic time checks)"
  [ $PATCH_LEFT = 0 ] || note "$PATCH_LEFT kernel patch(es) of this PC were checked against macOS 27 and do not belong there; they stay at macOS 26: $PATCH_LEFT_NAMES"
  [ $PATCH_OFF = 0 ] || note "$PATCH_OFF kernel patch(es) of this PC were never checked against macOS 27 and stay off there: $PATCH_OFF_NAMES"
  [ $NOTABLES = 0 ] || [ "$EFIKIND" = mac ] || note "this PC's config has no serial number and UUID of its own, so the Mac identity tables were not written"
  note "driver package: $DNOTE"
  note "system package: $SNOTE"
  note "next: get macOS 27 from Apple, then make the staged files the default when you are ready"
  echo "RESULT ok"; exit 0;;

activate)
  [ $CONFIRM = 1 ] || stop "the macOS 27 startup files become the default only when you confirm it. Nothing was changed"
  state_or_stop
  [ "$ST" = staged ] || stop "there are no staged macOS 27 startup files to make the default (state: $ST)"
  step "Making the macOS 27 startup files the default"
  mv "$EFI/OC" "$EFI/$KEPT" || stop "could not set macOS 26's startup files aside. Nothing was changed"
  mv "$EFI/$STAGED" "$EFI/OC" || { mv "$EFI/$KEPT" "$EFI/OC"; stop "the staged files could not be made the default; macOS 26's startup files are back"; }
  write_state active "$(pex driver "$EFI/$STATE")" "$(pex driver_installer "$EFI/$STATE")" "$(pex system "$EFI/$STATE")" \
    || { mv "$EFI/OC" "$EFI/$STAGED"; mv "$EFI/$KEPT" "$EFI/OC"; stop "could not record the change; macOS 26's startup files are back"; }
  ok "this Mac now starts from the macOS 27 startup files; macOS 26's are kept at EFI/$KEPT"
  # The boot picker starts the startup disk by itself after a few seconds. Until this step set it, that was still
  # the macOS this runs on, which gets no picture from the macOS 27 startup files: on the first install made this
  # way the picker started the wrong system twice. The system volume is named by device: on a macOS 27 volume the
  # form that names a mounted folder fails (it wants a file an Apple silicon system does not carry). Only with the
  # system's own disk tool and as root, never in a test run: a test once ran the system's own bless on the machine
  # it was run on, where it can wait for ever.
  if [ "$DISKUTIL" = /usr/sbin/diskutil ] && [ "$(id -u)" = 0 ]; then
    sdu=$(sed -n 's/^system //p' "$GGDIR/macos27-volumes" 2>/dev/null | head -n 1); sdd=""
    case "$sdu" in ????????-????-????-????-????????????) sdd=$("$DISKUTIL" info "$sdu" 2>/dev/null | awk -F': *' '/Device Identifier/ {print $2; exit}');; esac
    case "$sdd" in
      disk[0-9]*s[0-9]*)
        if /usr/sbin/bless --device "/dev/$sdd" --setBoot >/dev/null 2>&1; then ok "the boot picker now starts macOS 27 by itself"
        else note "the boot picker's own choice could not be set: choose the macOS 27 volume in it and hold Control while pressing Return, which keeps the choice"; fi;;
      *) note "the macOS 27 volume was not found to make it the boot picker's own choice: choose it in the picker and hold Control while pressing Return, which keeps the choice";;
    esac
  fi
  note "keep the 1401 USB stick: it still starts macOS 26. Cancel Golden Gate from macOS 26 puts everything back"
  echo "RESULT ok"; exit 0;;

downloads)
  b=$(dl_bytes)
  if [ "$b" = 0 ]; then ok "nothing is kept from an earlier try"; else ok "kept from an earlier try: $(gb1 "$b") GB of downloads (they are checked again before they are used)"; fi
  echo "RESULT ok"; exit 0;;

clear-downloads)
  [ $CONFIRM = 1 ] || stop "clearing the downloads is done only with --confirm. Nothing was changed"
  # The lay-down's folder also holds its record of the volumes of a macOS 27 it has not finished. Without it they
  # could no longer be told from anyone else's, so that system is removed first.
  if [ -f "$LAYWORK/volumes.created" ] && [ ! -e "$LAYWORK/volumes.complete" ]; then
    stop "an unfinished macOS 27 from an earlier try is still on this disk. Press Remove macOS 27 first, then clear the downloads. Nothing was removed"
  fi
  step "Removing what Golden Gate keeps downloaded"
  b=$(dl_bytes)
  for d in "$LAYWORK" "$KCWORK"; do
    [ -e "$d" ] || [ -L "$d" ] || continue
    [ -d "$d" ] && [ ! -L "$d" ] || stop "$d is not a folder of its own. Nothing was removed"
    chain_trusted "$(dirname "$d")" || stop "the folder above $d is not one only root can write. Nothing was removed"
    # an image from an interrupted try can still be open below it; removing under an open image is never tried
    if mount | grep -F " on $d/" >/dev/null 2>&1; then stop "an image below $d is still open. Restart this Mac and try again. Nothing was removed"; fi
  done
  for d in "$LAYWORK" "$KCWORK"; do
    [ -d "$d" ] || continue
    rm -rf "$d" || stop "could not remove $d"
  done
  rm -f "$GGDIR/kernel-collections.sha256"
  ok "removed $(gb1 "$b") GB. The next Prepare for Golden Gate downloads what it needs again"
  echo "RESULT ok"; exit 0;;

rollback|cancel|remove)
  # Going back also gives the boot picker its old choice: the macOS this runs on. Left on macOS 27 it would start
  # that system from startup files that are no longer the macOS 27 ones. Best effort, and never in a test run.
  # A removal that has not been confirmed changes nothing at all, this included.
  if [ "$DISKUTIL" = /usr/sbin/diskutil ] && [ "$(id -u)" = 0 ] && { [ "$STEP" != remove ] || [ $CONFIRM = 1 ]; }; then /usr/sbin/bless --mount / --setBoot >/dev/null 2>&1 || true; fi
  if [ "$STEP" = remove ]; then
    [ $CONFIRM = 1 ] || stop "removing macOS 27 is done only with --confirm. Nothing was changed"
    from_ok || stop "macOS 27 is removed from macOS 15 or 26; this Mac runs macOS $MAJOR. Nothing was changed"
    # The macOS 27 this app laid down is found by the record the install step wrote and by nothing else. Both volumes
    # are checked here, before the startup files or either volume is touched, and a volume of the macOS that is
    # running can never be one of them.
    # A lay-down that was cut off has not reached that record yet; the lay-down's own record of the volumes it
    # made (in its work folder, written as it makes them) names them then, and can hold one volume only.
    rec="$GGDIR/macos27-volumes"; lrec="$LAYWORK/volumes.created"; grp=""; found=""; su=""; du=""
    uuid_ok() { printf '%s\n' "$1" | grep -Eq '^[0-9A-Fa-f]{8}(-[0-9A-Fa-f]{4}){3}-[0-9A-Fa-f]{12}$'; }
    if [ -f "$rec" ] && [ ! -L "$rec" ]; then
      chain_trusted "$GGDIR" || stop "the folder of Golden Gate's records ($GGDIR) is not one only root can write. Nothing was changed"
      su=$(sed -n 's/^system //p' "$rec" | head -n 1); du=$(sed -n 's/^data //p' "$rec" | head -n 1)
      uuid_ok "$su" && uuid_ok "$du" && [ "$su" != "$du" ] || stop "the record of the macOS 27 volumes is not one this app wrote. Nothing was changed"
    elif [ -f "$lrec" ] && [ ! -L "$lrec" ] && [ -d "$LAYWORK" ] && [ ! -L "$LAYWORK" ]; then
      chain_trusted "$LAYWORK" || stop "the folder of the lay-down ($LAYWORK) is not one only root can write. Nothing was changed"
      su=$(awk '$1 == "system" {print $3; exit}' "$lrec"); du=$(awk '$1 == "data" {print $3; exit}' "$lrec")
      { [ -n "$su" ] || [ -n "$du" ]; } && { [ -z "$su" ] || uuid_ok "$su"; } && { [ -z "$du" ] || uuid_ok "$du"; } && [ "$su" != "$du" ] \
        || stop "the lay-down's record of its volumes is not one this app wrote. Nothing was changed"
      rec=$lrec
    else rec=""; fi
    if [ -n "$rec" ]; then
      ri=$("$DISKUTIL" info -plist / 2>/dev/null)
      here=$(vfield "$ri" APFSContainerReference); rootu=$(vfield "$ri" VolumeUUID); rootg=$(vfield "$ri" APFSVolumeGroupID)
      [ -n "$here" ] || stop "the disk this macOS runs from could not be read. Nothing was changed"
      datau=$(vfield "$("$DISKUTIL" info -plist /System/Volumes/Data 2>/dev/null)" VolumeUUID)
      for u in $su $du; do
        vi=$("$DISKUTIL" info -plist "$u" 2>/dev/null) || vi=""
        [ -n "$vi" ] || continue
        [ "$(vfield "$vi" FilesystemType)" = apfs ] && [ "$(vfield "$vi" APFSContainerReference)" = "$here" ] \
          || stop "a recorded macOS 27 volume is not an APFS volume on the disk this macOS runs from. Nothing was changed"
        g=$(vfield "$vi" APFSVolumeGroupID)
        case "$(upper "$u")" in "$(upper "${rootu:-x}")"|"$(upper "${datau:-x}")") stop "a recorded volume is one of the macOS that is running. Nothing was changed";; esac
        [ -z "$rootg" ] || [ "$(upper "$g")" != "$(upper "$rootg")" ] || stop "a recorded volume belongs to the macOS that is running. Nothing was changed"
        case "$(vfield "$vi" MountPoint)" in /|/System/Volumes/*) stop "a recorded volume is in use by the macOS that is running. Nothing was changed";; esac
        [ -n "$grp" ] || grp=$g
        found="$found $u"
      done
    fi
  fi
  state_or_stop
  if [ "$ST" = active ]; then
    step "Putting macOS 26's startup files back"
    mv "$EFI/OC" "$EFI/$STAGED" || stop "could not set the macOS 27 startup files aside. Nothing was changed"
    mv "$EFI/$KEPT" "$EFI/OC" || { mv "$EFI/$STAGED" "$EFI/OC"; stop "macOS 26's startup files could not be put back; the partition is as it was"; }
    write_state staged "$(pex driver "$EFI/$STATE")" "$(pex driver_installer "$EFI/$STATE")" "$(pex system "$EFI/$STATE")" \
      || note "macOS 26's startup files are back, but the record could not be updated; run Cancel again"
    ok "this Mac starts from macOS 26's startup files again"; ST=staged
  elif [ "$STEP" = rollback ]; then
    stop "macOS 26's startup files are already the default (state: $ST)"
  fi
  if [ "$STEP" != rollback ] && [ "$ST" = staged ]; then
    step "Removing the staged macOS 27 files"
    rm -rf "${EFI:?}/$STAGED" "${ROOT:?}/$DRIVER" && rm -f "$EFI/$STATE" || stop "could not remove the staged files"
    ok "Golden Gate cancelled: the startup partition is as it was"
  elif [ "$STEP" != rollback ]; then ok "Golden Gate was not started on this partition - nothing to cancel"; fi
  [ "$STEP" = remove ] || { echo "RESULT ok"; exit 0; }
  # Removing macOS 27 also takes the driver choices and their log off the startup partition: they are about a
  # macOS 27 that is no longer there. Cancel keeps them, because an update cancels and stages again.
  rm -f "$EFI/$CHOICES" "$EFI/$DRVLOG" "$EFI/$CHOICES.old" 2>/dev/null

  # remove: with the startup files back, the macOS 27 this app laid down goes too (checked above, before any change)
  if [ -z "$rec" ]; then
    ok "no macOS 27 laid down by this app is recorded on this Mac: no volume was removed"
    echo "RESULT ok"; exit 0
  fi
  # settle: flush the disks, but never wait on it for long. A bare sync waits on every disk this Mac has, and one
  # busy disk or stale network share held Remove for over five minutes (it would wait forever on a dead share). The
  # volume going was unmounted just before, which already wrote it out; this only lets the disk catch up.
  settle() { local sp n=0; sync </dev/null >/dev/null 2>&1 & sp=$!   # detached: a stuck sync must not hold the output the app reads
    while kill -0 "$sp" 2>/dev/null && [ "$n" -lt "${GG_SETTLE_SECS:-30}" ]; do sleep 1; n=$((n + 1)); done
    kill "$sp" 2>/dev/null; return 0; }
  step "Removing the macOS 27 volumes"
  for u in $found; do
    # unmounted first and the disk settled, so that nothing of the volume is still in use when it goes
    "$DISKUTIL" unmount force "$u" >/dev/null 2>&1
    settle
    "$DISKUTIL" apfs deleteVolume "$u" >/dev/null 2>&1 || stop "volume $u could not be removed. The startup files are back as they were; restart this Mac and try again"
  done
  # the folder Preboot holds for that volume group, never the running system's
  case "$grp" in ????????-????-????-????-????????????)
    if [ "$(upper "$grp")" != "$(upper "${rootg:-x}")" ] && [ -d "$PREBOOT/$grp" ] && [ ! -L "$PREBOOT/$grp" ]; then rm -rf "${PREBOOT:?}/$grp" || note "the Preboot folder of the removed system could not be removed; it is unused"; fi;; esac
  rm -f "$GGDIR/macos27-volumes" "$LAYWORK/volumes.created" "$LAYWORK/volumes.complete"
  if [ -n "$found" ]; then ok "macOS 27 and its volumes are removed. The macOS you use now was not touched"
  else ok "the recorded macOS 27 volumes were already gone; their record is removed"; fi
  [ "$(dl_bytes)" = 0 ] || note "the downloads are kept ($(gb1 "$(dl_bytes)") GB); Clear downloads removes them"
  echo "RESULT ok"; exit 0;;

kit-current)
  # Whether the macOS 27 startup files on this partition were staged from the kit given. The one-button run asks
  # this on a Mac that is already staged or active: after an update of the app the kit is a newer one, and without
  # this question the startup files of the older kit stayed in place for good while only the packages were renewed.
  state_or_stop
  [ "$ST" != none ] || { note "no macOS 27 startup files are staged on this partition"; echo "RESULT stop"; exit 1; }
  have=$(pex kit_md5 "$EFI/$STATE"); want=$(kit_id)
  if [ -n "$want" ] && [ "$have" = "$want" ]; then ok "the macOS 27 startup files were staged from this kit"; echo "RESULT ok"; exit 0; fi
  note "the macOS 27 startup files were staged from another kit"; echo "RESULT stop"; exit 1;;

refresh)
  # The macOS 27 startup files, made again from this kit on a Mac that already starts from them. It is what an update
  # of the app run on macOS 27 itself needs: the packages are renewed by the local step, and without this the older
  # kit's startup files (its platform driver, its kernel patches) stayed for good. The new set is built the way the
  # stage step builds it, from the macOS 26 files kept at EFI/OC-26, in a scratch folder; the set in use is replaced
  # by two renames only after the new one is complete, and goes back if the second rename or the record fails.
  [ $CONFIRM = 1 ] || stop "the macOS 27 startup files are renewed only when you confirm it. Nothing was changed"
  state_or_stop
  [ "$ST" = active ] || stop "this Mac does not start from the macOS 27 startup files (state: $ST), so there is nothing to renew. Nothing was changed"
  have=$(pex kit_md5 "$EFI/$STATE"); want=$(kit_id)
  if [ -n "$want" ] && [ "$have" = "$want" ]; then
    # files from an earlier run of this kit still get the one-clock rule (a run before the rule left both clocks on)
    cp -p "$EFI/OC/config.plist" "$EFI/OC/config.plist.nmclock" || stop "could not keep a copy of the startup settings. Nothing was changed"
    one_clock "$EFI/OC" || { cp -p "$EFI/OC/config.plist.nmclock" "$EFI/OC/config.plist"; rm -f "$EFI/OC/config.plist.nmclock"; stop "the clock driver could not be chosen. The startup settings are as they were"; }
    rm -f "$EFI/OC/config.plist.nmclock"
    ok "the macOS 27 startup files are already this kit's"; echo "RESULT ok"; exit 0
  fi
  step "Making the macOS 27 startup files again from this kit"
  C="$EFI/$KEPT/config.plist"
  startup_ok || stop "the macOS 26 startup files kept at EFI/$KEPT are not a whole OpenCore config. Nothing was changed"
  need=$(stage_need_kb); free=$(esp_free_kb)
  if [ -n "$free" ] && [ "$free" -lt "$need" ]; then
    gain=$(esp_old_logs_kb)
    # the logs go when they and the backups that can be moved make the room together (each alone may not)
    if [ "$gain" -gt 0 ] && [ $((free + gain + $(esp_backups_kb))) -ge "$need" ]; then
      esp_remove_old_logs; note "removed old OpenCore start-up logs from the startup partition ($((gain / 1024)) MB); the three newest are kept"
      # a given free figure (tests) moves with what was freed, so the next room check reads the same number
      case "$ESPFREE" in ''|*[!0-9]*) free=$(free_kb "$ROOT");; *) free=$((free + gain)); ESPFREE=$free;; esac
    fi
  fi
  if [ -n "$free" ] && [ "$free" -lt "$need" ]; then
    gain=$(esp_move_backups "$need")
    if [ "${gain:-0}" -gt 0 ]; then
      note "moved earlier backups of the startup files off the startup partition to $ESPBACKUP on this Mac's disk ($((gain / 1024)) MB)"
      # a given free figure (tests) moves with what was freed, so the next room check reads the same number
      case "$ESPFREE" in ''|*[!0-9]*) free=$(free_kb "$ROOT");; *) free=$((free + gain)); ESPFREE=$free;; esac
    fi
  fi
  [ -n "$free" ] && [ "$free" -ge "$need" ] || stop "the startup partition (the small EFI partition OpenCore starts from, $ROOT - not the disk macOS is on) has $(( ${free:-0} / 1024 )) MB free and the new macOS 27 copy needs $((need / 1024)) MB. Nothing was changed"
  SCR="$EFI/.golden-gate-scratch"; rm -rf "$SCR" "${EFI:?}/$RENEWED"
  mkdir "$SCR" && cp -R "$EFI/$KEPT" "$SCR/OC" || { rm -rf "$SCR"; stop "could not copy the startup files. EFI/OC is unchanged"; }
  stage_path
  # The kind of machine (battery, graphics) is read from macOS 15 or 26. From macOS 27 it is not read again:
  # a model of the table that the startup files in use already carry is kept, with its board ID.
  from_ok || KEEPMODEL=$(pex PlatformInfo.Generic.SystemProductName "$EFI/OC/config.plist")
  # Which graphics path a PC takes is read from the macOS that is running. For an NVIDIA card it is the card alone
  # that decides, so macOS 27 gives the answer macOS 26 gave. For the other paths it is not known to, so from
  # macOS 27 they are refused, never guessed.
  # A real Mac on Apple's graphics drivers is known from its own record too (stage_path reads the Apple package's
  # list on this macOS 27), and its kept files at EFI/OC-26 are the Mac's own OpenCore config, so it is renewed here.
  [ "$GFX" = nvidia ] || { [ "$GFX" = apple ] && is_mac_efi; } || from_ok || { rm -rf "$SCR"; stop "on this PC's graphics the startup files are renewed from macOS 26: start macOS 26 and update there. Nothing was changed"; }
  apply_kit "$SCR/OC" || { rm -rf "$SCR"; stop "the macOS 27 startup files could not be made again ($WHY). EFI/OC is unchanged"; }
  carry_user_startup "$EFI/OC/config.plist" "$SCR/OC" || { rm -rf "$SCR"; stop "the user's own startup additions could not be carried over. EFI/OC is unchanged"; }
  one_clock "$SCR/OC" || { rm -rf "$SCR"; stop "the clock driver could not be chosen ($WHY). EFI/OC is unchanged"; }
  # A real Mac keeps the platform driver, the exec hook and the boot arguments it already starts macOS 27 with. The
  # kit's builds of those two are made for PCs; on a Mac Pro 6,1 they stopped macOS 27 before its first log line,
  # while the Mac's own pair, with the kit's graphics and system files, started it with its desktop and network.
  if [ "${EFIKIND:-}" = mac ]; then
    # efiruntime too: the build that starts macOS 27 on a Mac's own firmware (an EFI 1.10 table on a Mac Pro 6,1) is
    # the one the Mac already runs.
    for k in A2XACPIPlatform.kext a2x_exec_hook.kext efiruntime.kext; do
      if [ -d "$EFI/OC/Kexts/$k" ] && [ -d "$SCR/OC/Kexts/$k" ]; then
        rm -rf "$SCR/OC/Kexts/$k" && cp -R "$EFI/OC/Kexts/$k" "$SCR/OC/Kexts/" || { rm -rf "$SCR"; stop "could not keep this Mac's own $k. EFI/OC is unchanged"; }
        note "kept this Mac's own $k"
      fi
    done
    mba=$(pex "NVRAM.Add.$NV.boot-args" "$EFI/OC/config.plist") || mba=""
    if [ -n "$mba" ]; then
      # a2xbusydump reads a Mac Pro 6,1 USB controller at a fixed address; on any other Mac that address can be RAM
      if [ "$(sysctl -n hw.model 2>/dev/null)" != MacPro6,1 ]; then
        s=""; for t in $mba; do case "$t" in a2xbusydump*) ;; *) s="$s $t";; esac; done; mba=${s# }
      fi
      # kept, with what macOS 27 needs added: a Mac set up before this was known lacks it in the files in use too
      mba=$(need27_args "$mba")
      plutil -replace "NVRAM.Add.$NV.boot-args" -string "$mba" "$SCR/OC/config.plist" || { rm -rf "$SCR"; stop "could not keep this Mac's boot arguments. EFI/OC is unchanged"; }
      note "kept this Mac's own boot arguments"
    fi
    # The boot loader patches (board ID, logo) are turned off for a first macOS 27 setup, since one iMac hung with
    # them on. A Mac that already starts macOS 27 with its own setting keeps that setting: a Mac Pro 6,1 starts with
    # the board ID patch on, and a renewal must not change how a working Mac starts.
    bp=0
    while plutil -extract "Booter.Patch.$bp" xml1 -o - "$SCR/OC/config.plist" >/dev/null 2>&1; do
      bc=$(pex "Booter.Patch.$bp.Comment" "$SCR/OC/config.plist") || bc=""
      case "$bc" in *"Skip Board ID"*|*SkipLogo*)
        op=0; own=""
        while plutil -extract "Booter.Patch.$op" xml1 -o - "$EFI/OC/config.plist" >/dev/null 2>&1; do
          [ "$(pex "Booter.Patch.$op.Comment" "$EFI/OC/config.plist")" = "$bc" ] && { own=$(pex "Booter.Patch.$op.Enabled" "$EFI/OC/config.plist"); break; }
          op=$((op + 1))
        done
        case "$own" in true|false)
          if [ "$(pex "Booter.Patch.$bp.Enabled" "$SCR/OC/config.plist")" != "$own" ]; then
            plutil -replace "Booter.Patch.$bp.Enabled" -bool "$own" "$SCR/OC/config.plist" || { rm -rf "$SCR"; stop "could not keep this Mac's boot loader patch '$bc'. EFI/OC is unchanged"; }
            note "kept this Mac's own setting of the boot loader patch '$bc' ($own)"
          fi;;
        esac;;
      esac
      bp=$((bp + 1))
    done
  fi
  mv "$EFI/OC" "$EFI/$RENEWED" || { rm -rf "$SCR"; stop "could not set the startup files in use aside. Nothing was changed"; }
  mv "$SCR/OC" "$EFI/OC" || { mv "$EFI/$RENEWED" "$EFI/OC"; rm -rf "$SCR"; stop "the new startup files could not be put in place; the ones in use are back"; }
  STATE_KIT=$want
  write_state active "$(pex driver "$EFI/$STATE")" "$(pex driver_installer "$EFI/$STATE")" "$(pex system "$EFI/$STATE")" \
    || { rm -rf "$EFI/OC"; mv "$EFI/$RENEWED" "$EFI/OC"; rm -rf "$SCR"; stop "could not record the change; the startup files in use are back"; }
  # The startup files that were in use are kept, not deleted: they move to EFI/NullMoth-backups/OC-<date>, the two
  # newest such folders are kept, and the folder is named to the user. A hand-made change on a Mac is never lost.
  rm -rf "$SCR"; BK="NullMoth-backups/OC-$(date +%Y%m%d-%H%M%S)"
  if mkdir -p "$EFI/NullMoth-backups" && mv "$EFI/$RENEWED" "$EFI/$BK"; then
    ls -1d "$EFI"/NullMoth-backups/OC-* 2>/dev/null | sort -r | tail -n +3 | while IFS= read -r old; do rm -rf "$old"; done
    note "BACKUP the startup files that were in use are kept at EFI/$BK on the startup partition"
  else
    note "BACKUP the startup files that were in use are kept at EFI/$RENEWED on the startup partition"
  fi
  ok "the macOS 27 startup files are now this kit's; macOS 26's are still kept at EFI/$KEPT. Restart to use them"
  [ -z "$BARKEPT" ] || note "GPU BAR: the setting in the macOS 27 startup files is kept (ResizeAppleGpuBars $BARKEPT); without one 1401 sets 8"
  [ $((PATCH_ON + PATCH_OWN)) = 0 ] || note "kernel patches for macOS 27: $PATCH_ON carried as they are$([ $PATCH_OWN = 0 ] || echo ", $PATCH_OWN replaced by the kit's own")"
  [ "$PATCH_AMD" = 0 ] || note "kernel patches for macOS 27: $PATCH_AMD of the kit's own added for this AMD processor (the non-monotonic time checks)"
  echo "RESULT ok"; exit 0;;

drivers)
  # The drivers of this PC's own build on macOS 27: which are on, which are off, and the user's own choices. Without
  # an option it lists. --off NAME stops one driver at macOS 26; --off unproven does that for every driver that is on
  # without having been proven on macOS 27 (the way back into macOS 27 after a start that did not reach the
  # desktop); --on NAME takes a choice back, or turns on a driver the kit only allows to be tried. The choice is
  # kept on the startup partition, so staging again or renewing the startup files keeps it, and every change is
  # written to a log there that the log collector sends.
  state_or_stop
  [ "$ST" != none ] || stop "there are no macOS 27 startup files on this partition yet. Nothing was changed"
  if [ "$ST" = active ]; then T=OC; else T=$STAGED; fi
  AC="$EFI/$T/config.plist"; [ -f "$AC" ] || stop "the macOS 27 startup files have no config. Nothing was changed"
  if [ -z "$DRVOFF" ] && [ -z "$DRVON" ]; then
    n=$(cget Kernel.Add) || n=0; i=0
    while [ "$i" -lt "$n" ]; do
      name=$(bundle_at "$i")
      if [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -n "$(cget "Kernel.Add.$i.ExecutablePath")" ] && ! kit_brings "$name"; then
        if reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")"; then on=on; else on=off; fi
        verb=$(choice_of "$name")
        if in_kit_list try_27 "$name"; then kind="not proven on macOS 27"
        elif in_kit_list may_27 "$name"; then kind="held back, may be tried"
        elif in_kit_list known_27 "$name"; then kind="known on macOS 27"
        else kind="never run on macOS 27"; fi
        echo "DRIVER $name|$on|$kind|${verb:+your choice: $verb}"
      fi
      i=$((i + 1)); done
    echo "RESULT ok"; exit 0
  fi
  [ $CONFIRM = 1 ] || stop "a driver is turned on or off only when you confirm it. Nothing was changed"
  [ -z "$DRVOFF" ] || [ -z "$DRVON" ] || stop "turn drivers on or off, not both at once. Nothing was changed"
  want="$DRVOFF$DRVON"; safe "$want" || stop "that is not a driver's name. Nothing was changed"
  names=""
  if [ "$DRVOFF" = unproven ]; then
    n=$(cget Kernel.Add) || n=0; i=0
    while [ "$i" -lt "$n" ]; do
      name=$(bundle_at "$i")
      if [ "$(cget "Kernel.Add.$i.Enabled")" = true ] && [ -n "$(cget "Kernel.Add.$i.ExecutablePath")" ] && ! kit_brings "$name" \
         && reaches_27 "$(cget "Kernel.Add.$i.MaxKernel")" && { in_kit_list try_27 "$name" || in_kit_list may_27 "$name"; }; then names="$names$name
"; fi
      i=$((i + 1)); done
    [ -n "$names" ] || { ok "no driver is on for macOS 27 without having been proven there"; echo "RESULT ok"; exit 0; }
  elif [ "$DRVON" = all ]; then
    # every "off" choice is taken back at once: the drivers go back to what the kit does by default
    [ ! -f "$EFI/$CHOICES" ] || names=$(awk -F'\t' '$1 == "off" { print $2 }' "$EFI/$CHOICES")
    [ -n "$names" ] || { ok "no driver is off by your choice"; echo "RESULT ok"; exit 0; }
    names="$names
"
  else
    index_of "$want" >/dev/null || stop "this PC's startup files have no driver named $want. Nothing was changed"
    ! kit_brings "$want" || stop "$want is part of macOS 27 support itself and cannot be turned off here. Nothing was changed"
    if [ -n "$DRVON" ] && [ -z "$(choice_of "$want")" ] && ! in_kit_list may_27 "$want" && ! apu_plugin_at "$(index_of "$want")"; then
      stop "$want is not a driver that may be turned on for macOS 27: it was never run there, or it needs something macOS 27 does not have. Nothing was changed"; fi
    names="$want
"
  fi
  # the choices file is written first as a copy, then the config as a copy; both go into place only when both are whole
  CF="$EFI/$CHOICES"; [ ! -L "$CF" ] || stop "the record of driver choices is a link. Nothing was changed"
  { [ ! -f "$CF" ] || cat "$CF"; } > "$CF.new" || stop "the record of driver choices could not be written. Nothing was changed"
  while IFS= read -r nm; do [ -n "$nm" ] || continue
    awk -F'\t' -v k="$nm" '$2 != k' "$CF.new" > "$CF.new2" && mv -f "$CF.new2" "$CF.new" || { rm -f "$CF.new" "$CF.new2"; stop "the record of driver choices could not be written. Nothing was changed"; }
    if [ -n "$DRVOFF" ]; then printf 'off\t%s\n' "$nm" >> "$CF.new"
    elif [ "$DRVON" != all ] && { in_kit_list may_27 "$nm" || apu_plugin_at "$(index_of "$nm")"; }; then printf 'on\t%s\n' "$nm" >> "$CF.new"; fi
  done <<EOT
$names
EOT
  LIVE=$AC; cp "$LIVE" "$LIVE.new" || { rm -f "$CF.new"; stop "the config could not be copied. Nothing was changed"; }
  OLDCF="$EFI/$CHOICES.old"; rm -f "$OLDCF"; [ ! -f "$CF" ] || cp "$CF" "$OLDCF"
  mv -f "$CF.new" "$CF" || { rm -f "$LIVE.new" "$CF.new"; stop "the record of driver choices could not be put in place. Nothing was changed"; }
  AC="$LIVE.new"
  if apply_choices && plutil -lint "$AC" >/dev/null 2>&1 && mv -f "$AC" "$LIVE"; then rm -f "$OLDCF"
  else rm -f "$LIVE.new"; if [ -f "$OLDCF" ]; then mv -f "$OLDCF" "$CF"; else rm -f "$CF"; fi
    stop "the config could not be changed ($WHY); the choices are as they were. Nothing was changed"; fi
  while IFS= read -r nm; do [ -n "$nm" ] || continue
    if [ -n "$DRVOFF" ]; then ok "$nm is off for macOS 27 (it still loads on macOS 26)"; drv_log "off $nm (macOS 27 startup files: $ST)"
    else ok "$nm is on for macOS 27"; drv_log "on $nm (macOS 27 startup files: $ST)"; fi
  done <<EOT
$names
EOT
  note "restart into macOS 27 to use this. To report a driver that stopped macOS 27, press Send logs from macOS 26: the report carries this record and what macOS 27 left behind"
  echo "RESULT ok"; exit 0;;

laid)
  # Whether the volumes the install step recorded are there and hold macOS 27. The one-button run asks this so that
  # a second run does not lay macOS 27 down again. The install step leaves both volumes unmounted, so they are
  # mounted here to be read: without that a finished lay-down looked like none, and the second run stopped on it.
  if mac27_volumes mount; then
    case "$(pex ProductVersion "$SYS/System/Library/CoreServices/SystemVersion.plist")" in
      27.*) ok "macOS 27 is already on its own volumes"; echo "RESULT ok"; exit 0;; esac
  fi
  note "macOS 27 is not laid down yet"; echo "RESULT stop"; exit 1;;

installer)
  # macOS 27 goes on its own volumes beside macOS 26, laid down by the kit's script from Apple's restore image (Apple's
  # installer does not run on an Intel PC). The script's own dry run goes first; a refusal there changes nothing.
  # By default the new system has no account and starts at Apple's Setup Assistant, like a new Mac.
  from_26_or_stop "macOS 27 is laid down"
  laydown_or_stop
  [ -z "$ACCOUNT" ] || printf '%s\n' "$ACCOUNT" | grep -Eq '^[A-Za-z0-9._-]{1,64}$' || stop "the account to bring over has a name this step will not pass on. Nothing was changed"
  if [ -n "$ACCOUNT" ]; then set -- --user "$ACCOUNT"; else set -- --no-user; fi
  # The size the user chose for macOS 27, when they chose one: the system itself is a fixed SYSTEM_GB, and the rest is
  # the most its data volume may grow to. Without a choice it shares the disk's free space with this macOS.
  if [ -n "${SIZE_GB:-}" ]; then
    printf '%s' "$SIZE_GB" | grep -Eq '^[0-9]{2,4}$' && [ "$SIZE_GB" -ge "$SIZE_MIN_GB" ] && [ "$SIZE_GB" -le 4096 ] \
      || stop "the size for macOS 27 must be a whole number of GB, $SIZE_MIN_GB or more. Nothing was changed"
    set -- "$@" --data-quota-gb $((SIZE_GB - SYSTEM_GB))
  fi
  if [ -f "$KCWORK/BootKernelExtensions.kc" ] && [ -f "$KCWORK/SystemKernelExtensions.kc" ]; then
    # only the two files the collections step made, in a folder nobody but root could have written since
    kc_folder_trusted || stop "the folder with the kernel collections ($KCWORK) is not one only root can write. Nothing was changed"
    [ ! -L "$KCWORK/BootKernelExtensions.kc" ] && [ ! -L "$KCWORK/SystemKernelExtensions.kc" ] && [ -f "$GGDIR/kernel-collections.sha256" ] && [ ! -L "$GGDIR/kernel-collections.sha256" ] \
      && [ "$(kc_sums)" = "$(cat "$GGDIR/kernel-collections.sha256")" ] \
      || stop "the kernel collections in $KCWORK are not the ones the collections step made (their checksums are not the recorded ones): make them again. Nothing was changed"
    set -- "$@" --kernel-collections "$KCWORK"
  elif [ -f "$LDIR/make-kernel-collections.sh" ]; then stop "the kernel collections have not been made yet: make them first (the step before this one); macOS 27 cannot start without them. Nothing was changed"
  else note "this kit cannot make kernel collections: macOS 27 will be laid down complete except for them, and cannot start until they are placed"; fi
  step "Checking that macOS 27 can be laid down (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  run_kit "$LDIR/$linst" "$@" --dry-run
  [ "$RC" != 3 ] || system_stop "$SYSWHY"
  [ "$RC" = 0 ] || stop "the lay-down step refused its dry run. Nothing was changed"
  step "Laying macOS 27 down on its own volumes (downloads Apple's restore image, about 26 GB)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  # The real run's lines are also kept on their own, beside the step log (the newest run only, its last 1 MB), and
  # a copy goes onto the new data volume, so that what laid a system down can be read from either side.
  LAYLOG="$GGDIR/laydown.log"; [ -w "$GGDIR" ] || stop "the folder for Golden Gate's records ($GGDIR) cannot be written. Nothing was changed"
  LAYOUT="$PRIV/laydown-run.txt"
  run_kit_program "$LDIR/$linst" "$@" --apply 2>&1 | tee "$LAYOUT"; rc=${PIPESTATUS[0]}
  if [ "$LAYLOG" != /dev/null ]; then tail -c 1048576 "$LAYOUT" > "$LAYLOG.cap" 2>/dev/null && mv -f "$LAYLOG.cap" "$LAYLOG"; fi
  [ "$rc" != 3 ] || system_stop "$(sed -n 's/^SYSTEM: //p' "$LAYOUT" | tail -n 1)"
  [ "$rc" = 0 ] || stop "the lay-down step stopped; see its lines above. This macOS and its volumes are untouched"
  # The two volumes it made are recorded by their identifiers: the lay-down's last line names their devices, and
  # diskutil gives each device's volume identifier. Every later step finds macOS 27 through this record alone.
  sv=$(sed -n "s/^OK  *macOS .* is on '.*' (\\(disk[0-9]*s[0-9]*\\)) with data volume '.*' (\\(disk[0-9]*s[0-9]*\\)), group .*/\\1/p" "$LAYOUT" | tail -n 1)
  dv=$(sed -n "s/^OK  *macOS .* is on '.*' (\\(disk[0-9]*s[0-9]*\\)) with data volume '.*' (\\(disk[0-9]*s[0-9]*\\)), group .*/\\2/p" "$LAYOUT" | tail -n 1)
  su=$(vfield "$("$DISKUTIL" info -plist "${sv:-none}" 2>/dev/null)" VolumeUUID); du=$(vfield "$("$DISKUTIL" info -plist "${dv:-none}" 2>/dev/null)" VolumeUUID)
  [ -n "$su" ] && [ -n "$du" ] || stop "macOS 27 was laid down, but its two volumes could not be read back from the lay-down's last line; the later steps cannot find it. Send the logs"
  printf 'system %s\ndata %s\n' "$su" "$du" > "$GGDIR/macos27-volumes.new" && mv -f "$GGDIR/macos27-volumes.new" "$GGDIR/macos27-volumes" \
    || stop "macOS 27 was laid down, but the record of its volumes could not be written in $GGDIR"
  # a copy of the lay-down's lines goes onto the new data volume, written as carefully as anything root puts there
  if mac27_volumes mount && [ "$LAYLOG" != /dev/null ]; then put_on_data "$LAYLOG" Library/NullMoth/golden-gate/laydown.log || note "the lay-down's log could not be copied onto the new data volume; it is in $LAYLOG"; fi
  ok "macOS 27 is on its own volumes. Next: Set up macOS 27 (the system package and the driver), before its first start"
  echo "RESULT ok"; exit 0;;

collections)
  # The Intel kernel collections for macOS 27, made by the kit's maker (Apple ships none): its dry run, then its
  # real run, into a folder only root can write. Both files must be there afterwards; the install step hands the
  # folder to the lay-down. A kit without the maker stops here.
  from_26_or_stop "the kernel collections are made"
  laydown_or_stop
  KM="$LDIR/make-kernel-collections.sh"
  [ -f "$KM" ] && [ ! -L "$KM" ] || stop "this v3 kit cannot make the Intel kernel collections for macOS 27 yet. Nothing was changed"
  # The folder is one only root can write, all the way up: what is left in it is handed to the lay-down as the
  # kernel macOS 27 starts from. A folder someone else made or could write is refused, never used.
  # (made here when it is not there; one that is already there is judged as it is, never adjusted to pass)
  [ -d "$KCWORK" ] || { mkdir -p "$KCWORK" 2>/dev/null && chmod 755 "$KCWORK"; } || stop "could not make the folder for the kernel collections ($KCWORK). Nothing was changed"
  kc_folder_trusted || stop "the folder for the kernel collections ($KCWORK) is not one only root can write. Nothing was changed"
  step "Checking that the kernel collections can be made (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  run_kit "$KM" --out "$KCWORK" --dry-run
  [ "$RC" != 3 ] || system_stop "$SYSWHY"
  [ "$RC" = 0 ] || stop "the kernel collections maker refused its dry run. Nothing was changed"
  step "Making the Intel kernel collections for macOS 27"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  run_kit "$KM" --out "$KCWORK" --apply
  [ "$RC" != 3 ] || system_stop "$SYSWHY"
  [ "$RC" = 0 ] || stop "the kernel collections could not be made; see the lines above"
  [ -f "$KCWORK/BootKernelExtensions.kc" ] && [ ! -L "$KCWORK/BootKernelExtensions.kc" ] && [ -f "$KCWORK/SystemKernelExtensions.kc" ] && [ ! -L "$KCWORK/SystemKernelExtensions.kc" ] \
    || stop "the maker finished without leaving both kernel collections in $KCWORK"
  # their checksums are recorded now and asked for again by the install step, so that it hands over these two files
  # and nothing put there since (the maker itself only finishes on the two known collections)
  kc_folder_trusted && kc_sums > "$GGDIR/kernel-collections.sha256.new" && [ -s "$GGDIR/kernel-collections.sha256.new" ] \
    && mv -f "$GGDIR/kernel-collections.sha256.new" "$GGDIR/kernel-collections.sha256" || stop "the kernel collections were made, but their checksums could not be recorded in $GGDIR"
  ok "the kernel collections are in $KCWORK"
  echo "RESULT ok"; exit 0;;

finish)
  # Hands over to the kit's system installer and then its v3 driver installer, which run from macOS 26 against the
  # macOS 27 volumes. Both dry runs go first and a refusal in either stops before anything is changed.
  state_or_stop
  # Staged is enough: the packages go on before the startup files are switched, so that macOS 27 never starts bare.
  [ "$ST" = staged ] || [ "$ST" = active ] || stop "the macOS 27 startup files are not staged yet (state: $ST). Nothing was changed"
  from_26_or_stop "the macOS 27 driver is set up"
  # The installers and their payloads are run from the private copy of the trusted kit. The copy on the startup
  # partition is never run: that partition has no owners or permissions, so anything on it could have been changed.
  packages_or_stop; ai_args
  mac27_volumes mount || stop "$WHY. Nothing was changed"
  case "$(pex ProductVersion "$SYS/System/Library/CoreServices/SystemVersion.plist")" in 27.*) ;;
    *) stop "the volume this app laid down does not hold macOS 27. Nothing was changed";; esac
  [ -d "$DATA/Library" ] && [ ! -L "$DATA/Library" ] || stop "the macOS 27 data volume ($DATA) has no Library folder of its own. Nothing was changed"
  owners_or_stop
  kc_refresh || stop "$WHY. The system package and driver were not installed"
  legacy_prepare
  # The board ID the system installer writes to the new system follows the model the macOS 27 config carries (staged,
  # or active once the startup files are switched). A real Mac's own model has no row, so A2X_BOARD is left unset and
  # the installer uses the kit's default board.
  case "$ST" in active) A2XBOARD=$(board_of_model "$(pex PlatformInfo.Generic.SystemProductName "$C")");;
    *) A2XBOARD=$(board_of_model "$(pex PlatformInfo.Generic.SystemProductName "$EFI/$STAGED/config.plist")");; esac
  step "Checking the macOS 27 system install (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  /usr/bin/env ${A2XBOARD:+A2X_BOARD=$A2XBOARD} /bin/bash "$SPAY/$sinst" --payload "$SPAY" --system "$SYS" --data "$DATA" --esp "$ROOT" --dry-run || stop "the v3 system installer refused its dry run. Nothing was changed"
  step "Checking the macOS 27 driver install (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  fin_driver() { kdk_args "$@"; GG_EFIKIND=$(is_mac_efi && echo mac || echo pc) /bin/bash "$PAY/$inst" --payload "$PAY" --system "$SYS" --data "$DATA" --esp "$ROOT" ${AIARGS[@]+"${AIARGS[@]}"} ${KARGS[@]+"${KARGS[@]}"} "$@"; }
  driver_dry_or_stop fin_driver
  step "Installing the macOS 27 system package"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  /usr/bin/env ${A2XBOARD:+A2X_BOARD=$A2XBOARD} /bin/bash "$SPAY/$sinst" --payload "$SPAY" --system "$SYS" --data "$DATA" --esp "$ROOT" --apply || stop "the v3 system installer stopped; see its lines above. The driver was not installed"
  report_choice "$DATA"
  step "Installing the macOS 27 driver"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. The system package is installed; the driver is not"
  kdk_args --apply
  GG_EFIKIND=$(is_mac_efi && echo mac || echo pc) /bin/bash "$PAY/$inst" --payload "$PAY" --system "$SYS" --data "$DATA" --esp "$ROOT" ${AIARGS[@]+"${AIARGS[@]}"} ${KARGS[@]+"${KARGS[@]}"} --apply || stop "the v3 driver installer stopped; see its lines above"
  # Which kit set it up is left on the new system, for the log collector there: the kit's name and its manifest's checksum.
  KR=$(mktemp -t 1401-kit-record) || KR=""
  if [ -n "$KR" ]; then
    printf 'kit %s, manifest md5 %s\n' "$(kv kit)" "$(md5 -q "$KIT/$MANIFEST" 2>/dev/null)" > "$KR"
    put_on_data "$KR" Library/NullMoth/golden-gate/kit.txt || note "the kit's name could not be recorded on the new data volume"
    rm -f "$KR"
  fi
  ok "the macOS 27 system package and driver are set up. Restart and choose macOS 27"
  echo "RESULT ok"; exit 0;;

local)
  # The same two installers on macOS 27 itself, against the macOS that is running. Nothing on the startup partition
  # is read or changed. Without --confirm only the two dry runs are made.
  [ -n "$MAJOR" ] || { MAJOR=$(sw_vers -productVersion 2>/dev/null); MAJOR=${MAJOR%%.*}; }
  [ "$MAJOR" = "${TARGET%%.*}" ] || stop "this step runs on macOS ${TARGET%%.*}; this Mac runs macOS ${MAJOR:-?}. Nothing was changed"
  packages_or_stop; ai_args
  # The board ID the system installer writes follows the model this macOS is running as (its SMBIOS model, which the
  # startup files set). A model this app does not set has no row, so A2X_BOARD is left unset and the installer keeps
  # the board the system already has. --model stands in for the running model in a test.
  lm=$MODELGIVEN; [ -n "$lm" ] || lm=$(sysctl -n hw.model 2>/dev/null); A2XBOARD=$(board_of_model "$lm")
  step "Checking the macOS 27 system install (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  /usr/bin/env ${A2XBOARD:+A2X_BOARD=$A2XBOARD} /bin/bash "$SPAY/$sinst" --payload "$SPAY" --dry-run || stop "the v3 system installer refused its dry run. Nothing was changed"
  step "Checking the macOS 27 driver install (dry run)"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  # The package for Apple's own drivers names its volumes and the startup partition (it is written for the finish
  # step, where macOS 27 is not the running system); on macOS 27 itself both volumes are the running system.
  # DARGS is set on each run, so after a change of package (driver_dry_or_stop) the install below uses the new one's.
  local_driver() { DARGS=(); apple_pkg && DARGS=(--system / --data / --esp "$ROOT")
    kdk_args "$@"; GG_EFIKIND=$(machine_kind) /bin/bash "$PAY/$inst" --payload "$PAY" ${DARGS[@]+"${DARGS[@]}"} ${AIARGS[@]+"${AIARGS[@]}"} ${KARGS[@]+"${KARGS[@]}"} "$@"; }
  driver_dry_or_stop local_driver
  [ $CONFIRM = 1 ] || { ok "both installers passed their dry runs. Nothing was changed"; echo "RESULT ok"; exit 0; }
  step "Installing the macOS 27 system package"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. Nothing was changed"
  /usr/bin/env ${A2XBOARD:+A2X_BOARD=$A2XBOARD} /bin/bash "$SPAY/$sinst" --payload "$SPAY" --apply || stop "the v3 system installer stopped; see its lines above. The driver was not installed"
  # Apple's drivers are linked against the kernel collections macOS 27 has. A Mac set up by an older kit can still have
  # that kit's pair (the Mac Pro had Beta 3's, whose system collection does not match its boot collection: kmutil
  # refused the link), and finish, which refreshes them, runs from Tahoe. So here too the pair is made this kit's
  # first; it takes effect at the restart this step ends with. The PC package swaps its own pair.
  if apple_pkg; then
    SYS=/; SYSID=$(vfield "$("$DISKUTIL" info -plist / 2>/dev/null)" DeviceIdentifier)
    mount | grep -q ' on / (.*read-only' && /sbin/mount -uw / 2>/dev/null
    mount | grep -q ' on / (.*read-only' && stop "the system volume could not be made writable. The system package is installed; the driver is not"
    kc_refresh || stop "$WHY. The system package is installed; the driver is not"
  fi
  step "Installing the macOS 27 driver"
  tree_trusted "$KIT" || stop "the private copy of the v3 kit changed. The system package is installed; the driver is not"
  kdk_args --apply
  GG_EFIKIND=$(machine_kind) /bin/bash "$PAY/$inst" --payload "$PAY" ${DARGS[@]+"${DARGS[@]}"} ${AIARGS[@]+"${AIARGS[@]}"} ${KARGS[@]+"${KARGS[@]}"} --apply || stop "the v3 driver installer stopped; see its lines above"
  ok "the macOS 27 system package and driver are set up. Restart to finish"
  echo "RESULT ok"; exit 0;;
esac
}
main "$@"
