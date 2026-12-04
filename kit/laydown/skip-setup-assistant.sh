#!/bin/bash
# Marks the Setup Assistant that runs after the first login as already done for every account that was carried over
# from an older macOS on a Data volume.
#
#   skip-setup-assistant.sh <Data volume mount point> <macOS version> <macOS build>
#
# Without it, an account with no record from the new macOS makes loginwindow start the post-login Setup Assistant
# (process "Setup Assistant -MiniBuddyYes"). loginwindow starts no Dock, Finder or menu bar until it finishes, and its
# window can take a quarter of an hour to draw: the desktop shows only the wallpaper.
#
# For each home folder under <Data>/Users owned by a user id of 501 or more (not a link, not a system folder) that has no
# record from this macOS yet, this writes
#   - an empty ~/.skipbuddy (the cookie the post-login Setup Assistant looks for), and
#   - a completed record in ~/Library/Preferences/com.apple.SetupAssistant.plist.
# Both are owned by the user, mode 0644, written to a temporary name and renamed. Keys already in the record are kept,
# except the version stamps below: those say "last seen on macOS 26" and are exactly what must say 27, so one that names
# an older major version is raised to this one.
#
# Key names are the strings in macOS 27's MiniLauncherPlugin and Setup Assistant (MiniLauncher) binaries:
#   LastSeenBuddyBuildVersion, LastSeen{Cloud,Diagnostics,GlassTintUpsell,Intelligence,Siri,Sync,AgeRangeSelection}
#   ProductVersion, LastSeeniCloudStorageServicesProductVersion, LastLaunchedMiniBuddyForStorageServicesVersion,
#   DidSee{Accessibility,AppearanceSetup,CloudSetup,iCloudLoginForStorageServices,Privacy,ScreenTime,SiriSetup,
#   SyncSetup,SyncSetup2,TouchIDSetup}, MiniBuddyShouldLaunchToResumeSetup.
# Values follow a completed record read on a macOS 27 machine: DidSee* true, versions the running version, and
# MiniBuddyShouldLaunchToResumeSetup false. The five panes that record left unseen (activation lock, Apple Pay, App
# Store, lockdown mode, terms of address) are not touched.
#
# Not proved: that this alone stops the Setup Assistant. It is the fix an outside tester reported on 27.0.1 (record plus
# ~/.skipbuddy, log line "SkipBuddy cookie state: true"); the record without the cookie was not enough in one boot.
set -u
PB=/usr/libexec/PlistBuddy
DATA=${1:-}; VER=${2:-}; BUILD=${3:-}
MIN_UID=${SKIPBUDDY_MIN_UID:-501}   # a test lowers or raises it; the laydown never sets it
case "$VER" in [0-9]*.[0-9]*|[0-9]*) ;; *) echo "STOP skip-setup-assistant: no macOS version given"; exit 2;; esac
[ -n "$BUILD" ] && [ -d "$DATA" ] || { echo "STOP skip-setup-assistant: need <Data volume> <version> <build>"; exit 2; }
[ -x "$PB" ] || { echo "STOP skip-setup-assistant: PlistBuddy is missing"; exit 2; }
MAJOR=${VER%%.*}

BOOLS="DidSeeAccessibility DidSeeAppearanceSetup DidSeeCloudSetup DidSeeiCloudLoginForStorageServices DidSeePrivacy DidSeeScreenTime DidSeeSiriSetup DidSeeSyncSetup DidSeeSyncSetup2 DidSeeTouchIDSetup"
VERSIONS="LastSeenCloudProductVersion LastSeenDiagnosticsProductVersion LastSeenGlassTintUpsellProductVersion LastSeenIntelligenceProductVersion LastSeenSiriProductVersion LastSeenSyncProductVersion LastSeenAgeRangeSelectionProductVersion LastSeeniCloudStorageServicesProductVersion LastLaunchedMiniBuddyForStorageServicesVersion"

