#!/bin/bash
# Liberator Beta 12, 26B123. Fixed destinations. No mount or service changes.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
umask 022
cd -P "$(dirname "$0")"
ROOT=''
OWNER=0
A="$ROOT/usr/libexec/a2x"
N="$ROOT/Library/NullMoth"
G="$ROOT/Library/GPUBundles/NVMTLDriver.bundle"
S="$N/GeekAudio-System-26B123-r5.1"
UA="$N/libexec/a2x-userapps.sh"
L="$N/.GeekAudio-System-26B123-r5.1.lock"
RULES="${G%/*}/nvmtl-allow.txt"
NVK="${G%/*}/nvmtl/libvulkan_nouveau.dylib"
STOCK_RULES=247a8cf9398715a4cd973e0dd2293451181d01f3f34cce4ffff8b19f967b0628
METAL_RULES=e0d46dfab1171a70574d4809368a60929a1082373c1466c9c6456aebdf96f38f
STOCK_NVK=089b4a452f0849a5dedb200cc0105b4f1327acb5f678063cbb1746407fd83f14
plist='/System/Library/CoreServices/Applications/Archive Utility.app/Contents/Info.plist'
BASE=00f17d0862e5929d61f0aabedf838938cf3bd944c611169483a989a3464c3b86
LAUNCH=50ba0f48fb36cacaec5122101f5213cbc568adf8737d754f485bf505ca84801a
CACHE=65126abeed74e8d402b8b8e54e4f8dc88607a2b977932e6c4cceb09fd1ebbe16
INFO=6b2ad66db8d09037f177a23070f3628dcdaf8652c194259d8b081f478204a43f
OFFSET=2984364
GPU0=9f30a97efe829dac3a2df35c3dc74815a1969d57adbf1f8b715f35b176f81834
GPU1=d88c93a7e00bb00276e6e784a096ae6785808ea4b4e30cfbc2fef455e6a9b80e
GUESTSET=2826c8a3d852e252ac17343bf61b7ef9c26d85c1f7d7776f1e4ace9873cce74d
CACHE_SH=d909dac34ef8e1e7e54b927afb1f253c49d65a1169fed74d5fa9a8264b2ab5cc
h_CodeResources=8bdf3e31c232cc8f015c3c52e5f7f64313f177eb96031aee2d1c148c612e0c3a
h_MenuBarAgent=1895425dbd6c12bd80aa8559a1ce84c98bdf41d1664a1ce6b7676ac584586909
h_archive_template=e55522c5e8d45ed5787a34fd2e84e67b27f2c8f73776faddd1773da8e0bd96bd
h_ControlCenter=e22413b96ae59c4a88128318e4ea62c1ee72e45778fb2d94aec4b16cf27a3f3c
h_WindowManager=e17b8aee10927f6c34df039adb510a8c97d9c2db328d62845e063be69a8f3b66
h_a2xlaunch=510b83d5d7c17f1c78caed3906bf9dc2abdf9fe7735790e86c46ad14f282435c
h_NVMTLDriver=b507d872b03cd0b5390ee8ec91b13d1db6fbb23e0ed59083e86ae9603390d094
h_finder_spotlight=fa5f20c6d6e5868841ab09196b3c17bf54054168e946c8e651c8c1e6cf0a8c24
h_libnvmtl_translate_dylib=4b5513b53a42181185c5ef74d1a186e8b0c2aaf2a593c60296aaf67d3ba81166
h_cacheset_list=85e46080ae748869e555ca9b888cf2739c21d494f6857da3399411cb2324e926
h_profiles=cadea3bc53e41aaac462a85f1ed28230d77e11e303dc7629f78b652c4227188d
h_dock=7f472180c89e06b306de8e34111b40274cf86d7bdd36d146856fe30aa735aa44
h_entkey=b8c6aa3587bb4228af7de0fb0b7a8831a194ccad514486730639254a10e73438
h_swap=ece0ebfd1537c379b18bf89bb6a9a7e8b172950bb0c5327d2c34a566c1500968
GENERIC=a892d6710b81178d23b08ffa51a52323f621d23ecdc90f7217335a788a32be60
GENERIC_KIT=439030976244fff2194210adc068cef6708278c541f5f60aaf66261300f74e39
CAT=df38cc4d7b05b69aef94cf28c4ade0cb244d55d60f49a7e1ffc2c1bb1d0240cc
CAT_BASE=e516fe2ff902c0dd69f25b9977aeed525c5d5f8600c26dda2bd2ae2faf3aa731
CAT_PRE=c5a641e20c6b319ce262f35501e4a33ad371518f3538954234494cdccf245193
h_catalyst=83b4cf1ba832fe3f5072240a8bd6e3994b04818c89b0048fd864b86f6eea3e3a
UA_BASE=4597d0561df87ee2954cb5a9b652338a171455e2dbfe47e7830fb0b0c94f20ad
h_a2x_userapps_sh=f375c0e72d923af059c6a368176fb4de35365ab2e8ce3aa7849706489dc7fa6b
h_generic=df72dfa4f0b1531441424692a47282c092c4973e7e8fc5436ae1c2e5a2c23471

