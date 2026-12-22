#!/bin/bash
# install-igpu.sh - macOS 27.2 on a PC whose only graphics is a built-in AMD or Intel GPU (the kit's "test" graphics
# path). Puts the AMD/Intel driver built for macOS 27 (NMXGPU, and with --accel its Metal accelerator NMXAccel and the
# Vulkan drivers the Metal plugin runs on it) on the macOS 27 volumes, with the GPU firmware the driver loads, and links
# the auxiliary kernel collection on this machine against the macOS 27.2 boot and system collections that were laid
# down.
#
#   sudo bash install-igpu.sh --payload <this folder> --system "/Volumes/<name>" --data "/Volumes/<name> - Data"
#        [--esp <partition>] [--accel] [--dry-run | --apply | --uninstall]
#
# Run from macOS 15 or 26 (Golden Gate's finish step does that). No mode word is a dry run. --esp is accepted and not
# used. Code 0 done or clean dry run, 1 refused or failed, 2 unknown option.
#
# Staging, and why --accel is off by default: on macOS 27.2 a window server that finds an accelerator without display
# pipe capabilities picks the software compositor with no destination and the session dies (measured with the NVIDIA
# driver). The first start uses NMXGPU alone: its framebuffer, composited in software. --accel is for the step after
# that, and only together with boot-arg nmxfb_pipe=1: NMXAccel then gives NMXGPU's framebuffer a display pipe, keeps the
# Metal plugin name back until the window server's start gate has armed it, and the gate turns CoreDisplay's switch for
# the vendor on (or off, when the arm fails). Without the boot-arg NMXAccel is a Metal device for apps only.
#
# Rules it keeps (the same as the kit's other installers):
#  - Every payload file is checked against MANIFEST before anything is touched.
#  - A file it adds is listed in added.list under <data>/Library/NullMoth/golden-gate/igpu; a file it replaces is kept
#    first under .../igpu/orig/<path>. --uninstall removes the added files and puts the kept ones back.
#  - The collection is linked in a private folder and placed only when kmutil linked it and every wanted extension is
#    in it. The firmware is placed only when every file matches the list. A failure changes nothing on the volumes.
set -u
PATH=/usr/bin:/bin:/usr/sbin:/sbin; export PATH
HERE=$(cd "$(dirname "$0")" && pwd)
PAYLOAD=$HERE; SYS=""; DATA=""; MODE="--dry-run"; ACCEL=0
WANT_BUILD=26B123
# test-hook-begin
KMUTIL=/usr/bin/kmutil
VENDORS=""           # "1002 8086": the vendors of this machine's display devices, in place of reading the registry
FWFROM=""            # a folder laid out like linux-firmware, in place of the running system's copy and the network
NOFETCH=0            # 1: never use the network (tests)
# test-hook-end
while [ $# -gt 0 ]; do case "$1" in
  --payload) PAYLOAD=${2:-}; shift;; --system) SYS=${2:-}; shift;; --data) DATA=${2:-}; shift;; --esp) shift;;
  --accel) ACCEL=1;;
  --dry-run|--apply|--uninstall) MODE=$1;;
  # test-hook-begin
  --kmutil) KMUTIL=${2:-}; shift;; --vendors) VENDORS=${2:-}; shift;; --fw-from) FWFROM=${2:-}; shift;; --no-fetch) NOFETCH=1;;
  # test-hook-end
  *) echo "STOP unknown option $1"; exit 2;; esac; shift; done
