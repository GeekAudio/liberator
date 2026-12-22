#!/bin/bash
# Transitive cost of the ASoC-lite: the SOF census says which ASoC functions SOF calls and nothing provides; the Linux files that DEFINE them call more
# functions in turn. Round 0 is the SOF link census. Each later round (up to ROUNDS, default 3) compiles, through the same census compile line
# (overlay, stubs, flags), the sound/ source files that define the previous round's missing symbols, link-diffs everything compiled so far
# against what the port provides, and records the new missing symbols. Output: closure-report.md (per round: files, source lines, compile
# failures, missing after the round, symbols newly missing, symbols resolved) and the per-round lists. Only scratch dirs are written.
#
# usage (from <scratch>/b8-sof-closure; rounds run in sibling dirs <scratch>/b8-sof-cl-rN):
#   asoc-closure.sh <xkpi dir> <freebsd-src dir> <linux 7.3 tree> <kernel-syms file> <provide path> [<provide path> ...]
# (same arguments as sof-link-census.sh; the Linux tree must be the same one used for the SOF census)
set -u
XK=${1:?xkpi dir}; FB=${2:?freebsd-src dir}; LX=${3:?linux tree}; KS=${4:?kernel syms file}; shift 4
[ $# -ge 1 ] || { echo "need at least one <provide path>"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd); W=$PWD; B=$(dirname "$W")
case "$W" in */scratch/b8-sof-closure) ;; *) echo "refusing: run from .../scratch/b8-sof-closure (in $W)"; exit 2;; esac
ROUNDS=${ROUNDS:-3}
python3 "$H/closure-verdict.py" --selftest >/dev/null && python3 "$H/closure-step.py" --selftest >/dev/null && python3 "$H/link-census.py" --selftest >/dev/null || { echo "selftest failed"; exit 2; }
pargs=(); for p in "$@"; do pargs+=(--provide "$p"); done
REP=$W/closure-report.md; : > "$W/done.txt"
echo "# ASoC-lite transitive estimate (Linux tree: $LX)" > "$REP"
link() {   # $1 = dir with all objects so far, $2 = out dir
  python3 "$H/link-census.py" --objs "$1" --mode sof --syms "$KS" "${pargs[@]}" --out "$2" 2>&1
}
# round 0: the SOF sources themselves
R0=$B/b8-sof-cl-r0; mkdir -p "$R0"
( cd "$R0" && OBJ_OUT=$R0/objs bash "$H/sof-census.sh" "$XK" "$FB" "$LX" ${SOF_GROUPS:-core intel amd xtensa} > census.log 2>&1 ) || { echo "round 0 census failed; see $R0/census.log"; exit 3; }
grep -E "^objects:|FINAL PASS" "$R0/census.log"
r0n=$(grep -c . "$R0/todo.txt"); r0ok=$(ls "$R0"/objs/*.o 2>/dev/null | wc -l | tr -d ' '); rounds="$r0n:$r0ok"
if [ "$r0ok" != "$r0n" ]; then
  echo "UNKNOWN: the SOF sources themselves do not compile clean ($r0ok of $r0n); fix the compile census first (symbols defined in the failing files read as missing). See $R0/final-errors.txt" | tee -a "$REP"; exit 4
fi
cp "$R0/todo.txt" "$W/done.txt"
mkdir -p "$W/all-r0"; rm -f "$W/all-r0"/*.o; for o in "$R0"/objs/*.o; do ln -s "$o" "$W/all-r0/$(basename "$o")"; done
link "$W/all-r0" "$W/missing-r0" > "$W/link-r0.log" || { cat "$W/link-r0.log"; exit 3; }
cp "$W/missing-r0/missing.tsv" "$W/missing-r0.tsv"
n0=$(wc -l < "$W/missing-r0.tsv" | tr -d ' ')
{ echo; echo "Round 0 (SOF sources): $(wc -l < "$W/done.txt" | tr -d ' ') files, $(cat $(cat "$W/done.txt") | wc -l | tr -d ' ') source lines; missing after: $n0"; } | tee -a "$REP"
tfiles=0; tlines=0; prev=$W/missing-r0.tsv
for r in $(seq 1 "$ROUNDS"); do
  RD=$B/b8-sof-cl-r$r; mkdir -p "$RD"
  python3 "$H/closure-step.py" "$prev" "$LX" "$W/done.txt" "$W/sources-r$r.txt" "$W/unresolved-r$r.txt" | tee -a "$REP"
  if [ ! -s "$W/sources-r$r.txt" ]; then
    echo "Round $r: no new sound/ source file defines a missing symbol. Verdict: $(python3 "$H/closure-verdict.py" $rounds final). What is left is in unresolved-r$r.txt." | tee -a "$REP"; break; fi
  nf=$(wc -l < "$W/sources-r$r.txt" | tr -d ' '); nl=$(cat $(cat "$W/sources-r$r.txt") | wc -l | tr -d ' ')
  ( cd "$RD" && SOURCES_FILE=$W/sources-r$r.txt OBJ_OUT=$RD/objs bash "$H/sof-census.sh" "$XK" "$FB" "$LX" > census.log 2>&1 ) || echo "round $r census stopped early: see $RD/census.log" | tee -a "$REP"
  cat "$W/sources-r$r.txt" >> "$W/done.txt"
  okc=$(ls "$RD"/objs/*.o 2>/dev/null | wc -l | tr -d ' ')
  mkdir -p "$W/all-r$r"; rm -f "$W/all-r$r"/*.o
  for d in $(seq 0 "$r"); do for o in "$B/b8-sof-cl-r$d"/objs/*.o; do [ -e "$o" ] && ln -sf "$o" "$W/all-r$r/r${d}_$(basename "$o")"; done; done
  link "$W/all-r$r" "$W/missing-r$r" > "$W/link-r$r.log" || { cat "$W/link-r$r.log"; exit 3; }
  cp "$W/missing-r$r/missing.tsv" "$W/missing-r$r.tsv"
  cut -f1 "$prev" | sort > "$W/.p"; cut -f1 "$W/missing-r$r.tsv" | sort > "$W/.c"
  newm=$(comm -13 "$W/.p" "$W/.c" | wc -l | tr -d ' '); res=$(comm -23 "$W/.p" "$W/.c" | wc -l | tr -d ' '); now=$(wc -l < "$W/.c" | tr -d ' ')
  comm -13 "$W/.p" "$W/.c" > "$W/new-missing-r$r.txt"
  rounds="$rounds $nf:$okc"; tfiles=$((tfiles+nf)); tlines=$((tlines+nl))
  if [ "$okc" = 0 ]; then echo "Round $r compiled 0 of $nf files: $(python3 "$H/closure-verdict.py" $rounds open). STOPPED; see $RD/census.log and $RD/final-errors.txt." | tee -a "$REP"; exit 5; fi
  { echo; echo "Round $r: $nf files ($okc compiled to objects, $((nf-okc)) failed to compile), $nl source lines; missing after: $now; newly missing: $newm; resolved: $res"
    echo "  files: $(sed "s#$LX/##" "$W/sources-r$r.txt" | tr '\n' ' ')"; } | tee -a "$REP"
  prev=$W/missing-r$r.tsv
done
{ echo; echo "Verdict: $(python3 "$H/closure-verdict.py" $rounds open)"; echo "TOTAL beyond the SOF sources: $tfiles files, $tlines source lines (the files that define what SOF needs, plus what those need, up to $ROUNDS rounds)."
  echo "Still missing at the end: $(wc -l < "$prev" | tr -d ' ') symbols; why each is not a source file: $W/unresolved-r*.txt; the list: $prev"; } | tee -a "$REP"
