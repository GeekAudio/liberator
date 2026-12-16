#!/bin/bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# run.sh [out dir]: builds the safe-attach simulator twice and runs both. Host only: no kernel, no GPU, no root.
#   safe      the core as the kext builds it: every arm must PASS
#   upstream  -DNMX_SAFE_OLD, the waits, reset and ladder as upstream amdgpu has them: every guard arm must FAIL and
#             every positive control must PASS (the negative control)
# Exit 0 only when both expectations hold. Each binary is limited to 120 s of CPU.
set -u
H=$(cd "$(dirname "$0")" && pwd)
C="$H/../../xkpi/override/amd"
O=${1:-$(mktemp -d)}
mkdir -p "$O"
CC=${CC:-cc}
F="-std=c11 -O1 -g -Wall -Wextra -Wno-unused-parameter -DNMX_SAFE_HOST -I$C -I$H"
SRC="$C/nmx_amdgpu_safe.c $H/sim.c $H/test_safe_attach.c"
$CC $F -o "$O/safe" $SRC || { echo "BUILD FAILED: safe"; exit 2; }
$CC $F -DNMX_SAFE_OLD -Wno-unused-variable -Wno-unused-but-set-variable -o "$O/upstream" $SRC || { echo "BUILD FAILED: upstream"; exit 2; }
( ulimit -t 120; "$O/safe" ); a=$?
echo
( ulimit -t 120; "$O/upstream" ); b=$?
echo
echo "safe: $([ $a -eq 0 ] && echo PASS || echo FAIL)   upstream negative control: $([ $b -eq 0 ] && echo PASS || echo FAIL)"
[ $a -eq 0 ] && [ $b -eq 0 ]