# >>> common.sh kitsay
say() { echo "  $*"; }
die() { echo "STOP $*"; exit 1; }
# <<< common.sh kitsay
# >>> common.sh kcset
# The auxiliary kernel collection is ONE file shared by every NullMoth package (driver, igpu, apple). A package that links
# it from only its own extensions drops the ones an earlier package placed there, so each links the union. Before it
# writes anything it also refuses a union in which two different bundles define the same OSMetaClass: kmutil links such a
# collection without complaint and the kernel refuses it at start.
KC_NM=${KC_NM:-/usr/bin/nm}
KC_PB=/usr/libexec/PlistBuddy
kc_bundle_id() { "$KC_PB" -c 'Print :CFBundleIdentifier' "$1/Contents/Info.plist" 2>/dev/null; }
# kc_installed_kexts <data volume, or empty for the running system> <this package: driver|igpu|apple>: the extensions the
# OTHER packages placed in /Library/Extensions and that are still there, one folder per line
kc_installed_kexts() {
  local d=${1%/} me=$2 n st k
  for n in driver igpu apple; do
    [ "$n" = "$me" ] && continue
    st="$d/Library/NullMoth/golden-gate/$n/added.list"; [ -f "$st" ] || continue
    sed -E -n 's#^(D:)?(/Library/Extensions/[^/]+\.kext)(/.*)?$#\2#p' "$st"
  done | sort -u | while IFS= read -r k; do [ -d "$d$k" ] && printf '%s\n' "$d$k"; done
  return 0
}
# kc_classes <extension folder>: the OSMetaClass names its executable defines (the __ZN<n><Name>10gMetaClassE symbols)
kc_classes() {
  local exe
  exe=$("$KC_PB" -c 'Print :CFBundleExecutable' "$1/Contents/Info.plist" 2>/dev/null) || return 0
  [ -f "$1/Contents/MacOS/$exe" ] || return 0
  { "$KC_NM" -gU -arch x86_64 "$1/Contents/MacOS/$exe" 2>/dev/null || "$KC_NM" -gU "$1/Contents/MacOS/$exe" 2>/dev/null; } \
    | sed -E -n 's/^.* [A-Za-z] __ZN[0-9]+(.*)10gMetaClassE$/\1/p' | sort -u
}
# kc_clash_gate: extension folders on stdin, one per line. Prints one line per class that two different bundle ids define
# and returns 1; the same bundle id twice (one extension in two places) is not a clash.
kc_clash_gate() {
  local k id c
  while IFS= read -r k; do
    [ -d "$k" ] || continue; id=$(kc_bundle_id "$k"); [ -n "$id" ] || continue
    kc_classes "$k" | while IFS= read -r c; do printf '%s\t%s\t%s\n' "$c" "$id" "${k##*/}"; done
  done | sort -u | awk -F'\t' '{ if (($1 in id) && id[$1] != $2) { print nm[$1] " (" id[$1] ") and " $3 " (" $2 ") both define the class " $1; bad = 1 } else { id[$1] = $2; nm[$1] = $3 } } END { exit bad }'
}
# <<< common.sh kcset
# The AuxKC loader and its job under the kit's own names; the earlier Apple-named ones are removed by content.
. "$HERE/../driver/auxkcload-job.sh" || die "driver/auxkcload-job.sh is missing next to this folder"

[ -n "$SYS" ] && [ -d "$SYS/System/Library" ] || die "--system must name the mounted macOS 27 system volume"
[ -n "$DATA" ] && [ -d "$DATA" ] || die "--data must name the mounted macOS 27 data volume"
STATE="$DATA/Library/NullMoth/golden-gate/igpu"; ADDED="$STATE/added.list"; KEPT="$STATE/orig"
AUX="$DATA/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
PATHFILE="$DATA/Library/NullMoth/bringup/graphics-path"
BOOTKC="$SYS/System/Library/KernelCollections/BootKernelExtensions.kc"
SYSKC="$SYS/System/Library/KernelCollections/SystemKernelExtensions.kc"
KERNEL="$SYS/System/Library/Kernels/kernel"
FW="$DATA/Library/NullMoth/firmware"
P="$PAYLOAD/payload"; MAN="$PAYLOAD/MANIFEST"; FWMAN="$PAYLOAD/gpu-firmware.txt"

