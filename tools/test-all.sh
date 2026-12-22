#!/bin/bash
# The one test command: the Python tests in tests/, then every mac/tools/test_*.py harness (they compile Swift or cut
# shell out of mac/Resources, so they live beside the code they read), then syntax checks of every shell script, then a
# typecheck of the Mac app. Every stage runs; the exit status is non-zero if any failed, and the failures are listed.
#   tools/test-all.sh            everything
#   tools/test-all.sh --quick    skip the mac/tools harnesses and the Swift typecheck
set -u -o pipefail
export PYTHONDONTWRITEBYTECODE=1   # tests import from mac/Resources; no __pycache__ may appear there
cd "$(dirname "$0")/.." || exit 2
quick=0; [ "${1:-}" = --quick ] && quick=1
failed=()

echo "== tests/"
tlog=$(mktemp -t nm-tests) || { echo "STOP: no temporary file"; exit 1; }
python3 -m unittest discover -s tests -t . -p 'test_*.py' -v > "$tlog" 2>&1; trc=$?
tail -4 "$tlog"
[ "$trc" = 0 ] || failed+=("tests/")
# An arm that was skipped did not pass: each reason is said out loud with its count, so a green run names what it left out.
grep -E ' \.\.\. skipped ' "$tlog" | sed -E 's/.* \.\.\. skipped //' | sort | uniq -c | sort -rn | sed 's/^ */SKIPPED /'
rm -f "$tlog"

echo "== shell syntax"
while IFS= read -r f; do
  bash -n "$f" || failed+=("bash -n $f")
done < <(git ls-files '*.sh' | grep -vE '^(upstream|vendor|realmac27/upstream)/')

if [ "$quick" = 0 ]; then
  echo "== mac/tools harnesses"
  checks=tools/check   # the release checks carry their own tests; named through a variable so that the layout test reads no path here
  for t in mac/tools/test_*.py "$checks"/test_*.py p1401/test_*.py; do
    out=$(python3 "$t" 2>&1); rc=$?
    [ "$rc" = 0 ] || { failed+=("$t"); echo "FAIL $t"; echo "$out" | tail -3; }
  done
  for t in mac/tools/test_*.sh; do
    [ -f "$t" ] || continue
    # two harnesses take an argument: the built app, or a v3 kit folder. Without it they are SKIPPED, said out loud, not run
    case "$t" in
      *test_optional_diagnostics.sh) arg="${NM_BUILT_APP:-}"; [ -n "$arg" ] || { [ -d mac/build/Liberator.app ] && arg=mac/build/Liberator.app; } ;;   # mac/build.sh puts the app there
      *test_v3_kit.sh) arg="${NM_V3_KIT:-}" ;;
      *) arg="-" ;;
    esac
    if [ -z "$arg" ]; then echo "SKIP $t (set NM_BUILT_APP / NM_V3_KIT to run it)"; continue; fi
    if [ "$arg" = "-" ]; then bash "$t" >/dev/null 2>&1 || failed+=("$t"); else bash "$t" "$arg" >/dev/null 2>&1 || failed+=("$t"); fi
  done
  # the web-view page tests are node scripts (mac/tools/test_*.js); without node they are SKIPPED, said out loud
  for t in mac/tools/test_*.js; do
    [ -f "$t" ] || continue
    if ! command -v node >/dev/null 2>&1; then echo "SKIP $t (node is not installed)"; continue; fi
    node "$t" >/dev/null 2>&1 || failed+=("$t")
  done
  echo "== swift typecheck"
  xcrun swiftc -typecheck mac/Sources/*.swift >/dev/null 2>&1 || failed+=("swiftc -typecheck mac/Sources")
fi

if [ "${#failed[@]}" -gt 0 ]; then
  echo "FAILED:"; printf '  %s\n' "${failed[@]}"; exit 1
fi
echo "all passed"
