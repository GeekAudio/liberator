#!/bin/bash
# Keeps the redirect of Apple silicon programs to the interpreter switched on while the system is healthy,
# and switches it off when programs are started faster than the limit below.
set -u
export PATH=/usr/bin:/bin:/usr/sbin:/sbin

EVERY=20                       # keepalive period, well inside the dead-man window
DEADMAN=120
# Stock 27: the kernel armed the hook at boot (a2xbootarm=1), so Apple's arm64-only files need it until power-off.
STOCK=0; [ "$(sysctl -n a2x.exec_hook_bootarm_result 2>/dev/null)" = "0" ] && STOCK=1
[ "$STOCK" = 1 ] && DEADMAN=3600
MAX_PER_MIN=150                # programs started through the interpreter per minute before the redirect is switched off

say() { printf '%s a2x-keepalive: %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*"; }
KLOG=/var/log/a2x-keepalive.log
if [ "$(stat -f %z "$KLOG" 2>/dev/null || echo 0)" -gt 1048576 ]; then tail -c 524288 "$KLOG" > "$KLOG.cap" 2>/dev/null && cat "$KLOG.cap" > "$KLOG"; rm -f "$KLOG.cap"; fi

if ! sysctl -n a2x.exec_hook_verified >/dev/null 2>&1; then
    say "REFUSE: no a2x.* sysctls - the exec hook kext is not loaded. Nothing to arm."
    exit 1
fi
v=$(sysctl -n a2x.exec_hook_verified 2>/dev/null)
if [ "$v" != "1" ]; then
    say "REFUSE: exec_hook_verified=$v - the kext did not verify this kernel, so it would refuse to arm."
    say "        Read: log show --last 10m --predicate 'eventMessage CONTAINS \"a2x-exec-hook\"'"
    exit 1
fi

for host in /usr/libexec/a2x/a2xhost /usr/libexec/a2x/a2xlaunch /usr/libexec/a2x/a2xhost-cat /usr/libexec/a2x/a2xhost-mac; do
    if [ ! -f "$host" ] || [ ! -x "$host" ]; then
        say "REFUSE: required runtime executable unavailable: $host"
        exit 1
    fi
done
if [ ! -f /usr/libexec/a2x/a2xpre.dylib ] || [ ! -r /usr/libexec/a2x/a2xpre.dylib ]; then
    say "REFUSE: required pre-init library unavailable: /usr/libexec/a2x/a2xpre.dylib"
    exit 1
fi
if ! sysctl -n a2xa.adopt_enable >/dev/null 2>&1; then
    say "REFUSE: adoption node unavailable; runtime identity cannot be established"
    exit 1
fi
if ! sysctl -w a2xa.adopt_enable=1 >/dev/null 2>&1 ||
   [ "$(sysctl -n a2xa.adopt_enable 2>/dev/null)" != "1" ]; then
    say "REFUSE: adoption enable failed or readback was not 1"
    exit 1
fi
say "adoption ready before exec arming"
if ! sysctl -w a2x.exec_hook_deadman_secs=$DEADMAN >/dev/null 2>&1 ||
   [ "$(sysctl -n a2x.exec_hook_deadman_secs 2>/dev/null)" != "$DEADMAN" ]; then
    say "REFUSE: dead-man configuration failed or readback did not match $DEADMAN"
    exit 1
fi
prev=$(sysctl -n a2x.exec_claimed 2>/dev/null) || {
    say "REFUSE: initial claim counter read failed"
    exit 1
}
case "$prev" in
    ''|*[!0-9]*) say "REFUSE: initial claim counter is not an unsigned integer"; exit 1;;
esac
prev_time=$SECONDS
if ! sysctl -w a2x.exec_hook_enable=1 >/dev/null 2>&1 ||
   [ "$(sysctl -n a2x.exec_hook_enable 2>/dev/null)" != "1" ]; then
    say "REFUSE: arming failed or readback was not 1"
    exit 1
fi
if ! sysctl -w a2x.exec_hook_keepalive=1 >/dev/null 2>&1; then
    say "REFUSE: initial heartbeat failed; disarming"
    sysctl -w a2x.exec_hook_enable=0 >/dev/null 2>&1
    exit 1
fi
say "runtime prerequisites ready; armed, heartbeat every ${EVERY}s against a ${DEADMAN}s dead-man"

# The Apple board name Software Update reports. It is set here, after start-up, so the drivers that took their
# settings from the firmware's board name keep them. No file or no switch in the kext: nothing is changed.
BOARD=$(head -c 16 /Library/NullMoth/a2x/board 2>/dev/null | tr -cd 'A-Za-z0-9-')
if [ -n "$BOARD" ] && sysctl -n a2x.board_id >/dev/null 2>&1; then
    if sysctl -w a2x.board_id="$BOARD" >/dev/null 2>&1 && [ "$(sysctl -n a2x.board_id 2>/dev/null)" = "$BOARD" ]; then
        say "board name for Software Update: $BOARD"
        # The update services read the name once, when they start, and they start before this runs.
        for svc in com.apple.mobileassetd com.apple.softwareupdated; do
            /bin/launchctl kickstart -k system/$svc >/dev/null 2>&1 || say "could not restart $svc; Software Update may show nothing until the next start"
        done
    else
        say "board name $BOARD was not accepted"
    fi
