#!/bin/bash
# R14 Wi-Fi 5 GHz association, 20 attempts (row CAR-B7-9). Run on the PC with the RTL8922AE card.
# Each attempt turns the Wi-Fi power off and on, waits up to 25 s for the Mac to join NM_SSID again by itself (the
# network must be a preferred one with auto-join on), and records the result, the seconds it took and the band.
# Pass: at least 19 of 20 join, every join on 5 GHz. The check turns Wi-Fi off 20 times, so it refuses unless you say the
# control connection to the machine is NOT over Wi-Fi (Ethernet or a local run): NM_ACK_NOT_OVER_WIFI=1.
# Never restarts the machine and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27, NM_WIFI_IF (for example en1), NM_SSID, NM_ACK_NOT_OVER_WIFI=1.
# Optional: NM_WIFI_DAEMON, the name of the Wi-Fi daemon whose last 30 minutes of log are kept beside the result.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R14; ROWS="CAR-B7-9"

collect() {
    [ -n "${NM_WIFI_IF:-}" ] && [ -n "${NM_SSID:-}" ] || nm_die "set NM_WIFI_IF and NM_SSID"
    [ "${NM_ACK_NOT_OVER_WIFI:-}" = 1 ] || nm_die "this turns Wi-Fi off 20 times: say the control connection is not over Wi-Fi with NM_ACK_NOT_OVER_WIFI=1"
    nm_save attempts "i=1; while [ \$i -le 20 ]; do networksetup -setairportpower '$NM_WIFI_IF' off; sleep 2; networksetup -setairportpower '$NM_WIFI_IF' on; t=0; ok=fail; while [ \$t -lt 25 ]; do if networksetup -getairportnetwork '$NM_WIFI_IF' | grep -q ': $NM_SSID\$'; then ok=ok; break; fi; sleep 1; t=\$((t+1)); done; band=\$(system_profiler SPAirPortDataType 2>/dev/null | grep -m1 -Eo 'Channel: [0-9]+ \\([0-9.]+GHz' | grep -Eo '[0-9.]+GHz'); echo \"attempt \$i \$ok \$t \${band:-noband}\"; i=\$((i+1)); done"
    [ -z "${NM_WIFI_DAEMON:-}" ] || nm_save daemonlog "log show --last 30m --predicate 'process == \"$NM_WIFI_DAEMON\"' --style compact | tail -400"
}
evaluate() {
    local n ok five
    if ! nm_ok attempts; then nm_unknown_all "no attempts were recorded"; return; fi
    n=$(grep -c '^attempt ' "$EVID/attempts.txt"); ok=$(grep -c '^attempt [0-9]* ok ' "$EVID/attempts.txt"); five=$(grep -c '^attempt [0-9]* ok [0-9]* 5GHz' "$EVID/attempts.txt")
    if [ "$n" -lt 20 ]; then nm_verdict UNKNOWN CAR-B7-9 "only $n of 20 attempts were recorded"
    elif [ "$ok" -ge 19 ] && [ "$five" -eq "$ok" ]; then nm_verdict PASS CAR-B7-9 "$ok of 20 joined, all on 5 GHz"
    else nm_verdict FAIL CAR-B7-9 "$ok of 20 joined, $five of them on 5 GHz; failures: $(grep -v ' ok ' "$EVID/attempts.txt" | head -n 3 | tr '\n' ';')"; fi
}
selftest_pass() { local i; : > "$EVID/attempts.txt"; for i in $(seq 1 20); do echo "attempt $i ok 4 5GHz" >> "$EVID/attempts.txt"; done; echo 0 > "$EVID/attempts.rc"; }
selftest_fail() { local i; : > "$EVID/attempts.txt"; for i in $(seq 1 20); do if [ $((i % 3)) = 0 ]; then echo "attempt $i fail 25 noband" >> "$EVID/attempts.txt"; else echo "attempt $i ok 5 5GHz" >> "$EVID/attempts.txt"; fi; done; echo 0 > "$EVID/attempts.rc"; }
nm_main "$@"
