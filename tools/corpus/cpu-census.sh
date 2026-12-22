#!/bin/bash
# ROM-S1 offline census: how many SSE4.1/SSE4.2/POPCNT/CRC32/AVX/AVX2/BMI instructions does an x86_64 Mach-O contain?
# usage: cpu-census.sh <Mach-O x86_64 file> [more files...]    (needs llvm-objdump; run it on a build host, not a loaded laptop)
# One line per file: total instructions, then the count per class. Controls first: a tiny object built with -msse4.2 -mpopcnt
# -mavx2 must show every class non-zero, and one built with no extras must show them all zero; otherwise the run stops.
set -u
OBJDUMP=${LLVM_OBJDUMP:-$(command -v llvm-objdump || echo /opt/homebrew/opt/llvm/bin/llvm-objdump)}
CLANG=${CLANG:-$(command -v clang)}
[ -x "$OBJDUMP" ] || { echo "STOP: no llvm-objdump (set LLVM_OBJDUMP)"; exit 2; }
[ "${1:-}" = "--selftest" ] || [ $# -ge 1 ] || { sed -n 2,6p "$0"; exit 2; }
classify() {  # stdin: llvm-objdump -d --no-show-raw-insn text; prints "total sse41 sse42 popcnt crc32 avx avx2_only bmi"
  awk '
    $1 ~ /^[0-9a-f]+:$/ { m=$2; t++
      if (m ~ /^(ptest|pmulld|pmin[su][bdw]|pmax[su][bdw]|pblend|blendv|blendp[sd]|pextr[bdq]|pinsr[bdq]|round[sp][sd]|pmovsx|pmovzx|dpp[sd]|insertps|extractps|phminposuw|pcmpeqq|packusdw|movntdqa|mpsadbw)/) a++
      else if (m ~ /^(pcmp[ei]str[im]|pcmpgtq)/) b++
      else if (m ~ /^popcnt/) p++
      else if (m ~ /^crc32/) c++
      else if (m ~ /^v(zeroupper|perm|gather|pbroadcast|pblendd|psllv|psrlv|psrav|inserti128|extracti128)/) y++
      else if (m ~ /^(vmx|vmcall|vmmcall|vmfunc|vmlaunch|vmresume|vmread|vmwrite|vmptr|vmclear|vmrun|vmload|vmsave|vmgexit|verw|verr)/) vm++   # VMX/SVM instructions and verw/verr (the MDS buffer clear, a 286-era instruction) are not VEX: never AVX
      else if (m ~ /^v/) v++
      else if (m ~ /^(andn|bextr|blsi|blsmsk|blsr|bzhi|pdep|pext|tzcnt|lzcnt|mulx|rorx|sarx|shlx|shrx)[lq]?$/) bm++ }
    END { printf "%d sse41=%d sse42=%d popcnt=%d crc32=%d avx=%d avx2_only=%d bmi=%d\n", t, a, b, p, c, v, y, bm }'
}
count() { "$OBJDUMP" -d --no-show-raw-insn --arch=x86_64 "$1" 2>/dev/null | classify; }
# --selftest needs only awk: the classifier on disassembly lines in llvm-objdump's AT&T form (size suffixes included).
if [ "${1:-}" = "--selftest" ]; then
  got=$(printf '%s\n' \
    '0000000000000000 <_f>:' \
    '       0: ptest %xmm0, %xmm1' '       5: pmulld %xmm0, %xmm1' \
    '       a: pcmpestri $0, %xmm0, %xmm1' '       f: pcmpgtq %xmm0, %xmm1' \
    '      14: popcntl %eax, %eax' '      18: crc32l %eax, %eax' \
    '      1c: vpermd %ymm0, %ymm1, %ymm2' '      21: vaddps %xmm0, %xmm1, %xmm2' \
    '      25: andnl %eax, %ebx, %ecx' '      2a: movq %rsp, %rbp' \
    '      2e: vmcall' '      31: vmxon (%rax)' '      35: vmread %rax, %rbx' '      39: verw 0x20(%rsp)' | classify)
  want="14 sse41=2 sse42=2 popcnt=1 crc32=1 avx=1 avx2_only=1 bmi=1"   # vmcall, vmxon, vmread count in the total only
  [ "$got" = "$want" ] && { echo "selftest ok: $got"; exit 0; }
  echo "selftest FAILED: got [$got] want [$want]"; exit 3
fi
T=$(mktemp -d /var/tmp/cpucensus.XXXX) || exit 2
trap 'rm -rf "$T"' EXIT
cat > "$T/c.c" <<'EOC'
/* One instruction per class, as inline asm so the compiler cannot fold or replace it. */
void f(void) {
    __asm__ volatile("ptest %%xmm0, %%xmm1\n\tpmulld %%xmm0, %%xmm1\n\tpcmpestri $0, %%xmm0, %%xmm1\n\tpcmpgtq %%xmm0, %%xmm1\n\t"
                     "popcnt %%eax, %%eax\n\tcrc32l %%eax, %%eax\n\tvpermd %%ymm0, %%ymm1, %%ymm2\n\tvaddps %%xmm0, %%xmm1, %%xmm2\n\t"
                     "andn %%eax, %%ebx, %%ecx" ::: "memory", "eax", "ebx", "ecx", "xmm1", "xmm2");
}
EOC
"$CLANG" -arch x86_64 -O1 -c "$T/c.c" -o "$T/hi.o" && "$CLANG" -arch x86_64 -O1 -c -x c - -o "$T/lo.o" <<<'int g(int a){return a*3;}' || { echo "STOP: could not build the controls"; exit 2; }
hi=$(count "$T/hi.o"); lo=$(count "$T/lo.o")
echo "control hi: $hi"; echo "control lo: $lo"
case "$hi" in *sse41=0*|*sse42=0*|*popcnt=0*|*crc32=0*|*avx=0*|*avx2_only=0*|*bmi=0*) echo "STOP: control missed a class it contains"; exit 3;; esac
case "$lo" in *sse41=0\ sse42=0\ popcnt=0\ crc32=0\ avx=0\ avx2_only=0\ bmi=0) ;; *) echo "STOP: control found a class it does not contain"; exit 3;; esac
for f in "$@"; do printf '%s: ' "$f"; count "$f"; done
