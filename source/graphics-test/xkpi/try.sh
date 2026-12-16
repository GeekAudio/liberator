#!/bin/bash
# try.sh <src>: compile, then show the first distinct errors (paths shortened)
cd ${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}
./cc.sh "$1" > last.log 2>&1
n=$(grep -c "error:" last.log)
echo "errors: $n"
grep -E "error:" last.log | sed -E "s|/opt/nullmoth/build/gpu-src/||; s|kpi/freebsd-src/sys/compat/linuxkpi/|LKPI/|; s|kpi/drm-kmod/|DK/|" | awk "!seen[\$0]++" | head -${2:-25}
