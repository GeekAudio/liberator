# shellcheck shell=bash
# auxkcload-job.sh - sourced by install-driver.sh and install-igpu.sh (not run by itself).
#
# The kit's loader for the auxiliary kernel collection and its launch job. Earlier kits put them on Apple's names:
# the job as /System/Library/LaunchDaemons/com.apple.kernelmanagement.auxkcload.plist (label
# com.apple.kernelmanagement.auxkcload) and the program as /usr/libexec/auxkcload. Those names belong to Apple: an
# update that ships its own file of that name, or the sealed system volume, decides which one runs. The loader is now
# the kit's own: label com.nullmoth.auxkcload, program /Library/NullMoth/bringup/auxkcload.
#
# The job file stays in /System/Library/LaunchDaemons on purpose: launchd starts those with itself, about 56 s into the
# start, while a job in /Library/LaunchDaemons waits for the background-items service and starts about 70 s later
# (measured on macOS 27.2 with this loader). The program is on the data volume, which the loader reads its collection
# and skip list from anyway.
#
# Only this kit's own files are ever removed, and only by content: every earlier beta shipped one loader build and one
# job file, and their checksums are below. A file of that name with any other content is left alone.
#
# The caller supplies say(), and passes the volume roots: SYSROOT is the system volume ("" for the running system),
# DATAROOT is the data volume ("" for the running system).
# Both callers already run with set -u, so setting it here changes nothing for them; it makes this file strict on its own.
# shellcheck disable=SC2034 # AUX_ERR is read by install-driver.sh and install-igpu.sh, which source this file
set -u
AUX_OLD_LABEL=com.apple.kernelmanagement.auxkcload
AUX_OLD_BIN_PATH=/usr/libexec/auxkcload
AUX_OLD_JOB_PATH=/System/Library/LaunchDaemons/com.apple.kernelmanagement.auxkcload.plist
AUX_OLD_BIN_MD5=1f2ebed3167baf64d25115e62628060b        # the loader build every beta from 3 to 7 shipped
AUX_OLD_JOB_MD5=99b9565daea2f5a1da56faac11c4524c        # its job file
AUX_LABEL=com.nullmoth.auxkcload
AUX_BIN_PATH=/Library/NullMoth/bringup/auxkcload
AUX_JOB_PATH=/System/Library/LaunchDaemons/com.nullmoth.auxkcload.plist

aux_md5() { /sbin/md5 -q "$1" 2>/dev/null; }
# The kit's own names, for a caller that has no use for the variables.
aux_label() { printf '%s' "$AUX_LABEL"; }
aux_bin_path() { printf '%s' "$AUX_BIN_PATH"; }
aux_job_path() { printf '%s' "$AUX_JOB_PATH"; }
aux_old_bin_path() { printf '%s' "$AUX_OLD_BIN_PATH"; }   # earlier kits carried the loader here

# The job file this kit installs.
aux_job_text() {
  cat <<EOF_JOB
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>$AUX_LABEL</string>
	<key>ProgramArguments</key>
	<array>
		<string>$AUX_BIN_PATH</string>
		<string>--skip</string>
		<string>/Library/NullMoth/bringup/explicit-load.skip</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>LaunchOnlyOnce</key>
	<true/>
	<key>KeepAlive</key>
	<false/>
	<key>ProcessType</key>
	<string>Interactive</string>
	<key>StandardErrorPath</key>
	<string>/private/var/log/auxkcload.log</string>
</dict>
</plist>
EOF_JOB
}

# 0 when $1 is a regular file with this kit's earlier loader or job content.
aux_old_bin_is_ours() { [ -f "$1" ] && [ ! -L "$1" ] && [ "$(aux_md5 "$1")" = "$AUX_OLD_BIN_MD5" ]; }
aux_old_job_is_ours() { [ -f "$1" ] && [ ! -L "$1" ] && [ "$(aux_md5 "$1")" = "$AUX_OLD_JOB_MD5" ]; }