die() { echo "停止 | $*" >&2; exit 1; }
sha() { shasum -a 256 < "$1" | cut -d ' ' -f1; }
missing() { [[ ! -e "$1" && ! -L "$1" ]]; }
safe() {
    local m
    [[ ! -L "$1" && $(stat -f %u "$1") == "$OWNER" ]] || return 1
    m=$(stat -f %Lp "$1") || return 1
    (( (8#$m & 0022) == 0 ))
}
folder() { [[ -d "$1" ]] && safe "$1" || die "目录不存在或权限异常 $1"; }
gpu_hash() (
    cd -P "$1" || exit 1
    local bad
    bad=$(find . ! -type f ! -type d -print) || exit 1
    [[ -z "$bad" ]] || exit 1
    find -s . -type f -exec shasum -a 256 {} + | shasum -a 256 | cut -d ' ' -f1
)
digest() {
    if missing "$1"; then echo absent
    elif ! safe "$1"; then echo unsafe
    elif [[ -d "$1" ]]; then gpu_hash "$1" || echo unsafe
    elif [[ -f "$1" ]]; then sha "$1"
    else echo unsafe; fi
}
match() { [[ "$(digest "$1")" == "$2" ]] || die "与预期版本不一致 $1"; }
# The two files are a versioned pair. Never rebuild or replace a custom collection.
fb0=ad1b97b8f0034dca32b103b5b37814621ea92e9fcf0459206d6e403be124df17
kc0=cedaa1d2cf09d3aee68b4b07763b036172412fe57822faf5abfdee55a2fe4d09
fb1=7b317bcbc7bd0f7c8bf1465e6c489bd548fe4d45f44304f1c0022ce9f729b13f
kc1=6e3ac5d4ebb617dd0f3863801bd1d33f85859e4abbe3fa622cc921df9db3cf62
oldid=4DB5B787-BB16-88FA-557E-D82DBFAA44C5
newid=C9009390-D2FB-5CB8-D669-5DA47F985D4B
oldfb=6E99E266-FFC8-3EAF-A360-6F9EACA91F23
newfb=26F9D01F-ACE5-32FE-BB8C-00466B4ED8C3
dp_paths() {
    lib="$ROOT/Library"
    ext="$lib/Extensions/NVRMFB.kext"
    fb="$ext/Contents/MacOS/NVRMFB"
    kc="$lib/KernelCollections/AuxiliaryKernelExtensions.kc"
}
dp_paths
dp_safe() {
    local p
    for p in "$lib" "$N" "$lib/Extensions" "$ext" "$ext/Contents" "$ext/Contents/MacOS" "$lib/KernelCollections"; do
        [[ -d "$p" ]] && safe "$p" || return 1
    done
    [[ -f "$fb" && -f "$kc" && ! -L "$fb" && ! -L "$kc" &&
       "$(stat -f %d "$fb")" == "$(stat -f %d "$N")" && "$(stat -f %d "$kc")" == "$(stat -f %d "$N")" &&
       "$(stat -f '%u:%g:%OLp:%Sf:%l' "$fb")" == '0:0:755:-:1' &&
       "$(stat -f '%u:%g:%OLp:%Sf:%l' "$kc")" == '0:0:744:restricted:1' ]]
}
dp_meta() { stat -f '%u:%g:%OLp:%f:%l' "$1"; }
collection() {
    [[ "$(sysctl -n kern.auxiliaryfilesetuuid)" == "$1" ]] || return 1
    local loaded k
    loaded=$(kmutil showloaded --list-only 2>/dev/null) || return 1
    for k in NMXAudio NVAccel NVRMAGDC NVRMFB RTW89Bridge RTW89Wifi; do
        [[ "$loaded" == *"com.nullmoth.$k "* ]] || return 1
    done
    grep -F 'com.nullmoth.NVRMFB ' <<<"$loaded" | grep -F "$2" >/dev/null
}
stock_inputs() {
    [[ -x "$lib/NullMoth/bringup/auxkcload" && ! -L "$lib/NullMoth/bringup/auxkcload" ]] || return 1
    [[ "$(sysctl -n kern.kernelcacheuuid)" == 5CEE5ECF-B3A4-8213-3CF6-FA40BD3384EB &&
       "$(sysctl -n kern.systemfilesetuuid)" == 91FE3F70-886B-7404-5A8C-A3D893F512E4 ]] || return 1
    local base=/System/Library/KernelCollections
    [[ "$(sha "$base/BootKernelExtensions.kc")" == 46ec762055a482d6d3c8414a06e861deb1600211893576a8e09b8d69b2b11c3f &&
       "$(sha "$base/SystemKernelExtensions.kc")" == 262c64047e9058e923a2a62e9d2361667a310ad3d7ca220595ad76269ad76434 ]] || return 1
    ( cd "$lib/Extensions" && shasum -a 256 --strict -c - --quiet <<'FILES'
e4da3f1b6fcdec4db22748998fdf60293e79f834b83bd1226ee93c09dae65f9e  NMXAudio.kext/Contents/Info.plist
bc0a5ab6303e1ac0dd2b3f613fba6bd6223cdf087eab5e5cf0a1b0465dc53df2  NVAccel.kext/Contents/Info.plist
0d594b633d27b589c79ad8a80d8d12cc417d39844096efd9d80827a09fab639e  NVRMAGDC.kext/Contents/Info.plist
e0122033ad1ce7a5364db1ac321ed7ac6db246ef398ece3240a96d00d89dc936  NVRMFB.kext/Contents/Info.plist
c20300c8110ba00c180c123e45b225193b4479b1b1863c92e5404da949f63a01  RTW89Bridge.kext/Contents/Info.plist
1682fea5e13127fc57850a1327604166bf9b03b8d00306929fb5b0d8b67e55eb  RTW89Wifi.kext/Contents/Info.plist
58a323cd09ddc81bd5bdfd6d9862f815a527021796d535553405c6e3c25ce9f0  NMXAudio.kext/Contents/MacOS/NMXAudio
372cdfdbe8692fca3a1554627f97f538a2f11c5e86ea64825fc3926b30d24bf8  NVAccel.kext/Contents/MacOS/NVAccel
ebec3475b61da120977a6c4bc816d855787b947e60e09ca60456935c2d6a2571  NVRMAGDC.kext/Contents/MacOS/NVRMAGDC
5cf8c07f206170fb531c2324b60a12e460def5b30e49c93d075d8e208838388b  RTW89Bridge.kext/Contents/MacOS/RTW89Bridge
4c2b3fa2ee74b48dd99043f385b9be1dd5a3be4102d073ccd03378e8ec45bf18  RTW89Wifi.kext/Contents/MacOS/RTW89Wifi
FILES
    )
}
plan_dp() {
    if ! dp_safe; then
        echo '跳过 DP | 没有受支持的 NVRMFB 和辅助集合，或文件权限、标志不匹配'
        return 0
    fi
    local b k
    b=$(sha "$fb"); k=$(sha "$kc")
    if [[ "$b" == "$fb1" && "$k" == "$kc1" ]]; then
        echo '保留 DP | 已是 R5.1 版本'
    elif [[ "$b" != "$fb0" || "$k" != "$kc0" ]]; then
        echo '跳过 DP | 保留定制驱动或非原版辅助集合'
    elif ! stock_inputs || ! collection "$oldid" "$oldfb"; then
        echo '跳过 DP | 原版六扩展、内核、依赖或实载状态不匹配'
    else
        [[ "$(sha payload/NVRMFB)" == "$fb1" && "$(sha payload/AuxiliaryKernelExtensions.kc)" == "$kc1" ]] ||
            die 'DP 安装文件损坏'
        queue dp-fb 'NVRMFB · DP 换孔复用显示管线' "$fb0"
        queue dp-kc 'NullMoth 六扩展辅助集合 · 与 NVRMFB 成对更新' "$kc0"
    fi
}
dp_volume() { diskutil info -plist "$1" | plutil -extract VolumeUUID raw -; }
dp_plan() {
    grep -Fxq "dp-fb|$fb0|$fb1" "$S/plan" && grep -Fxq "dp-kc|$kc0|$kc1" "$S/plan"
}
dp_check_boot() {
    if ! grep -q '^dp-' "$S/plan"; then echo '本次安装未写入 DP 驱动。'; return 0; fi
    dp_plan && dp_safe && stock_inputs || die 'DP 记录或系统依赖已变化'
    if collection "$newid" "$newfb"; then
        echo 'R5.1 NVRMFB 已实载，六项扩展在运行。请实测换孔和画面。'
    else
        die '磁盘已更新，尚未确认 R5.1 驱动实载。请手动重启，若已重启请检查 auxkcload 日志。'
    fi
}
# Keep the existing metadata, including SF_RESTRICTED, until the atomic rename.
dp_put() {
    local key="$1" src="$2" expected="$3" wanted="$4" target
    target=$(path_for "$key") || return 1
    dp_safe && [[ "$(sha "$target")" == "$expected" ]] || return 1
    tmp=$(mktemp -d "$S/dp.XXXXXXXX") || return 1
    cp -p "$src" "$tmp/file" || return 1
    [[ "$(dp_meta "$tmp/file")" == "$(dp_meta "$target")" && "$(sha "$tmp/file")" == "$wanted" ]] || return 1
    mv -f "$tmp/file" "$target" || return 1
    dp_safe && [[ "$(sha "$target")" == "$wanted" ]] || return 1
    clear_tmp
}
# Recovery only. A separate boot can restore the driver pair from this data volume's own R5.1 journal.
recover_dp() {
    [[ "$EUID" == "$OWNER" && "$1" == /Volumes/* && -d "$1" && ! -L "$1" ]] || die '需要指定离线的 27.2 数据卷根目录'
    ROOT=$(cd -P "$1" && pwd)
    [[ "$ROOT" == /Volumes/* && "$ROOT" != /Volumes/*/* &&
       "$(stat -f %d "$ROOT")" != "$(stat -f %d /System/Volumes/Data)" &&
       "$(diskutil info -plist "$ROOT" | plutil -extract MountPoint raw -)" == "$ROOT" &&
       "$(diskutil info -plist "$ROOT" | plutil -extract GlobalPermissionsEnabled raw -)" == true ]] ||
        die '请指定已启用所有权的离线 27.2 数据卷'
    N="$ROOT/Library/NullMoth"
    S="$N/GeekAudio-System-26B123-r5.1"
    dp_paths
    dp_safe || die '离线驱动路径或文件属性不匹配'
    folder "$S"; folder "$S/original"; match_format 26B123-r5.1
    match "$S/plan" "$(cat "$S/ready")"
    dp_plan && [[ "$(dp_volume "$ROOT")" == "$(cat "$S/data-uuid")" ]] || die '备份不属于此卷或未安装 R5.1 驱动'
    match "$S/original/dp-fb" "$fb0"; match "$S/original/dp-kc" "$kc0"
    local b k
    b=$(sha "$fb"); k=$(sha "$kc")
    [[ ( "$b" == "$fb0" || "$b" == "$fb1" ) && ( "$k" == "$kc0" || "$k" == "$kc1" ) ]] ||
        die '驱动已被其他版本修改，停止回退'
    if [[ "$k" == "$kc1" ]]; then dp_put dp-kc "$S/original/dp-kc" "$kc1" "$kc0" || die '集合恢复失败'; fi
    if [[ "$b" == "$fb1" ]]; then dp_put dp-fb "$S/original/dp-fb" "$fb1" "$fb0" || die 'NVRMFB 恢复失败'; fi
    sync
    match "$fb" "$fb0"; match "$kc" "$kc0"
    if [[ -d "$N/.GeekAudio-System-26B123-r5.1.lock" && ! -L "$N/.GeekAudio-System-26B123-r5.1.lock" ]]; then
        rmdir "$N/.GeekAudio-System-26B123-r5.1.lock" || die '原版驱动已恢复，安装锁目录非空，请检查'
    fi
    echo '已恢复原版驱动。请手动进入 27.2，再运行 Uninstall.command 完成整包回退。'
}

path_for() {
    case "$1" in
        a2x-userapps.sh) echo "$UA" ;;
        dp-fb) echo "$fb" ;;
        dp-kc) echo "$kc" ;;
        settings-metal) echo "$RULES" ;;
        nvmtl) echo "$G" ;;
        a2xhost-mac|a2xhost-cat|a2xlaunch|cacheset.list) echo "$A/$1" ;;
        46d6b47d5e50ca52|64ac2aef8acb072d|ed6373b60f42eaac|635f18d2250d2d8c|91b2bd9efd8e05d4|2d61164737f3267b|b32f23529c5a65c2|DockHelper-26B123)
            echo "$A/hosts/$1/a2xhost-mac" ;;
        *) die "清单包含未知目标";;
    esac
}
baseline() {
    [[ $(sw_vers -buildVersion) == 26B123 && $(sysctl -n kern.osrelease) == 27.2.0 &&
       $(sysctl -n hw.cputype) == 7 && $(sysctl -n hw.optional.x86_64) == 1 ]] ||
        die '仅支持 Intel x86_64 macOS 27.2 (26B123 / Darwin 27.2.0)'
    folder "$N"; folder "$A"
    match "$A/a2xhost-mac.unsigned" "$BASE"
    [[ -x "$A/a2xhost" && -x "$A/a2xhost-mac" && -x "$A/a2xlaunch" ]] || die '必须先安装 Liberator Beta 12'
    missing "$A/hosts" || folder "$A/hosts"
    missing "$S" || folder "$S"
}
verify_file() {
    local f="$1" key="$2"
    case "$key" in
        dp-fb) [[ -f "$f" && "$(sha "$f")" == "$fb1" && "$(dp_meta "$f")" == "$(dp_meta "$fb")" ]] || return 1 ;;
        dp-kc) [[ -f "$f" && "$(sha "$f")" == "$kc1" && "$(dp_meta "$f")" == "$(dp_meta "$kc")" ]] || return 1 ;;
        settings-metal) [[ -f "$f" && $(digest "$f") == "$METAL_RULES" ]] || return 1 ;;
        a2x-userapps.sh) [[ -f "$f" && -x "$f" ]] && /bin/bash -n "$f" || return 1 ;;
        cacheset.list) [[ -f "$f" ]] || return 1 ;;
        nvmtl) codesign --verify --strict "$f/Contents/MacOS/libnvmtl_translate.dylib" && codesign --verify --strict "$f" || return 1 ;;
        *) [[ -x "$f" ]] && codesign --verify --strict "$f" || return 1 ;;
    esac
}
protect() {
    local key="$1"
    if [[ "$key" == dp-fb || "$key" == dp-kc ]]; then dp_safe || die '驱动路径或文件属性异常'
    elif [[ "$key" == a2x-userapps.sh ]]; then folder "$N/libexec"
    elif [[ "$key" == nvmtl || "$key" == settings-metal ]]; then folder "${G%/*}"
    elif [[ "$key" != a2xhost-mac && "$key" != a2xhost-cat && "$key" != a2xlaunch && "$key" != cacheset.list ]]; then
        missing "$A/hosts" || folder "$A/hosts"
        missing "$A/hosts/$key" || folder "$A/hosts/$key"
    fi
}
match_format() {
    [[ -f "$S/format" && "$(cat "$S/format")" == "$1" ]] || die "未知的备份格式 $S"
}
audit() {
    local key old new f count=0
    [[ -f "$S/complete" && -s "$S/plan" ]] || die '缺少完整安装记录。如先前安装中断，请运行 Uninstall.command。'
    match "$S/plan" "$(cat "$S/complete")"
    while IFS='|' read -r key old new; do
        protect "$key"
        f=$(path_for "$key")
        match "$f" "$new"
        if [[ "$key" == a2xhost-cat ]]; then cat_inputs || die 'Catalyst 依赖已变动'; fi
        if [[ "$key" == settings-metal ]]; then
            icon_stack "$GPU1" || die '图标规则对应的硬件或驱动已变动，请检查。'
        fi
        verify_file "$f" "$key" || die "签名或权限检查失败 $key"
        match "$S/original/$key" "$old"
        echo "通过 | $key"
        count=$((count+1))
    done < "$S/plan"
    echo "已核对 $count 项及原始备份。运行中的组件须在手动重启后另行确认。"
}
queue() {
    echo "可安装 | $1  $2"
    items[n]="$1"; before[n]="$3"; names[n]="$2"; n=$((n+1))
}
legacynv_ids() {
  ioreg -c IOPCIDevice -r -d 1 -l -w 0 2>/dev/null | awk '
    function flush() { if (v == "de100000" && d != "") print toupper(substr(d, 3, 2) substr(d, 1, 2)); v = ""; d = "" }
    /\+-o / { flush() }
    /"vendor-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); v = s }
    /"device-id" = </ { s = $0; sub(/.*</, "", s); sub(/>.*/, "", s); d = s }
    END { flush() }'
}
icon_stack() {
    local ids
    ids=$(legacynv_ids | awk '$0 != "1AEF"') || return 1
    [[ "$ids" == 2206 && -d "${G%/*}" && -d "${NVK%/*}" ]] || return 1
    safe "${G%/*}" && safe "${NVK%/*}" || return 1
    [[ -f "$NVK" && $(digest "$NVK") == "$STOCK_NVK" && $(digest "$G") == "$1" ]] || return 1
    codesign --verify --strict "$G"
}
plan_icons() {
    local gpu="$1" current
    if ! icon_stack "$gpu"; then
        echo '跳过 | 设置图标 Metal 规则要求单张 RTX 3080 (2206)、匹配的 NVMTL 和原版 Beta 12 NVK'
        return 0
    fi
    current=$(digest "$RULES")
    case "$current" in
        "$STOCK_RULES") queue settings-metal '系统设置图标 · 允许 iconservicesagent 使用 Metal' "$STOCK_RULES" ;;
        "$METAL_RULES") echo '保留 | 已允许 iconservicesagent 使用 Metal' ;;
        *) echo '跳过 | 图标规则缺失、已定制、为链接或权限不符' ;;
    esac
}
cat_inputs() {
    [[ $(digest "$A/a2xhost-cat.unsigned") == "$CAT_BASE" &&
       $(digest "$A/a2xpre.dylib") == "$CAT_PRE" ]]
}
plan_hosts() {
    local current
    current=$(digest "$A/a2xhost-mac")
    case "$current" in
        "$GENERIC"|"$GENERIC_KIT")
            verify_file "$A/a2xhost-mac" a2xhost-mac || die '通用宿主签名无效'
            queue a2xhost-mac 'loginwindow、WindowServer 等共用的 A2X 宿主' "$current" ;;
        *) echo '保留 | 通用宿主已更新或不匹配已知 Beta 12 文件' ;;
    esac
    current=$(digest "$A/a2xhost-cat")
    if [[ "$current" == "$CAT" ]] && cat_inputs; then
        verify_file "$A/a2xhost-cat" a2xhost-cat || die 'Catalyst 宿主签名无效'
        queue a2xhost-cat 'Mac Catalyst 的 A2X 宿主' "$current"
    else
        echo '保留 | Catalyst 宿主已更新，或宿主、模板、a2xpre.dylib 与 Beta 12 不匹配'
    fi
}
plan() {
    local key pr sum guest f cur group=yes launch
    plan_hosts
    if [[ -d "$N/libexec" ]] && safe "$N/libexec" && [[ $(digest "$UA") == "$UA_BASE" ]]; then
        verify_file "$UA" a2x-userapps.sh || die '原版应用转译脚本权限或语法异常'
        queue a2x-userapps.sh '保护自带 Intel 主程序的应用及内嵌助手' "$UA_BASE"
    else
        echo '保留 | A2X 用户应用脚本缺失、已定制或权限不匹配'
    fi
    [[ "$(sha "$profiles")" == "$h_profiles" ]] || die '专用宿主清单损坏'
    launch=$(digest "$A/a2xlaunch")
    if [[ "$launch" != "$LAUNCH" ]]; then group=no; fi
    for key in b32f23529c5a65c2 DockHelper-26B123; do
        protect "$key"
        missing "$(path_for "$key")" || group=no
    done
    while IFS='|' read -r key pr sum guest; do
        protect "$key"
        f=$(path_for "$key")
        if [[ "$pr" == dock && "$group" == no ]]; then echo "保留 | ${guest##*/}  已有专用宿主或自定义分派器"; continue; fi
        cur=$(digest "$f")
        if [[ "$cur" != absent ]]; then echo "保留 | ${guest##*/}  已有专用宿主"; continue; fi
        [[ -f "$guest" && $(sha "$guest") == "$sum" ]] || die "本机组件版本不匹配 $guest"
        if [[ "$pr" == archive.template ]]; then
            [[ $(sha "$plist") == "$INFO" && -x "${plist%/*}/XPCServices/AUHelperService.xpc/Contents/MacOS/AUHelperService" ]] || die '归档实用工具版本不匹配'
            codesign --verify --strict "${plist%/Contents/*}"
        fi
        queue "$key" "${guest##*/}" "$cur"
    done < "$profiles"
    if [[ "$group" == yes ]]; then queue a2xlaunch 'Dock 分派器' "$LAUNCH"; fi
    cur=$(digest "$A/cacheset.list")
    case "$cur" in
        "$CACHE") match "$A/cacheset.sh" "$CACHE_SH"; match "$A/guestset" "$GUESTSET"; queue cacheset.list '预览' "$CACHE" ;;
        "$h_cacheset_list") echo '保留 | 预览清单已更新' ;;
        *) echo '跳过 | 预览清单与 Beta 12 不同' ;;
    esac
    if [[ -d "$G" && ! -L "${G%/*}" ]] && safe "${G%/*}" && [[ $(digest "$G") == "$GPU0" ]]; then
        codesign --verify --strict "$G"
        queue nvmtl 'NVMTL 合并版 · 含 QQ 识码相关的 GPU 归约修复' "$GPU0"
        plan_icons "$GPU0"
    else echo '跳过 | 仅安装到原版 Beta 12 NVMTL，保留现有驱动和图标规则'; fi
    plan_dp
    echo "本次适用 $n 项。完整安装所有匹配的 Beta 12 组件。"

}
# Copy and authenticate each input in the private backup directory before use.
take() {
    local src="$1" dst="$2" mode="$3" var
    var="h_${src##*/}"; var=${var//-/_}; var=${var//./_}
    [[ -f "$src" && ! -L "$src" ]] || die "无效的文件 $src"
    install -m "$mode" "$src" "$dst"
    match "$dst" "${!var}"
}
host() {
    local id="$1" dest="$2" key pr sum guest raw
    while IFS='|' read -r key pr sum guest; do
        [[ "$key" == "$id" ]] || continue
        [[ "$(sha "$guest")" == "$sum" ]] || die '来宾程序版本不匹配'
        raw=$("$S/entkey" "$guest"); raw=${raw%% *}
        if [[ "$id" == DockHelper-26B123 ]]; then [[ "$raw" == cbf29ce484222325 ]] || die "DockHelper 签名不符"
        else [[ "$raw" == "$id" ]] || die "来宾标识不符 $id"; fi
        take "payload/$pr" "$dest" 755
        case "$id" in
            46d6b47d5e50ca52|64ac2aef8acb072d|DockHelper-26B123) return 0 ;;
            2d61164737f3267b)
                [[ $(sha "$plist") == "$INFO" ]] || die '归档实用工具元数据不符'
                dd if="$plist" of="$dest" bs=1 seek="$OFFSET" conv=notrunc 2>/dev/null ;;
        esac
        "$S/entkey" -x "$guest" > "$S/guest.plist"
        plutil -lint -s "$S/guest.plist"
        codesign -fs - --timestamp=none -i .a2xhost-mac --entitlements "$S/guest.plist" "$dest"
        rm "$S/guest.plist"
        return 0
    done < "$profiles"
    die "缺少专用宿主配置 $id"
}
stage() {
    local key="$1" old="$2" f t new
    f=$(path_for "$key"); t="$S/new/$key"
    match "$f" "$old"
    if [[ "$old" != absent ]]; then
        if [[ "$key" == dp-fb || "$key" == dp-kc ]]; then
            cp -p "$f" "$S/original/$key"
            [[ "$(dp_meta "$S/original/$key")" == "$(dp_meta "$f")" ]] || die '驱动备份标志未保留'
        else
            cp -R "$f" "$S/original/$key"
        fi
        match "$S/original/$key" "$old"
    fi
    case "$key" in
        dp-fb|dp-kc)
            local payload filehash
            if [[ "$key" == dp-fb ]]; then
                payload=payload/NVRMFB; filehash="$fb1"
                dp_volume /System/Volumes/Data >"$S/data-uuid"
                grep -Eq '^[0-9A-F-]{36}$' "$S/data-uuid" || die '无法核实当前数据卷'
            else
                payload=payload/AuxiliaryKernelExtensions.kc; filehash="$kc1"
            fi
            [[ -f "$payload" && ! -L "$payload" ]] || die '缺少 DP 组件'
            cp -p "$f" "$t"
            cat "$payload" >"$t"
            match "$t" "$filehash" ;;
        nvmtl)
            t="$S/new/NVMTLDriver.bundle"
            cp -R "$S/original/$key" "$t"
            take payload/NVMTLDriver "$t/Contents/MacOS/NVMTLDriver" 755
            take payload/libnvmtl_translate.dylib "$t/Contents/MacOS/libnvmtl_translate.dylib" 755
            take payload/CodeResources "$t/Contents/_CodeSignature/CodeResources" 644
            match "$t" "$GPU1" ;;
        settings-metal)
            match "$S/original/$key" "$STOCK_RULES"
            sed '/^# the icon agent draws on the CPU:/d; /^-iconservicesagent$/d' "$S/original/$key" > "$t"
            chmod 644 "$t"
            match "$t" "$METAL_RULES" ;;
        a2xhost-mac|a2xhost-cat)
            local ident
            if [[ "$key" == a2xhost-cat ]]; then
                cat_inputs || die 'Catalyst 依赖已变动'
                take payload/catalyst "$t" 755
                ident=ai2-cat-55554944dbca3e33638432fdbc496879ff0b973c
            else
                take payload/generic "$t" 755
                ident=.a2xhost-mac
            fi
            codesign -d --entitlements - --xml "$S/original/$key" > "$S/common.plist"
            plutil -lint -s "$S/common.plist"
            codesign -fs - --timestamp=none -i "$ident" --entitlements "$S/common.plist" "$t"
            codesign -d --entitlements - --xml "$t" > "$S/checked.plist"
            cmp "$S/common.plist" "$S/checked.plist"
            rm "$S/common.plist" "$S/checked.plist" ;;
        a2x-userapps.sh) take payload/a2x-userapps.sh "$t" 755 ;;
        a2xlaunch) take payload/a2xlaunch "$t" 755 ;;
        cacheset.list) take payload/cacheset.list "$t" 644 ;;
        *) host "$key" "$t" ;;
    esac
    verify_file "$t" "$key" || die "预制文件校验失败 $key"
    new=$(digest "$t"); [[ $new =~ ^[0-9a-f]{64}$ ]] || die "无法计算校验值 $key"
    printf '%s|%s|%s\n' "$key" "$old" "$new" >> "$S/plan"
}
# Atomically exchange populated bundles on the destination volume.
put() {
    local key="$1" src="$2" expected="$3" wanted="$4" f parent op=swap
    f=$(path_for "$key") || return 1
    parent=${f%/*}
    protect "$key"
    if [[ "$key" == dp-fb || "$key" == dp-kc ]]; then
        dp_put "$key" "$src" "$expected" "$wanted" || return 1
        return 0
    fi
    if [[ "$expected" == absent ]]; then
        op=move
        for dir in "$A/hosts" "$parent"; do
            if missing "$dir"; then
                echo "$dir" >> "$S/dirs" || return 1
                mkdir -m 755 "$dir" || return 1
            fi
            folder "$dir"
        done
    fi
    tmp=$(mktemp -d "$parent/.ga26B123.XXXXXXXX") || return 1
    if [[ "$wanted" == absent ]]; then
        [[ $(digest "$f") == "$expected" ]] || return 1
        "$S/swap" move "$f" "$tmp/saved" || return 1
    else
        cp -R "$src" "$tmp/${f##*/}" || return 1
        [[ $(digest "$tmp/${f##*/}") == "$wanted" && $(digest "$f") == "$expected" ]] || return 1
        "$S/swap" "$op" "$tmp/${f##*/}" "$f" || return 1
    fi
    [[ $(digest "$f") == "$wanted" ]] || return 1
    clear_tmp
}
clear_tmp() { if [[ -n "$tmp" ]]; then rm -rf "$tmp" || return 1; tmp=''; fi; }
restore() {
    local key old new f cur dir
    [[ -e "$S/ready" ]] || return 0
    if grep -q '^dp-' "$S/plan"; then
        dp_plan && dp_safe && [[ "$(dp_volume /System/Volumes/Data)" == "$(cat "$S/data-uuid")" ]] || return 1
        [[ "$(dp_meta "$S/original/dp-fb")" == "$(dp_meta "$fb")" &&
           "$(dp_meta "$S/original/dp-kc")" == "$(dp_meta "$kc")" ]] || return 1
    fi
    [[ $(sha "$S/plan") == "$(cat "$S/ready")" && $(sha "$S/swap") == "$h_swap" ]] || return 1
    while IFS='|' read -r key old new; do
        protect "$key"
        f=$(path_for "$key") || return 1
        cur=$(digest "$f") || return 1
        [[ "$cur" == "$old" || "$cur" == "$new" ]] || { echo "已被其他版本修改，保留 $f" >&2; return 1; }
        [[ $(digest "$S/original/$key") == "$old" ]] || return 1
    done < "$S/plan"
    while IFS='|' read -r key old new; do
        f=$(path_for "$key") || return 1
        [[ $(digest "$f") != "$old" ]] || continue
        put "$key" "$S/original/$key" "$new" "$old" || return 1
        echo "已回退 | $key"
    done < "$S/plan"
    if dp_plan; then sync; fi
    while IFS= read -r dir; do
        [[ "$dir" == "$A/hosts/"* && "${dir##*/}" =~ ^[A-Za-z0-9-]+$ ]] || continue
        rmdir "$dir" 2>/dev/null || :
    done < "$S/dirs"
    if grep -Fxq "$A/hosts" "$S/dirs"; then rmdir "$A/hosts" 2>/dev/null || :; fi
}
cleanup() {
    local rc=$?
    trap - EXIT
    trap '' INT TERM HUP
    set +e
    clear_tmp
    if [[ "$started" == yes ]]; then
        echo '安装未完成，正在核对并回退。' >&2
        if restore; then rm -rf "$S"; echo '已撤销本次安装。' >&2
        else echo "回退未完成，已保留备份 $S。请检查后运行 Uninstall.command。" >&2; fi
    fi
    clear_tmp
    rmdir "$L"
    exit "$rc"
}
n=0; tmp=''; started=no; profiles=payload/profiles
if [[ "${1:-}" == recover ]]; then
    [[ $# == 2 ]] || exit 2
    trap clear_tmp EXIT
    recover_dp "$2"
    exit 0
fi
baseline
case "${1:-}" in
    check)
        if missing "$S"; then plan; else echo '发现 R5.1 记录，请用 Verify.command 核对。'; fi
        if mount | grep -F ' on / (' | grep -q 'read-only'; then echo '注意：系统卷只读时无法写入 A2X，安装器不会重新挂载。'; fi
        exit 0 ;;
    install|uninstall|verify) [[ "$EUID" == "$OWNER" ]] || die '请使用对应的 .command 入口。' ;;
    *) die '请使用 Install.command、Verify.command 或 Uninstall.command' ;;