# added.list holds paths relative to the volume they are on, prefixed S: or D:, so a list made with the volumes mounted
# at one place still undoes the right files when they are mounted somewhere else
vol() { case "$1" in S:*) printf '%s%s' "$SYS" "${1#S:}";; D:*) printf '%s%s' "$DATA" "${1#D:}";; esac; }
rec() { local r; case "$1" in "$SYS"/*) r="S:${1#"$SYS"}";; "$DATA"/*) r="D:${1#"$DATA"}";; *) return 1;; esac
        mkdir -p "$STATE" && touch "$ADDED" && { grep -qxF "$r" "$ADDED" || echo "$r" >> "$ADDED"; }; }

if [ "$MODE" = "--uninstall" ]; then
  [ -f "$ADDED" ] || { echo "nothing recorded as installed"; echo "RESULT ok"; exit 0; }
  if mount | grep -F " on $SYS (" | grep -q 'read-only'; then /sbin/mount -uw "$SYS" 2>/dev/null; fi
  while IFS= read -r r; do [ -n "$r" ] || continue
    f=$(vol "$r") || continue; [ -n "$f" ] || continue
    rm -rf "$f" && say "removed $f"
    case "$r" in S:*) k="$KEPT/S${r#S:}";; *) k="$KEPT/D${r#D:}";; esac
    if [ -e "$k" ]; then mkdir -p "${f%/*}" && mv "$k" "$f" && say "put back $f"; fi
  done < "$ADDED"
  rm -f "$ADDED"
  # The collection is one file for every package: with another package's extensions still installed it is linked again
  # from them, and not left as the copy that was in place before this package.
  OTHERS=$(kc_installed_kexts "$DATA" igpu)
  if [ -n "$OTHERS" ]; then
    RW=$(mktemp -d -t gg-igpu-rm) && mkdir "$RW/repo" && rids=""
    while IFS= read -r k; do cp -RX "$k" "$RW/repo/" && rids="$rids -b $(kc_bundle_id "$k")"; done <<< "$OTHERS"
    # shellcheck disable=SC2086
    if "$KMUTIL" create -n aux --allow-missing-kdk --kernel "$KERNEL" -B "$BOOTKC" -S "$SYSKC" --repository "$RW/repo" --explicit-only $rids -A "$RW/aux.kc" > "$RW/kmutil.log" 2>&1 \
       && [ -f "$RW/aux.kc" ] && cp -X "$RW/aux.kc" "$AUX.gg-new" && chmod 744 "$AUX.gg-new" && mv -f "$AUX.gg-new" "$AUX"; then
      say "relinked the collection for the extensions of the other packages"
    else
      echo "NOTE could not relink the collection for the other packages' extensions ($(printf '%s' "$OTHERS" | tr '\n' ' ')); the one in place is from before this package. Install one of those packages again to rebuild it"
    fi
    rm -rf "$RW"
  fi
  echo "RESULT ok"; exit 0
fi

echo "STEP the payload"
[ -f "$MAN" ] && [ -d "$P" ] && [ -f "$FWMAN" ] || die "the payload is incomplete (MANIFEST, payload/, gpu-firmware.txt)"
bad=0; n=0
# shellcheck disable=SC2034 # assigned on purpose (a read field that is skipped, or a value kept for the log)
while read -r kind mode sum path; do
  case "$kind" in F) ;; *) continue;; esac
  n=$((n + 1))
  [ -f "$P$path" ] || { echo "  missing $path"; bad=1; continue; }
  [ "$(md5 -q "$P$path")" = "$sum" ] || { echo "  changed $path"; bad=1; }
done < "$MAN"
[ "$bad" = 0 ] && [ "$n" -gt 0 ] || die "the payload does not match MANIFEST ($n files listed)"
say "$n files match MANIFEST"
[ -d "$P/Library/Extensions/NMXGPU.kext" ] || die "the payload has no NMXGPU.kext"
if [ "$ACCEL" = 1 ]; then [ -d "$P/Library/Extensions/NMXAccel.kext" ] || die "--accel, but the payload has no NMXAccel.kext"; fi

echo "STEP the macOS 27 volumes"
b=$(/usr/libexec/PlistBuddy -c 'Print :ProductBuildVersion' "$SYS/System/Library/CoreServices/SystemVersion.plist" 2>/dev/null)
[ "$b" = "$WANT_BUILD" ] || die "the system volume holds build ${b:-?}; this package is for $WANT_BUILD"
for f in "$BOOTKC" "$SYSKC" "$KERNEL"; do [ -f "$f" ] || die "not found: $f (macOS 27 must be laid down first)"; done
# The package carries the loader at the kit's own path, and earlier kits carried it at the old Apple-style one.
# install-driver.sh:524 looks it up the same way. A kit since Beta 8 has only the first, so looking only at the second
# made this package refuse every install (field: that refusal, 8 times in 12-09..12-14).
LOADER="$PAYLOAD/../driver/payload$(aux_bin_path)"
[ -f "$LOADER" ] || LOADER="$PAYLOAD/../driver/payload$(aux_old_bin_path)"
[ -f "$LOADER" ] || die "the kit's collection loader is not beside this package (driver/payload)"
# NMXAudio rides in the same collection: on an iGPU-only PC it is the sound driver as much as on an NVIDIA one
AUDIO="$PAYLOAD/../driver/payload/Library/Extensions/NMXAudio.kext"
say "boot and system collections, kernel and loader are present"

echo "STEP this machine's graphics"
if [ -z "$VENDORS" ]; then
  VENDORS=$(ioreg -r -c IOPCIDevice -l -w0 2>/dev/null | LC_ALL=C awk -F'<|>' '
    function out() { if (c == "03" && (v == "0210" || v == "8680")) print (v == "0210" ? "1002" : "8086") }
    /\+-o / { out(); c = ""; v = "" }
    /"vendor-id" =/ { v = substr($2, 1, 4) } /"class-code" =/ { c = substr($2, 5, 2) }
    END { out() }' | sort -u | tr '\n' ' ')
fi
VENDORS=$(printf '%s' "$VENDORS" | tr -s ' ')
[ -n "${VENDORS// /}" ] || die "no AMD or Intel display device found; this package is for a PC with built-in AMD or Intel graphics"
say "AMD/Intel display vendors: $VENDORS"
FWDIRS="LICENSES/"
for v in $VENDORS; do case $v in 1002) FWDIRS="$FWDIRS amdgpu/";; 8086) FWDIRS="$FWDIRS i915/ xe/";; esac; done
FWLIST=$(grep -v '^#' "$FWMAN" | awk -v dirs="$FWDIRS" 'BEGIN{n=split(dirs,d," ")} {for(i=1;i<=n;i++) if (index($2,d[i])==1) {print $1 "  " $2; next}}')
[ -n "$FWLIST" ] || die "the firmware list has nothing for $VENDORS"
COMMIT=$(sed -n 1p "$FWMAN" | grep -oE '[0-9a-f]{40}' | head -1)
[ -n "$COMMIT" ] || die "the firmware list names no linux-firmware commit"
say "firmware: $(printf '%s\n' "$FWLIST" | grep -c .) files from linux-firmware $COMMIT"

# KEXTS is one path per LINE: the kit may sit on a volume whose name has spaces ("macOS 27 - Data"), and a space-joined
# list split the path ("could not copy ...", Beta 4/5).
NL='
'
KEXTS="$P/Library/Extensions/NMXGPU.kext$NL"; IDS="com.nullmoth.NMXGPU"
[ "$ACCEL" = 1 ] && { KEXTS="$KEXTS$P/Library/Extensions/NMXAccel.kext$NL"; IDS="$IDS com.nullmoth.NMXAccel"; }
[ -d "$AUDIO" ] && { KEXTS="$KEXTS$AUDIO$NL"; IDS="$IDS com.nullmoth.NMXAudio"; }
# The collection is one file for every NullMoth package: the extensions an earlier package placed stay in it, and the
# union is refused before anything is written when two bundles define the same OSMetaClass.
while IFS= read -r k; do [ -n "$k" ] || continue
  case "$KEXTS" in *"/${k##*/}$NL"*) continue;; esac
  id=$(kc_bundle_id "$k"); [ -n "$id" ] || continue
  KEXTS="$KEXTS$k$NL"; IDS="$IDS $id"; say "kept in the collection from an earlier package: ${k##*/}"