# Removes the earlier Apple-named loader and job when they are this kit's (by content). With MODE=--apply on the
# running system the old job is also unloaded. Prints what it did or left; never fails the install.
aux_retire_old() { local sysroot=$1 apply=$2 b j
  b="$sysroot$AUX_OLD_BIN_PATH"; j="$sysroot$AUX_OLD_JOB_PATH"
  if aux_old_job_is_ours "$j"; then
    if [ "$apply" = 1 ]; then
      [ -n "$sysroot" ] || /bin/launchctl bootout "system/$AUX_OLD_LABEL" >/dev/null 2>&1
      rm -f "$j" && say "  removed the kit's earlier loader job $AUX_OLD_JOB_PATH (it wore Apple's label)" || say "  could not remove $j"
    else echo "  would remove the kit's earlier loader job $AUX_OLD_JOB_PATH"; fi
  elif [ -e "$j" ] || [ -L "$j" ]; then say "  left alone: $AUX_OLD_JOB_PATH is not the kit's file"; fi
  if aux_old_bin_is_ours "$b"; then
    if [ "$apply" = 1 ]; then rm -f "$b" && say "  removed the kit's earlier loader $AUX_OLD_BIN_PATH" || say "  could not remove $b"
    else echo "  would remove the kit's earlier loader $AUX_OLD_BIN_PATH"; fi
  elif [ -e "$b" ] || [ -L "$b" ]; then say "  left alone: $AUX_OLD_BIN_PATH is not the kit's file"; fi
  return 0
}

# Places the loader program and the job under the kit's own names. $3 is the program as the package carries it.
# Returns 1 with the reason in AUX_ERR on failure.
aux_place() { local sysroot=$1 dataroot=$2 src=$3 bin job
  bin="$dataroot$AUX_BIN_PATH"; job="$sysroot$AUX_JOB_PATH"; AUX_ERR=""
  [ -f "$src" ] || { AUX_ERR="the loader program is not in the package ($src)"; return 1; }
  mkdir -p "${bin%/*}" "${job%/*}" || { AUX_ERR="could not make the folders for the loader"; return 1; }
  # The attribute goes with the copy whatever cp is told (measured: cp, cp -X and ditto --noextattr all keep it), and
  # launchd refuses a job that has it with error 155. This is the loader the field report was about.
  cp "$src" "$bin.ggnew" && chown root:wheel "$bin.ggnew" && chmod 755 "$bin.ggnew" \
    && { /usr/bin/xattr -d com.apple.quarantine "$bin.ggnew" 2>/dev/null; true; } \
    || { rm -f "$bin.ggnew"; AUX_ERR="could not place the loader program"; return 1; }
  # the signature carried an Apple-style identifier; give the copy the kit's own (best effort: an unsigned copy still runs)
  # --preserve-metadata keeps the kext-collection-management entitlement: the kernel refuses a loadfilesetkc request from a
  # client without it, and the auxiliary collection (with the GPU driver in it) then stays unloaded for the whole boot.
  /usr/bin/codesign --force --sign - --identifier "$AUX_LABEL" --preserve-metadata=entitlements "$bin.ggnew" >/dev/null 2>&1 || say "  note: the loader could not be re-signed under its own name; it keeps the earlier signature"
  /usr/bin/codesign -d --entitlements - "$bin.ggnew" 2>/dev/null | grep -q kext-collection-management \
    || { rm -f "$bin.ggnew"; AUX_ERR="the loader program has no kext-collection-management entitlement; the kernel would refuse it"; return 1; }
  mv -f "$bin.ggnew" "$bin" || { rm -f "$bin.ggnew"; AUX_ERR="could not place the loader program"; return 1; }
  aux_job_text > "$job.ggnew" && chown root:wheel "$job.ggnew" && chmod 644 "$job.ggnew" \
    && { /usr/bin/xattr -d com.apple.quarantine "$job.ggnew" 2>/dev/null; true; } && mv -f "$job.ggnew" "$job" \
    || { rm -f "$job.ggnew"; AUX_ERR="could not place the loader job"; return 1; }
  return 0
}