fi

# The Apple identity macOS 27 sees (model, serial, chip IDs, processor name), only while it runs: the firmware tables
# keep the Intel identity Tahoe on the same drive needs. /Library/NullMoth/a2x/identity holds
# "<model>|<processor name>|<chip id>" (e.g. "Mac17,15|Apple M5 Ultra|0x6050"); the serial and the unique chip ID
# are made from this machine's own platform UUID, so they are stable across starts and differ between machines.
# Apple silicon serials are 10 characters with no model code: the 12-character Intel serial is what made About This
# Mac call the PC an "iMac Pro (2017)".
IDF=/Library/NullMoth/a2x/identity
# Applied in the background once the display is up (nvload's HEALTHY line for this start, or 3 minutes): changing
# the model while the graphics hand-over runs is not something to risk, and the heartbeat below must never wait.
a2x_identity_apply() {
    local bt t=0
    bt=$(sysctl -n kern.boottime 2>/dev/null | sed -E 's/.*sec = ([0-9]+).*/\1/')
    until [ $t -ge 180 ]; do
        grep -q "HEALTHY: WindowServer" <(tail -n 5 /var/log/nullmoth-nvload.log 2>/dev/null) && [ "$(stat -f %m /var/log/nullmoth-nvload.log 2>/dev/null || echo 0)" -gt "${bt:-0}" ] && break
        sleep 5; t=$((t + 5))
    done
if [ -f "$IDF" ] && [ ! -L "$IDF" ] && sysctl -n a2x.identity >/dev/null 2>&1; then
    IFS='|' read -r IDM IDB IDC < "$IDF"
    UUID=$(ioreg -rd1 -c IOPlatformExpertDevice 2>/dev/null | awk -F'"' '/IOPlatformUUID/{print $4}')
    if printf '%s' "$IDM|$IDB|$IDC" | grep -Eq '^Mac[0-9]+,[0-9]+\|[A-Za-z0-9 -]{3,40}\|0x[0-9A-Fa-f]{1,4}$' && [ -n "$UUID" ]; then
        H=$(printf 'nullmoth-identity %s' "$UUID" | shasum -a 256 | cut -c1-64)
        # The serial is the firmware's, NEVER generated. A made-up serial does not match the MLB the same
        # firmware reports, and Apple's sign-in rejects that pair: measured 11-22, SRP got ec -22410 with a
        # generated serial and succeeded on the same machine, same boot chain, with the firmware one.
        # The model and the serial both belong in SMBIOS; this script only adds what SMBIOS cannot express.
        SER=$(ioreg -rd1 -c IOPlatformExpertDevice 2>/dev/null | awk -F'"' '/IOPlatformSerialNumber/{print $4}')
        ECID=${H:20:16}
        if [ -z "$SER" ]; then say "no firmware serial: identity not applied"; return 0 2>/dev/null || exit 0; fi
        # Accepted when the kernel reads the model back. hw.model is the firmware's SMBIOS name and only follows when
        # SMBIOS carries the same model, so it is reported, not required.
        if sysctl -w a2x.identity="$IDM|$SER|$IDC|$ECID|$IDB" >/dev/null 2>&1 && [ "$(sysctl -n a2x.identity 2>/dev/null)" = "$IDM" ]; then
            HWM=$(sysctl -n hw.model 2>/dev/null)
            say "identity for macOS 27: $IDM ($IDB)$([ "$HWM" = "$IDM" ] || printf '; hw.model stays %s (SMBIOS)' "$HWM")"
            # what cached the old identity: the Apple Account daemons and System Information's processor-name cache
            for u in $(/usr/bin/stat -f %Su /dev/console 2>/dev/null); do
                [ "$u" = root ] || /usr/bin/sudo -u "$u" /usr/bin/defaults delete com.apple.SystemProfiler "CPU Names" >/dev/null 2>&1
            done
            /usr/bin/killall akd adid AppleIDSettings >/dev/null 2>&1
        else
            say "identity $IDM was not accepted"
        fi
    else
        say "identity file $IDF is not one this kit wrote"
    fi
fi
}
# A Mac set up by Golden Gate has no identity file: its processor name and chip ID come from the model Golden Gate
# gave it in SMBIOS, so System Information names its chip ("Apple M2 Ultra") instead of "Unknown". Only models whose
# chip is known for certain are listed; any other model is left alone and says so.
if [ ! -e "$IDF" ]; then
    case "$(sysctl -n hw.model 2>/dev/null)" in
        Mac15,14) mkdir -p "$(dirname "$IDF")" && printf 'Mac15,14|Apple M2 Ultra|0x6022\n' > "$IDF.tmp" && chmod 644 "$IDF.tmp" && mv -f "$IDF.tmp" "$IDF" && say "identity file made from the model: Mac15,14 (Apple M2 Ultra)";;
        *) say "no identity file and no known chip for model $(sysctl -n hw.model 2>/dev/null): processor name left as it is";;
    esac
