#!/bin/bash
# R17 code signature of the two Catalyst and Mac hosts (rows GHL-37, GHL-20). Mac Pro 27.
# Runs codesign -dvvv --verify --strict on /usr/libexec/a2x/a2xhost-cat and /usr/libexec/a2x/a2xhost-mac. Pass: both
# verify and carry the same CodeDirectory flags. If the cat host differs, the fix is to sign it at install the way
# the Mac host is signed (kit/system/install-system.sh, the lines that sign a2xhost-mac). Read-only; never restarts the machine
# and never touches boot files, kernel collections or startup kexts.
# Needs: NM_TARGET, NM_EXPECT_OS=27.
set -u
. "$(dirname "$0")/lib.sh"
RUN=R17; ROWS="GHL-37 GHL-20"

collect() {
    nm_save cat 'codesign -dvvv --verify --strict /usr/libexec/a2x/a2xhost-cat 2>&1; echo "verify-rc=$?"'
    nm_save mac 'codesign -dvvv --verify --strict /usr/libexec/a2x/a2xhost-mac 2>&1; echo "verify-rc=$?"'
}
evaluate() {
    local r fc fm why=""
    if ! nm_ok cat || ! nm_ok mac; then nm_unknown_all "codesign was not run on both hosts"; return; fi
    nm_has cat '^verify-rc=0$' || why="$why a2xhost-cat does not verify;"
    nm_has mac '^verify-rc=0$' || why="$why a2xhost-mac does not verify;"
    fc=$(grep -o 'flags=0x[0-9a-f]*([^)]*)' "$EVID/cat.txt" | head -n 1); fm=$(grep -o 'flags=0x[0-9a-f]*([^)]*)' "$EVID/mac.txt" | head -n 1)
    [ -n "$fc" ] && [ -n "$fm" ] || why="$why a CodeDirectory flags line is missing;"
    [ "$fc" = "$fm" ] || why="$why flags differ (cat $fc, mac $fm);"
    for r in $ROWS; do
        if [ -z "$why" ]; then nm_verdict PASS "$r" "both verify with $fc"; else nm_verdict FAIL "$r" "$why"; fi
    done
}
selftest_pass() { nm_put cat "$(printf 'CodeDirectory v=20400 size=500 flags=0x10002(adhoc,runtime) hashes=10\nverify-rc=0')"; nm_put mac "$(printf 'CodeDirectory v=20400 size=500 flags=0x10002(adhoc,runtime) hashes=10\nverify-rc=0')"; }
selftest_fail() { nm_put cat "$(printf 'a2xhost-cat: code object is not signed at all\nverify-rc=1')"; nm_put mac "$(printf 'CodeDirectory v=20400 size=500 flags=0x10002(adhoc,runtime) hashes=10\nverify-rc=0')"; }
nm_main "$@"