done <<< "$(kc_installed_kexts "$DATA" igpu)"
clash=$(printf '%s' "$KEXTS" | kc_clash_gate) || die "two extensions in the collection define the same class, and the kernel would refuse it at start: $clash. Nothing was changed"

if [ "$MODE" != "--apply" ]; then
  say "dry run: would place the firmware, $(echo $IDS | wc -w | tr -d ' ') extensions ($IDS) linked into $AUX$([ "$ACCEL" = 1 ] && echo ", the Vulkan drivers"), and the graphics path (test)"
  echo "RESULT ok"; exit 0
fi

WORK=$(mktemp -d -t gg-igpu) || die "could not make a work folder"
trap 'rm -rf "$WORK"' EXIT

echo "STEP the GPU firmware"
printf '%s\n' "$FWLIST" > "$WORK/fw.list"
mkdir "$WORK/fw"
# >>> common.sh fetch
# fetch URL DEST [SHA256] [MAX_SECONDS]: download to DEST.part with a connect timeout and an overall time limit
# (default 300 s), check the SHA-256 when one is given, then move it to DEST. A failed or mismatching download leaves
# no DEST and no DEST.part. Returns 0 only for a complete, verified file.
fetch() {
  local url=$1 dest=$2 want=${3:-} max=${4:-300} got
  rm -f "$dest.part"
  curl -fsSL --retry 4 --retry-delay 3 --connect-timeout 15 --max-time "$max" -o "$dest.part" "$url" || { rm -f "$dest.part"; return 1; }
  if [ -n "$want" ]; then
    got=$(shasum -a 256 "$dest.part" | cut -d' ' -f1)
    [ "$got" = "$want" ] || { rm -f "$dest.part"; return 1; }
  fi
  mv -f "$dest.part" "$dest"
}
# fetch_any DEST SHA256 URL...: the first URL that gives a complete, verified file wins (a mirror fallback).
fetch_any() {
  local dest=$1 want=$2 u; shift 2
  for u in "$@"; do fetch "$u" "$dest" "$want" && return 0; done
  return 1
}
# <<< common.sh fetch
# mirror_fw DIR LIST: fills DIR from NullMoth's mirror, which keeps every listed firmware file under its SHA-256
# (LIST lines: "<sha256>  <path>"). GitLab and kernel.org rate-limit installs that ask for files one by one (HTTP 429),
# so upstream is only the fallback for what the mirror lacks. A file that does not match its checksum is removed.
mirror_fw() {
  awk '{print $1, $2}' "$2" | xargs -P 4 -n 2 sh -c 'case "$2" in *..*|/*) exit 0;; esac; [ -f "$0/$2" ] && exit 0
    mkdir -p "$(dirname "$0/$2")" && curl -fsL --connect-timeout 15 --max-time 120 --retry 2 -o "$0/$2" \
      "https://nullmothsystems.com/mirror/$1" && [ "$(shasum -a 256 "$0/$2" | cut -c1-64)" = "$1" ] || rm -f "$0/$2"' "$1"
  return 0; }