esac
if [[ "$1" == verify ]]; then match_format 26B123-r5.1; audit; dp_check_boot; exit 0; fi
mkdir -m 700 "$L" || die "安装锁已存在或目录不可写 $L"
trap cleanup EXIT
trap 'exit 1' INT TERM HUP
if [[ "$1" == uninstall ]]; then
    if missing "$S"; then echo '没有本包的安装记录。'; exit 0; fi
    [[ -f "$S/format" && "$(cat "$S/format")" == 26B123-r5.1 ]] || die '未知的备份格式，保留原文件'
    restore || die "回退中止，备份仍在 $S"
    rm -rf "$S"
    echo '已回退本包管理的组件。请自行重启。'
    exit 0
fi
if ! missing "$S"; then match_format 26B123-r5.1; echo '已有 R5.1 记录。未改动，请用 Verify.command 检查。'; exit 0; fi
mkdir -m 700 "$S"
started=yes
echo 26B123-r5.1 > "$S/format"
mkdir "$S/original" "$S/new"
touch "$S/dirs" "$S/plan"
take bin/swap "$S/swap" 755
take bin/entkey "$S/entkey" 755
take payload/profiles "$S/profiles" 644
profiles="$S/profiles"
plan
if (( n == 0 )); then
    started=no; rm -rf "$S"; echo '没有可自动覆盖的匹配项，未写入组件。'; exit 0
fi
for ((i=0;i<n;i++)); do stage "${items[i]}" "${before[i]}"; done
if grep -q '^dp-' "$S/plan"; then
    dp_plan && dp_safe && stock_inputs && collection "$oldid" "$oldfb" || die '准备期间 DP 集合或加载状态发生变化'
    match "$fb" "$fb0"; match "$kc" "$kc0"
fi
sha "$S/plan" > "$S/ready.tmp"
mv "$S/ready.tmp" "$S/ready"
if dp_plan; then sync; fi
while IFS='|' read -r key old new; do
    t="$S/new/$key"; if [[ "$key" == nvmtl ]]; then t="$S/new/NVMTLDriver.bundle"; fi
    if [[ "$key" == settings-metal ]]; then
        icon_stack "$GPU1" || die '图标渲染环境已变动，取消更新。'
    fi
    put "$key" "$t" "$old" "$new" || die "无法写入 $key，请检查目标卷是否允许写入。"
    echo "已写入 | $key"
done < "$S/plan"
if dp_plan; then sync; fi
cp "$S/ready" "$S/complete"
audit
started=no
rm -rf "$S/new"
echo "备份目录 $S"
echo '安装完成。请保存工作后自行重启。'