fi
[ -f "$IDF" ] && { a2x_identity_apply & }

if [ "$(sysctl -n a2xa.adopt_enable 2>/dev/null)" = "1" ]; then
    if /usr/bin/notifyutil -p com.apple.oah.did-install; then
        say "runtime availability announced; pending executable events rechecked"
    else
        say "runtime availability notification failed; pending executables may remain deferred"
    fi
fi
CHG=/Library/NullMoth/lib/charging-init.dylib   # never /usr/local: Homebrew gives it to the user, and this goes into a root daemon
CHG_SHA=fb85e81074793f628eb7252a1fbec66059cd5b57cbee093f7f2c31706520959b
if [ -f "$CHG" ] && [ "$(/usr/bin/shasum -a 256 "$CHG" | awk '{print $1}')" = "$CHG_SHA" ]; then
    if /bin/launchctl print system/com.apple.ospredictiond 2>/dev/null | grep -A3 '"com.apple.OSIntelligence.charging"' | grep -q 'active = 1'; then
        say "charging listener already active"
    elif /bin/launchctl debug system/com.apple.ospredictiond --environment DYLD_INSERT_LIBRARIES="$CHG" </dev/null >/dev/null 2>&1; then
        p=$(/usr/bin/pgrep -x ospredictiond); [ -n "$p" ] && kill -9 $p
        say "charging listener: ospredictiond relaunch with charging-init (was pid ${p:-none})"
    else
        say "charging listener: launchctl debug FAILED; dasd may wedge"
    fi
else
    say "charging listener: $CHG missing or wrong sha; dasd may wedge"
fi
# Apple-silicon-only system services (they look for hardware an Intel Mac does not have, exit at once and leave
# a failed job): deviceinterfaced (the DockChannel serial driver; Intel macOS does not ship it), iomfb_fdr_loader.
for j in com.apple.deviceinterfaced com.apple.iomfb_fdr_loader; do
    launchctl print-disabled system 2>/dev/null | grep -q "\"$j\" => disabled" || { launchctl disable system/$j; launchctl bootout system/$j 2>/dev/null; say "disabled $j (Apple silicon only)"; }
done
# Find My's libraries, built from this Mac's own cache (again after an Apple update); in the background, the heartbeat never waits
[ -x /usr/libexec/a2x/cacheset.sh ] && /usr/libexec/a2x/cacheset.sh </dev/null >/dev/null 2>&1 &
beats=0
while :; do
    en=$(sysctl -n a2x.exec_hook_enable 2>/dev/null)
    if [ "$en" != "1" ]; then
        say "DISARMED under us: enable=${en:-?} deadman_fired=$(sysctl -n a2x.exec_hook_deadman_fired 2>/dev/null) load=$(sysctl -n vm.loadavg 2>/dev/null | awk '{print $2}') - exiting to re-arm"
        exit 1
    fi
    if ! sysctl -w a2x.exec_hook_keepalive=1 >/dev/null 2>&1; then
        say "keepalive write FAILED - exiting so the dead-man disarms the kernel"
        exit 1
    fi

    now=$(sysctl -n a2x.exec_claimed 2>/dev/null); now=${now:-$prev}
    now_time=$SECONDS
    elapsed=$((now_time - prev_time))
    [ "$elapsed" -ge "$EVERY" ] || elapsed=$EVERY
    rate=$(( (now - prev) * 60 / elapsed ))
    prev=$now
    prev_time=$now_time
    # stock 27: a busy minute is the system's own programs, never a reason to disarm
    if [ "$STOCK" = 1 ] && [ "$rate" -gt "$MAX_PER_MIN" ]; then
        say "busy: ${rate} execs/min (stock 27, not disarming) claimed=$now"
    elif [ "$rate" -gt "$MAX_PER_MIN" ]; then
        say "STORM: ${rate} execs/min exceeds ${MAX_PER_MIN} - DISARMING (claimed=$now)"
        say "       the arm64 programs stop running; everything that ran before the hook is unaffected"
        sysctl -w a2x.exec_hook_enable=0 >/dev/null 2>&1
        exit 1
    fi

    say "ok rate=${rate}/min claimed=$now"

    beats=$((beats + 1))
    if [ "$beats" -le $((300 / EVERY)) ]; then
        /usr/bin/notifyutil -p com.apple.oah.did-install && say "runtime availability re-announced (beat ${beats})"
    fi
    sleep $EVERY
done