fill_from() {   # $1 = a folder laid out like linux-firmware: copy the listed files that are there
  awk '{print $2}' "$WORK/fw.list" | while IFS= read -r p; do
    [ -f "$1/$p" ] && [ ! -f "$WORK/fw/$p" ] && mkdir -p "$(dirname "$WORK/fw/$p")" && cp -X "$1/$p" "$WORK/fw/$p"; done; return 0; }
[ -n "$FWFROM" ] && fill_from "$FWFROM"
# the running macOS's own copy, if the 2.x test driver put one there (it came from the same list)
[ -d /Library/NullMoth/firmware ] && [ -z "$FWFROM" ] && fill_from /Library/NullMoth/firmware
if [ "$NOFETCH" = 0 ]; then
  mirror_fw "$WORK/fw" "$WORK/fw.list"
  awk '{print $2}' "$WORK/fw.list" | while IFS= read -r p; do [ -f "$WORK/fw/$p" ] || printf '%s\n' "$p"; done > "$WORK/fw.need"
  if [ -s "$WORK/fw.need" ]; then
    say "fetching $(wc -l < "$WORK/fw.need" | tr -d ' ') files"
    while IFS= read -r p; do mkdir -p "$(dirname "$WORK/fw/$p")"
      fetch_any "$WORK/fw/$p" "$(awk -v f="$p" '$2==f{print $1; exit}' "$WORK/fw.list")" \
        "https://gitlab.com/kernel-firmware/linux-firmware/-/raw/$COMMIT/$p" \
        "https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/$p?id=$COMMIT" ||
        { rm -f "$WORK/fw/$p"; echo "  could not fetch $p"; }
    done < "$WORK/fw.need"
  fi
