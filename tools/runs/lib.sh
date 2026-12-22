# Shared helpers for tools/runs/R<n>.sh. Source it; do not run it.
#
# Every run script is read-only on its target. None of them reboots anything or touches boot files, kernel collections
# or startup kexts, and each selftest scans its own script for the commands that would. The checks run over ssh
# (NM_TARGET=<ssh host>) or on the machine itself (NM_TARGET=local).
#
# Environment (every run):
#   NM_TARGET          ssh host to check, or "local". Required.
#   NM_EXPECT_OS       macOS major version the target must report (for example 27). Required.
#   NM_EXPECT_BUILD    optional build prefix the target must report (sw_vers -buildVersion starts with it).
#   NM_EVIDENCE_ROOT   where the dated evidence folder is made (default ./run-evidence).
#   NM_WAIT            seconds for the runs that wait (default per script).
# Runs that need no machine (R9, R18, R19) use NM_LOGS instead of NM_TARGET.
#
# Output: one line per plan row, "PASS|FAIL|UNKNOWN <row id> <text>". Exit status 1 if any line is FAIL, else 0.

nm_die() { echo "REFUSED: $*" >&2; exit 2; }

# ---- the target -------------------------------------------------------------------------------------------------
nm_remote() {   # run one command string on the target, through bash, stdout+stderr as they come
    if [ "${NM_TARGET:-}" = local ]; then bash -c "$1" 2>&1
    else printf '%s\n' "$1" | ssh -o BatchMode=yes -o ConnectTimeout=8 "$NM_TARGET" /bin/bash -s 2>&1; fi
}
nm_save() {     # nm_save <name> <command>: output to $EVID/<name>.txt, exit status to $EVID/<name>.rc
    nm_remote "$2" > "$EVID/$1.txt"; echo $? > "$EVID/$1.rc"
}
nm_save_stdin() {   # nm_save_stdin <name> <local file fed to the command's stdin> <command>
    if [ "${NM_TARGET:-}" = local ]; then bash -c "$3" < "$2" > "$EVID/$1.txt" 2>&1
    else ssh -o BatchMode=yes -o ConnectTimeout=8 "$NM_TARGET" "$3" < "$2" > "$EVID/$1.txt" 2>&1; fi
    echo $? > "$EVID/$1.rc"
}
nm_save_report() {  # the newest reached-desktop.txt on the target (NM_REPORT names one), saved as report.txt
    nm_save report "f='${NM_REPORT:-}'; [ -n \"\$f\" ] || f=\$(find \"\$HOME/Library\" \"\$HOME/Documents\" \"\$HOME/Desktop\" -maxdepth 6 -name reached-desktop.txt -type f -print0 2>/dev/null | xargs -0 ls -t 2>/dev/null | head -1); [ -f \"\$f\" ] && cat \"\$f\""
}

# ---- evidence and verdicts --------------------------------------------------------------------------------------
nm_use_dir() { EVID=$1; mkdir -p "$EVID"; : > "$EVID/verdicts.txt"; }
nm_val() { [ -f "$EVID/$1.txt" ] && tr -d '\r' < "$EVID/$1.txt" | sed -e 's/[[:space:]]*$//' || true; }
nm_ok()  { [ -f "$EVID/$1.txt" ] && [ -s "$EVID/$1.txt" ] && [ "$(cat "$EVID/$1.rc" 2>/dev/null)" = 0 ]; }   # present, non-empty, exit 0
nm_has() { [ -f "$EVID/$1.txt" ] && grep -Eq -- "$2" "$EVID/$1.txt"; }
nm_put() { printf '%s\n' "$2" > "$EVID/$1.txt"; echo "${3:-0}" > "$EVID/$1.rc"; }   # canned input for the selftests
nm_verdict() {  # nm_verdict PASS|FAIL|UNKNOWN <row id> <text>
    case $1 in PASS|FAIL|UNKNOWN) ;; *) echo "bad verdict $1" >&2; return 1;; esac
    echo "$1 $2 $3" | tee -a "$EVID/verdicts.txt"
}
nm_unknown_all() { local r; for r in $ROWS; do nm_verdict UNKNOWN "$r" "$1"; done; }
nm_cover() {    # every plan row of this run gets a line, even when the evaluation forgot one
    local r
    for r in $ROWS; do grep -q "^[A-Z]* $r " "$EVID/verdicts.txt" || nm_verdict UNKNOWN "$r" "no verdict was produced for this row"; done
}
nm_first_line() { head -n 1 "$1" 2>/dev/null | cut -c1-160; }