users=0; done_n=0; kept=0; skipped=0
[ -d "$DATA/Users" ] || { echo "OK   no Users folder on $DATA; nothing to do"; echo "RESULT skipbuddy users=0 written=0 had-record=0 skipped=0"; exit 0; }
for home in "$DATA"/Users/*; do
  [ -d "$home" ] && [ ! -L "$home" ] || continue
  name=${home##*/}
  case "$name" in Shared|Guest|Deleted*|.*) continue;; esac
  uid=$(stat -f %u "$home"); gid=$(stat -f %g "$home")
  case "$uid" in ''|*[!0-9]*) continue;; esac
  if [ "$uid" -lt "$MIN_UID" ]; then skipped=$((skipped + 1)); echo "NOTE $name: owned by id $uid, below $MIN_UID; left alone"; continue; fi
  users=$((users + 1))
  lib=$home/Library; prefs=$lib/Preferences; plist=$prefs/com.apple.SetupAssistant.plist
  # A record from this macOS already: the account has been through its Setup Assistant. Leave it alone.
  if [ -f "$plist" ]; then
    seen_build=$($PB -c "Print :LastSeenBuddyBuildVersion" "$plist" 2>/dev/null)
    seen_cloud=$($PB -c "Print :LastSeenCloudProductVersion" "$plist" 2>/dev/null)
    if [ "$seen_build" = "$BUILD" ] || { [ -n "$seen_cloud" ] && [ "${seen_cloud%%.*}" -ge "$MAJOR" ] 2>/dev/null; }; then
      kept=$((kept + 1)); echo "OK   $name: already has a macOS $MAJOR record; kept as it is"; continue
    fi
  fi
  for d in "$lib" "$prefs"; do
    [ -d "$d" ] || { mkdir "$d" && chown "$uid:$gid" "$d" && chmod 700 "$d"; } || { echo "NOTE $name: could not make $d; skipped"; continue 2; }
  done
  new=$plist.nullmoth-new.$$
  if [ -f "$plist" ]; then cp -p "$plist" "$new" || { echo "NOTE $name: could not copy the record; skipped"; continue; }
  else $PB -c "Save" "$new" >/dev/null 2>&1 || { echo "NOTE $name: could not start a record; skipped"; continue; }; fi
  for k in $BOOLS; do $PB -c "Add :$k bool true" "$new" >/dev/null 2>&1; done     # Add fails when the key exists: kept
  $PB -c "Add :MiniBuddyShouldLaunchToResumeSetup bool false" "$new" >/dev/null 2>&1
  for k in $VERSIONS; do
    cur=$($PB -c "Print :$k" "$new" 2>/dev/null)
    if [ -z "$cur" ]; then $PB -c "Add :$k string $VER" "$new" >/dev/null 2>&1
    elif [ "${cur%%.*}" -lt "$MAJOR" ] 2>/dev/null; then $PB -c "Set :$k $VER" "$new" >/dev/null 2>&1; fi
  done
  cur=$($PB -c "Print :LastSeenBuddyBuildVersion" "$new" 2>/dev/null)
  if [ -z "$cur" ]; then $PB -c "Add :LastSeenBuddyBuildVersion string $BUILD" "$new" >/dev/null 2>&1
  else $PB -c "Set :LastSeenBuddyBuildVersion $BUILD" "$new" >/dev/null 2>&1; fi
  $PB -c "Print :LastSeenBuddyBuildVersion" "$new" 2>/dev/null | grep -qx "$BUILD" || { rm -f "$new"; echo "NOTE $name: the record did not take; skipped"; continue; }
  chown "$uid:$gid" "$new" && chmod 644 "$new" && mv -f "$new" "$plist" || { rm -f "$new"; echo "NOTE $name: could not write the record; skipped"; continue; }
  cookie=$home/.skipbuddy
  if [ ! -e "$cookie" ]; then
    : > "$cookie.nullmoth-new.$$" && chown "$uid:$gid" "$cookie.nullmoth-new.$$" && chmod 644 "$cookie.nullmoth-new.$$" \
      && mv -f "$cookie.nullmoth-new.$$" "$cookie" || { rm -f "$cookie.nullmoth-new.$$"; echo "NOTE $name: could not make .skipbuddy"; continue; }
  fi
  done_n=$((done_n + 1)); echo "OK   $name: post-login Setup Assistant marked done for macOS $VER ($BUILD)"
done
echo "RESULT skipbuddy users=$users written=$done_n had-record=$kept skipped=$skipped"
