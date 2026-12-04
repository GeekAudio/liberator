#!/bin/bash
# ROM-S1 follow-up: WHERE are the BMI / AVX / SSE4.1 instructions of an x86_64 Mach-O, and does the function around each one
# look feature-checked? Per function: counts, first address, and whether the same function holds cpuid or xgetbv or a bit test
# on a feature word (a hint, not proof: a guard may sit in the caller).
# usage: cpu-census-where.sh <Mach-O file>     (needs llvm-objdump; run on a build host)
# Output lines: "FUNC <name> first=<addr> bmi=N avx=N sse41=N cpuid=<0|1> xgetbv=<0|1> nearby_guard=<0|1> bmi_by=tzcnt:3,lzcnt:1"
# and, at the end, "MNEM tzcnt=N lzcnt=N andn=N ..." over the whole file (tzcnt runs as bsf on a CPU without BMI: same result bar
# zero input; lzcnt runs as bsr: a different result, silent; the VEX/BMI2 forms fault with #UD). VMX/SVM (vmcall, vmxon) is not AVX.
# --selftest runs the classifier on fixed lines. Env: CENSUS_ARCH, CENSUS_START, CENSUS_STOP (see the last lines).
# nearby_guard = a cpuid, xgetbv, or "bt/test with an immediate" within the 24 instructions before the first hit.
# Then the 24 instructions before and 3 after the first hit of the first 6 functions, for reading by hand.
set -u
OBJDUMP=${LLVM_OBJDUMP:-$(command -v llvm-objdump || echo /opt/homebrew/opt/llvm/bin/llvm-objdump)}
AWKPROG='
  function flush(   g, k, by) { if (fn != "" && (b+a+s) > 0) { by=""; for (k in bm) by = by (by==""?"":",") k ":" bm[k]; printf "FUNC %s first=%s bmi=%d avx=%d sse41=%d cpuid=%d xgetbv=%d nearby_guard=%d bmi_by=%s\n", fn, first, b, a, s, hc, hx, ng, (by==""?"-":by); nf++ } }
  /^[0-9a-f]+ <.*>:$/ { flush(); fn=$2; gsub(/[<>:]/,"",fn); b=a=s=hc=hx=ng=0; delete bm; first=""; n=0; for (i=0;i<24;i++) ring[i]=""; next }
  $1 ~ /^[0-9a-f]+:$/ { m=$2; n++; ring[n%24]=$0
    if (m ~ /^cpuid/) hc=1; if (m ~ /^xgetbv/) hx=1
    cls=""
    if (m ~ /^(andn|bextr|blsi|blsmsk|blsr|bzhi|pdep|pext|tzcnt|lzcnt|mulx|rorx|sarx|shlx|shrx)[lq]?$/) { cls="b"; b++; k=m; sub(/[lq]$/,"",k); bm[k]++; tot[k]++ }
    else if (m ~ /^(vmx|vmcall|vmmcall|vmfunc|vmlaunch|vmresume|vmread|vmwrite|vmptr|vmclear|vmrun|vmload|vmsave|vmgexit|verw|verr)/) { }
    else if (m ~ /^v/) { cls="a"; a++ }
    else if (m ~ /^(ptest|pmulld|pmin[su][bdw]|pmax[su][bdw]|pblend|blendv|pextr[bdq]|pinsr[bdq]|round[sp][sd]|pmovsx|pmovzx|dpp[sd]|insertps|extractps|phminposuw|pcmpeqq|packusdw|movntdqa|mpsadbw)/) { cls="s"; s++ }
    if (cls != "" && first == "") { first=$1; for (i=1;i<=24;i++) { l=ring[(n+i)%24]; if (l ~ /[ \t](cpuid|xgetbv)|[ \t]bt[lq]? \$/) ng=1 }
      if (shown < 6) { shown++; print "--- context " fn " " first; for (i=1;i<=24;i++) if (ring[(n+i)%24] != "") print "  " ring[(n+i)%24]; ctx=3; next } }
    else if (ctx > 0) { print "  " $0; ctx-- } }
  END { flush(); print "functions with hits:", nf+0
    split("tzcnt lzcnt andn bextr blsi blsmsk blsr bzhi pdep pext mulx rorx sarx shlx shrx", ord, " "); line="MNEM"
    for (i=1;i<=15;i++) line = line " " ord[i] "=" (tot[ord[i]]+0); print line }'
if [ "${1:-}" = "--selftest" ]; then
  got=$(printf '%s\n' '0000000000001000 <_f>:' '    1000: tzcntl %eax, %ebx' '    1004: lzcntq %rax, %rbx' '    1009: vmcall' '    100c: vmxon (%rax)' '    1010: vaddps %xmm0, %xmm1, %xmm2' '    1014: shlxq %rax, %rbx, %rcx' '    1018: verw 0x20(%rsp)' '    101d: verr %ax' \
    | awk "$AWKPROG" | grep -E '^(FUNC|MNEM)')
  want='FUNC _f first=1000: bmi=3 avx=1 sse41=0 cpuid=0 xgetbv=0 nearby_guard=0 bmi_by=lzcnt:1,shlx:1,tzcnt:1
MNEM tzcnt=1 lzcnt=1 andn=0 bextr=0 blsi=0 blsmsk=0 blsr=0 bzhi=0 pdep=0 pext=0 mulx=0 rorx=0 sarx=0 shlx=1 shrx=0'
  [ "$(echo "$got" | sed 's/bmi_by=.*//;')" = "$(echo "$want" | sed 's/bmi_by=.*//;')" ] && echo "$got" | grep -q 'bmi=3 avx=1' && echo "$got" | grep -q 'tzcnt:1' && echo "$got" | grep -q 'lzcnt:1' && { echo "selftest ok (vmcall, vmxon not counted as AVX)"; exit 0; }
  echo "selftest FAILED: got [$got]"; exit 3
fi
[ "${1:-}" = "--selftest" ] || { [ -x "$OBJDUMP" ] && [ $# -eq 1 ]; } || { sed -n 2,12p "$0"; exit 2; }
# CENSUS_ARCH: slice to read (default x86_64; x86_64h for an Haswell-class slice). CENSUS_START / CENSUS_STOP (hex addresses):
# census only that range, e.g. an unnamed blob inside a kernel.
RANGE=""; [ -n "${CENSUS_START:-}" ] && RANGE="--start-address=$CENSUS_START"; [ -n "${CENSUS_STOP:-}" ] && RANGE="$RANGE --stop-address=$CENSUS_STOP"
"$OBJDUMP" -d --no-show-raw-insn --arch="${CENSUS_ARCH:-x86_64}" $RANGE "$1" 2>/dev/null | awk "$AWKPROG"