# ---- preflight --------------------------------------------------------------------------------------------------
nm_preflight() {
    [ -n "${NM_TARGET:-}" ] || nm_die "set NM_TARGET to the ssh host to check, or to local"
    [ -n "${NM_EXPECT_OS:-}" ] || nm_die "set NM_EXPECT_OS to the macOS major version this run must find (for example 27)"
    [ "$(nm_remote 'echo nm-reachable')" = nm-reachable ] || nm_die "$NM_TARGET did not answer"
    local v b
    v=$(nm_remote 'sw_vers -productVersion'); b=$(nm_remote 'sw_vers -buildVersion')
    [ "${v%%.*}" = "$NM_EXPECT_OS" ] || nm_die "$NM_TARGET runs macOS ${v:-unknown}, this run needs $NM_EXPECT_OS"
    case $b in "${NM_EXPECT_BUILD:-}"*) ;; *) nm_die "$NM_TARGET is build $b, this run needs a build starting $NM_EXPECT_BUILD";; esac
    { echo "target: $NM_TARGET"; echo "macOS $v ($b)"; nm_remote 'uname -a'; date; } > "$EVID/preflight.txt"
}
nm_preflight_logs() {
    [ -n "${NM_LOGS:-}" ] && [ -d "$NM_LOGS" ] || nm_die "set NM_LOGS to the folder holding the reporters' files"
    [ -n "$(ls -A "$NM_LOGS" 2>/dev/null)" ] || nm_die "$NM_LOGS is empty: send the reporters the request in tools/runs/ORDER.md first"
    { echo "logs: $NM_LOGS"; ls -lR "$NM_LOGS"; date; } > "$EVID/preflight.txt"
}

# ---- the selftest: a canned pass, a canned fail, and an empty folder (every row must then read UNKNOWN) ------------
nm_forbidden_scan() {   # the script itself must hold none of the commands that restart, boot-edit or kill
    local f=$1 bad=0 p
    for p in \
        '(^|[ ;|&(])(reb''oot|shut''down|ha''lt|bl''ess|nv''ram|km''util|kext''load|kext''unload|kext''cache|csr''util)( |$|;)' \
        'disk''util +(erase|apfs|partition|unmount|mount|repair|secure)' \
        'launch''ctl +(boot''out|unload|kick''start|reboot)' \
        '(^|[ ;|&(])kill(all)?( |$)' '/Library/(GPU''Bundles|KernelCollections)' '/System/Library/KernelCollections' '/E''FI( |/|$)'; do
        if grep -v '^[[:space:]]*#' "$f" | grep -Eq -- "$p"; then echo "selftest FAIL [scan] $f holds a forbidden command ($p)"; bad=1; fi
    done
    [ $bad = 0 ] && echo "selftest ok   [scan] no restart, boot-file, collection or kill command in $(basename "$f")"
    return $bad
}
nm_run_selftest() {
    local bad=0 phase want rows r d
    for phase in pass fail empty; do
        d=$(mktemp -d "${TMPDIR:-/tmp}/nm-selftest.XXXXXX"); nm_use_dir "$d"
        case $phase in
            pass)  selftest_pass; want=PASS; rows=${PASS_ROWS-$ROWS};;
            fail)  selftest_fail; want=FAIL; rows=${FAIL_ROWS-$ROWS};;
            empty) want=UNKNOWN; rows=$ROWS;;
        esac
        evaluate > /dev/null 2>&1; nm_cover > /dev/null
        for r in $rows; do
            if grep -q "^$want $r " "$EVID/verdicts.txt"; then echo "selftest ok   [$phase] $want $r"
            else echo "selftest FAIL [$phase] wanted $want $r, got: $(grep " $r " "$EVID/verdicts.txt" | head -n 1)"; bad=1; fi
        done
        rm -rf "$d"; unset NM_AIRDROP_RESULT NM_AI_TOGGLE NM_WEATHER_DRAWS NM_PHOTO_READ NM_KIND NM_TEST_VOLUME NM_PHASE NM_LOGS
    done
    nm_forbidden_scan "$0" || bad=1
    return $bad
}

nm_main() {     # the script defines ROWS, RUN, collect(), evaluate(), selftest_pass(), selftest_fail(); NM_MODE=logs for no-machine runs
    case "${1:-}" in
        --selftest) nm_run_selftest; exit $?;;
        --evaluate) [ -d "${2:-}" ] || nm_die "--evaluate needs an evidence folder"; nm_use_dir "$2"; evaluate; nm_cover; exit 0;;
        -h|--help) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 0;;
    esac
    nm_use_dir "${NM_EVIDENCE_ROOT:-$PWD/run-evidence}/$RUN-$(date +%Y%m%d-%H%M%S)"
    if [ "${NM_MODE:-}" = logs ]; then nm_preflight_logs; else nm_preflight; fi
    collect; evaluate; nm_cover
    echo "evidence: $EVID"
    ! grep -q '^FAIL ' "$EVID/verdicts.txt"
}
