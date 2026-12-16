#!/bin/bash
# all.sh [N]: compiles every source of the AMD render path in parallel and ranks the remaining errors (top N).
# Sources are exactly what drm-kmod's Makefiles build for amdgpu (minus the display core), drm, ttm and dmabuf,
# evaluated against amd.flags, minus files that are GPL-only or built on FreeBSD file descriptors or its console;
# the port supplies its own code for those.
X=${NMX_XKPI:-/opt/nullmoth/build/gpu-src/xkpi}   # the build copy of xkpi/; set NMX_XKPI to build elsewhere
K=/opt/nullmoth/build/gpu-src/kpi
cd "$X" || exit 1
./tree-setup.sh || exit 1
mkdir -p logs && rm -f logs/*.log logs/*.failed

# amdgpu_dm_crc.c: CRC capture is a debugfs feature (no debugfs on macOS; its header stubs the hooks to NULL)
# gmc_v12_0.c gmc_v11_0.c amdgpu_psp.c amdgpu_ucode.c: forked by fork_amdgpu.py into override/amd (the boot
# framebuffer reservation and the PSP/GART diagnostics); override/amd also holds the port's own AMD-side sources
# amdgpu_device.c smu_cmn.c: forked by fork_amdgpu.py for safe attach (nmx_amdgpu_safe*.c, bounded waits, staged RDNA 4)
EXCLUDE="amdgpu_dm_crc.c drm_gem_ttm_helper.c drm_writeback.c drm_hdcp_helper.c sync_file.c dma-fence-unwrap.c dma-buf.c dma-buf-kmod.c linux_fb.c vt_drmfb.c drm_os_freebsd.c gmc_v12_0.c gmc_v11_0.c amdgpu_psp.c amdgpu_ucode.c gfx_v12_0.c mes_v12_0.c amdgpu_device.c smu_cmn.c gmc_v6_0.c gmc_v7_0.c gmc_v8_0.c gmc_v9_0.c gmc_v10_0.c"
/opt/homebrew/bin/python3 fork_amdgpu.py "$K/drm-kmod" override/amd >/dev/null || exit 1
/opt/homebrew/bin/python3 srclist.py "$K/drm-kmod" amd.flags amd/amdgpu drm ttm dmabuf 2>/dev/null > srcs.all
: > srcs.txt
while read -r f; do
    case " $EXCLUDE " in
        *" $(basename "$f") "*) ;;
        *) echo "$f" >> srcs.txt ;;
    esac
done < srcs.all

# DRM sources drm-kmod builds in other modules that the AMD driver also calls (MIT or GPL-2.0-or-MIT)
# drm_mipi_dsi.c: i915 drives DSI panels through it (MIT)
EXTRA="drm_client.c drm_client_modeset.c drm_panel_orientation_quirks.c drm_mipi_dsi.c"
for e in $EXTRA; do echo "$K/drm-kmod/drivers/gpu/drm/$e" >> srcs.txt; done
for f in "$X"/override/amd/*.c; do echo "$f" >> srcs.txt; done
n=$(wc -l < srcs.txt | tr -d ' ')
xargs -P 10 -n 1 ./one.sh < srcs.txt
bad=$(ls logs/*.failed 2>/dev/null | wc -l | tr -d ' ')
echo "sources: $n  compiled: $((n - bad))  failed: $bad"
bash ./warn_ceiling.sh nmxgpu-amd "$(cat logs/*.log | grep -c 'warning:')" || exit 4
for f in logs/*.failed; do [ -e "$f" ] && cat "${f%.failed}.log"; done | grep -h "error:" | sed -E 's|^[^ ]*/([^/]+:[0-9]+):[0-9]+: error: |\1 |' | sed -E 's/^[^ ]+ //' \
    | sort | uniq -c | sort -rn | head -"${1:-40}"
