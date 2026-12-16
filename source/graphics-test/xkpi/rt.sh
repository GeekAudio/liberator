#!/bin/bash
# rt.sh: rebuilds the port's runtime against the current headers: LinuxKPI's runtime sources (forks from
# override/src replace the originals of the same name; sources the port replaces or does not use are left out),
# the port's own LinuxKPI-side files, bsdcompat/src and the xnu glue. Prints failures only, then counts.
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
L=/opt/nullmoth/build/gpu-src/kpi/freebsd-src/sys/compat/linuxkpi/common/src
cd "$X" || exit 1
# networking, USB and wireless are not part of the GPU driver; i2c/i2cbb are replaced by nmx_linux_i2c.c;
# cmdline and eventfd are unused (drm-kmod's own headers answer them)
SKIP=" linux_80211 linux_80211_macops linuxkpi_80211_pm linux_netdev linux_usb linux_i2c linux_i2cbb linux_cmdline linux_eventfd "
rm -f lkobj/*.o srcobj/*.o xnuobj/*.o
logs=()   # this run's compile logs, for the warning ceiling
# LinuxKPI's and Concurrency Kit's own sources, compiled as they are upstream, are third-party code: the warnings below are
# theirs. The port's own sources and its forks of LinuxKPI sources (override/src) get no such exception.
TP=(-Wno-sign-conversion -Wno-shorten-64-to-32 -Wno-implicit-int-conversion -Wno-implicit-int-conversion-on-negation
    -Wno-conditional-uninitialized -Wno-shadow -Wno-incompatible-pointer-types-discards-qualifiers -Wno-incompatible-pointer-types)
fail=0; n=0
for f in $L/*.c override/src/*.c; do
    b=$(basename "$f" .c)
    case "$SKIP" in *" $b "*) continue ;; esac
    [ "$f" != "override/src/$b.c" ] && [ -f "override/src/$b.c" ] && continue
    n=$((n + 1))
    case "$f" in override/*) tp=() ;; *) tp=("${TP[@]}") ;; esac   # the port's own sources and its LinuxKPI forks are checked
    ./cclk.sh "$f" ${tp[@]+"${tp[@]}"} > "lklogs/$b.log" 2>&1 || { echo "LK FAIL $b"; fail=$((fail + 1)); }; logs+=("lklogs/$b.log")
done
# Concurrency Kit's epoch reclamation (BSD-2-Clause), under LinuxKPI's RCU
CK=/opt/nullmoth/build/gpu-src/kpi/freebsd-src/sys/contrib/ck/src
n=$((n + 1))
./cclk.sh "$CK/ck_epoch.c" "${TP[@]}" > lklogs/ck_epoch.log 2>&1 || { echo "LK FAIL ck_epoch"; fail=$((fail + 1)); }; logs+=(lklogs/ck_epoch.log)
for f in bsdcompat/src/*.c; do
    b=$(basename "$f" .c); n=$((n + 1))
    ./ccsrc.sh "$f" > "srclog_$b.txt" 2>&1 || { echo "SRC FAIL $b"; fail=$((fail + 1)); }; logs+=("srclog_$b.txt")
done
for f in xnu/*.cpp; do
    b=$(basename "$f" .cpp); n=$((n + 1))
    ./ccxx.sh "$f" > "xlog_$b.txt" 2>&1 || { echo "XNU FAIL $b"; fail=$((fail + 1)); }; logs+=("xlog_$b.txt")
done
echo "runtime sources: $n  failed: $fail"
# every runtime log of this run, LinuxKPI's and FreeBSD's own headers included: the ceiling keeps the total from growing
bash ./warn_ceiling.sh xkpi-runtime "$(cat "${logs[@]}" | grep -c 'warning:')" || exit 4
