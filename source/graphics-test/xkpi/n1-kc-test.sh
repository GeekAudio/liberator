#!/bin/bash
# nouveau kernel-collection link test (a release gate) for the nouveau kext.
# usage: sudo bash n1-kc-test.sh <dir holding NMXNouveau.kext NMXGood.kext NMXBad.kext, from n1-kext.sh>
# Run on an Intel Mac: an arm64 Mac cannot build an x86_64 kernel collection. Nothing is installed: each kext is
# copied root-owned into its own temp repo and linked into a throwaway auxiliary collection under /var/tmp. Order is the controls first:
#   NMXGood  (the NMXGPU kext as built today) MUST link, else the tool or the host cannot judge anything;
#   NMXBad   (a planted symbol nothing exports)  MUST be refused, else the test is blind;
#   NMXNouveau is judged only if both controls behaved. One kext per collection, because all three carry the same bundle id.
set -u
D=${1:?dir with the three kexts}
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 2; }
[ "$(uname -m)" = x86_64 ] || { echo "this host is $(uname -m): run on an Intel Mac"; exit 2; }
for k in NMXNouveau NMXGood NMXBad; do [ -d "$D/$k.kext" ] || { echo "missing $D/$k.kext"; exit 2; }; done
KARG=(--allow-missing-kdk); [ -f /System/Library/Kernels/kernel ] && KARG+=(--kernel /System/Library/Kernels/kernel)
KB=/System/Library/KernelCollections/BootKernelExtensions.kc; KS=/System/Library/KernelCollections/SystemKernelExtensions.kc
T=$(mktemp -d /var/tmp/nmxn1kc.XXXX) || exit 2
link_one() {  # <name>: 0 = linked and listed by kmutil inspect
  n=$1; R=$T/$n.repo; mkdir -p "$R"; cp -R "$D/$n.kext" "$R/" && chown -R root:wheel "$R" && chmod -R go-w "$R" || return 9
  kmutil create -n aux --volume-root / "${KARG[@]}" -B $KB -S $KS --repository "$R" -A "$T/$n.kc" -z > "$T/$n.log" 2>&1 || return 1
  [ -s "$T/$n.kc" ] || return 2
  kmutil inspect -a x86_64 -A "$T/$n.kc" 2>/dev/null | grep -q 'com\.nullmoth\.NMXGPU' || return 3
  return 0
}
link_one NMXGood;     g=$?
link_one NMXBad;      b=$?
echo "CONTROL known-good NMXGPU links: $([ $g = 0 ] && echo yes || echo "NO (rc $g)")   planted-symbol kext refused: $([ $b != 0 ] && echo yes || echo "NO (it linked)")"
if [ $g != 0 ] || [ $b = 0 ]; then echo "a control failed; the result for NMXNouveau means nothing. log dir $T"; tail -8 "$T/NMXGood.log"; exit 3; fi
link_one NMXNouveau;  n=$?
if [ $n = 0 ]; then echo "PASS: NMXNouveau links into a kernel collection on this host ($(sw_vers -productVersion))"; rm -rf "$T"; exit 0; fi
echo "FAIL: NMXNouveau rc $n (1 kmutil refused, 2 no output, 3 not listed); the reason:"; grep -iE 'undefined|unresolved|not exported|error|refus|missing' "$T/NMXNouveau.log" | head -30; echo "full log $T/NMXNouveau.log"; exit 1
