#!/bin/bash
# symcheck.sh <binary> [kpi sets] : every undefined symbol must be exported by a
# KPI set the bundle lists in OSBundleLibraries (IOKit, Libkern, Mach, Private),
# else it is reported.  Exit 1 if any are unresolved.
# KPI_DIR: folder holding kpi_IOKit.txt, kpi_Libkern.txt, ... (exported-symbol lists); set it before running
D=${KPI_DIR:-.}
bin="$1"; shift
sets="${*:-kpi_IOKit kpi_Libkern kpi_Mach kpi_Private}"
cat $(for s in $sets; do echo $D/$s.txt; done) | sort -u > /tmp/irq27_allowed.$$
nm -arch x86_64 -u "$bin" 2>/dev/null | awk '{print $NF}' | sort -u > /tmp/irq27_undef.$$
n=$(wc -l < /tmp/irq27_undef.$$)
miss=$(comm -23 /tmp/irq27_undef.$$ /tmp/irq27_allowed.$$)
echo "undefined: $n   unresolved: $(echo -n "$miss" | grep -c .)"
if [ -n "$miss" ]; then echo "$miss" | while read s; do
  k=$(grep -lx -- "$s" $D/kpi_*.txt 2>/dev/null | xargs -n1 basename 2>/dev/null | tr '\n' ' ')
  inker=$(grep -c -- " $s\$" $D/kernel.nm); echo "  MISSING $s  (other KPI: ${k:-none}; kernel symtab: $inker)"; done; rm -f /tmp/irq27_*.$$; exit 1; fi
rm -f /tmp/irq27_*.$$; exit 0
