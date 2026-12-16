#!/bin/bash
# On the build Mac: what the 27.2 Wi-Fi family asks of a driver. Lists the family's driver-facing classes' methods and
# which of them Apple's own Intel-side Broadcom driver defines for its own classes (names only, no code).
E=/opt/nullmoth/work/igpu27/kdk27/KDK.pkg/Payload/System/Library/Extensions
F=$E/IO80211Family.kext/Contents/MacOS/IO80211Family
for D in AppleBCMWLANCoreMac AppleBCMWLANCore; do
  B=$E/$D.kext/Contents/MacOS/$D; [ -f "$B" ] || continue
  echo "== $D: archs $(lipo -archs "$B"), $(du -h "$B" | cut -f1)"
  nm -arch x86_64 -U "$B" 2>/dev/null | grep "__ZTV" | c++filt | sed 's/.*vtable for //' | grep -v MetaClass | tr '\n' ' '; echo
done
nm -arch x86_64 -gU "$F" | c++filt | sed 's/^[0-9a-f]* . //' > /tmp/fam.txt
for C in IO80211Controller IO80211InfraInterface IO80211SkywalkInterface IO80211InfraProtocol; do
  grep "^$C::" /tmp/fam.txt | sed "s/^$C:://; s/(.*//" | sort -u > /tmp/fam-$C.txt
  echo "== $C: $(wc -l < /tmp/fam-$C.txt | tr -d ' ') method names"
done
B=$E/AppleBCMWLANCoreMac.kext/Contents/MacOS/AppleBCMWLANCoreMac
nm -arch x86_64 -U "$B" 2>/dev/null | c++filt | sed 's/^[0-9a-f]* . //' | grep "::" > /tmp/drv.txt
echo "== driver classes and how many of their method names are also IO80211Controller / InfraInterface / SkywalkInterface names"
sed 's/::.*//' /tmp/drv.txt | sort | uniq -c | sort -rn | head -12
for C in IO80211Controller IO80211SkywalkInterface IO80211InfraInterface IO80211InfraProtocol; do
  sed 's/^[A-Za-z0-9_]*:://; s/(.*//' /tmp/drv.txt | sort -u | comm -12 - /tmp/fam-$C.txt > /tmp/both-$C.txt
  echo "== names the driver defines that are also $C names: $(wc -l < /tmp/both-$C.txt | tr -d ' ')"
  tr '\n' ' ' < /tmp/both-$C.txt; echo
done
echo "== apple80211 request handlers in the family's controller (get/set names)"
grep -E "^IO80211(Controller|SkywalkInterface|InfraInterface)::(get|set)[A-Z_]" /tmp/fam.txt | sed 's/(.*//' | sort -u | wc -l