fi
(cd "$WORK/fw" && shasum -a 256 --strict -c --quiet < "$WORK/fw.list") >/dev/null 2>&1 \
  || die "the GPU firmware is incomplete or a file does not match its checksum. Nothing was changed"
grep '^#link ' "$FWMAN" | while read -r _ n _ tgt; do
  case "$n/$tgt" in *..*|/*|*//*) continue;; esac; case "$tgt" in */*) continue;; esac
  [ -f "$WORK/fw/$(dirname "$n")/$tgt" ] && ln -sfh "$tgt" "$WORK/fw/$n"; done
say "firmware checked: $(wc -l < "$WORK/fw.list" | tr -d ' ') files"

echo "STEP linking the auxiliary kernel collection"
mkdir "$WORK/repo"; args=""
while IFS= read -r k; do [ -n "$k" ] || continue; cp -RX "$k" "$WORK/repo/" || die "could not copy ${k##*/}"; done <<< "$KEXTS"
chown -R root:wheel "$WORK/repo" 2>/dev/null; chmod -R go-w "$WORK/repo"
for id in $IDS; do args="$args -b $id"; done
# shellcheck disable=SC2086
"$KMUTIL" create -n aux --allow-missing-kdk --kernel "$KERNEL" -B "$BOOTKC" -S "$SYSKC" --repository "$WORK/repo" --explicit-only $args -A "$WORK/aux.kc" > "$WORK/kmutil.log" 2>&1 \
  || { grep -v '^$' "$WORK/kmutil.log" | tail -12; die "the extensions did not link against the macOS 27.2 collections. Nothing was changed"; }
# kmutil leaves out an extension it cannot link and still succeeds, so the collection is read back
[ -f "$WORK/aux.kc" ] || die "kmutil wrote no collection. Nothing was changed"
inside=$("$KMUTIL" inspect -A "$WORK/aux.kc" 2>/dev/null | awk '{print $1}')
for id in $IDS; do printf '%s\n' "$inside" | grep -qxF "$id" || die "linked, but $id is not in the collection. Nothing was changed"; done
say "linked: $(stat -f %z "$WORK/aux.kc") bytes, $(echo $IDS | wc -w | tr -d ' ') extensions"

echo "STEP placing"
if mount | grep -F " on $SYS (" | grep -q 'read-only'; then
  /sbin/mount -uw "$SYS" 2>/dev/null
  mount | grep -F " on $SYS (" | grep -q 'read-only' && die "the macOS 27 system volume is read-only and could not be made writable"
fi
mkdir -p "$STATE" "$KEPT" || die "could not make $STATE"; chmod 700 "$KEPT"; touch "$ADDED" # root only: a kept original keeps its set-id bit, and an old set-id copy must not stay runnable after Apple patches the one in place
keep() {  # $1 = a path about to be replaced: kept once, the first time only
  local r k; [ -e "$1" ] || [ -L "$1" ] || return 0
  case "$1" in "$SYS"/*) r="S${1#"$SYS"}";; *) r="D${1#"$DATA"}";; esac; k="$KEPT/$r"
  [ -e "$k" ] && return 0
  # a path an earlier apply placed is this package's own: replaced, never kept as if it were the user's
  grep -qxF "${r%%/*}:/${r#*/}" "$ADDED" 2>/dev/null && return 0
  mkdir -p "${k%/*}" && mv "$1" "$k" || die "could not keep $1"
}
# MEASURED on macOS 27.2: neither `cp -X` nor `ditto --noextattr --norsrc` drops com.apple.quarantine - the copy
# carries it (macOS applies it to the destination; only com.apple.provenance is left when it is removed). launchd
# refuses a job file that has it with error 155, and a kit unpacked from a downloaded archive has it on everything: a
# laptop reported every one of the kit's jobs refused that way, so the collection loader never ran and macOS 27 started
# with no driver at all. Removing the attribute is the only thing that works; do not "simplify" this back to cp -X.
unquarantine() { /usr/bin/xattr -dr com.apple.quarantine "$1" 2>/dev/null; return 0; }
put() {   # $1 = source (file or folder), $2 = destination, $3 = mode for a file
  keep "$2"; mkdir -p "${2%/*}" || die "could not make ${2%/*}"
  rm -rf "$2.gg-new"
  if [ -d "$1" ]; then cp -RX "$1" "$2.gg-new" && chown -R root:wheel "$2.gg-new" 2>/dev/null; chmod -R go-w "$2.gg-new"
  else cp -X "$1" "$2.gg-new" && chown root:wheel "$2.gg-new" 2>/dev/null; chmod "$3" "$2.gg-new"; fi
  unquarantine "$2.gg-new"
  rm -rf "$2" && mv -f "$2.gg-new" "$2" || die "could not place $2"
  rec "$2"
}

main() {
put "$WORK/fw" "$FW" 755
while IFS= read -r k; do [ -n "$k" ] || continue; case "$k" in "$P"/*) put "$k" "$DATA/Library/Extensions/${k##*/}" 755;; esac; done <<< "$KEXTS"
put "$WORK/aux.kc" "$AUX" 744
# aux_place keeps the kext-collection-management entitlement through the re-signing; without it the kernel refuses the
# loadfilesetkc request and the collection stays unloaded for the whole boot. Signing it here by hand lost it.
aux_place "$SYS" "$DATA" "$LOADER" || die "${AUX_ERR:-the collection loader could not be placed}"
rec "$DATA$(aux_bin_path)"; rec "$SYS$(aux_job_path)"
aux_retire_old "$SYS" 1
if [ "$ACCEL" = 1 ]; then
  for f in "$P"/Library/GPUBundles/nvmtl/*; do put "$f" "$DATA/Library/GPUBundles/nvmtl/${f##*/}" 755; done
  DB="$PAYLOAD/../driver/payload/Library/GPUBundles/NVMTLDriver.bundle"
  [ -d "$DB" ] && put "$DB" "$DATA/Library/GPUBundles/NVMTLDriver.bundle" 755
fi
SKIP="$DATA/Library/NullMoth/bringup/explicit-load.skip"
[ -e "$SKIP" ] || { mkdir -p "${SKIP%/*}" && : > "$SKIP" && chmod 644 "$SKIP" && rec "$SKIP"; } || die "could not make the loader's skip list"
printf 'test\n' > "$WORK/gp" && put "$WORK/gp" "$PATHFILE" 644
say "placed: firmware, $(printf '%s' "$KEXTS" | grep -c .) extensions, the collection, its loader and launch job$([ "$ACCEL" = 1 ] && echo ", the Vulkan drivers and the Metal plugin"), and the graphics path (test)"
echo "RESULT ok"
}
main "$@"
