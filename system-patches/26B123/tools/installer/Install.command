#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd -P "$(dirname "$0")"
here=$PWD
echo 'Liberator Beta 12  ·  26B123  ·  GeekAudio R5.2'
[[ $EUID != 0 ]] || { echo '请在当前桌面账户中双击运行，不要用 sudo 打开 .command。' >&2; exit 2; }
shasum -a 256 --strict -c SHA256SUMS --quiet
echo '安装包 SHA-256 校验通过。'
if [[ $(sw_vers -buildVersion) != 26B123 || $(sysctl -n hw.cputype) != 7 ||
      $(sysctl -n hw.optional.x86_64) != 1 || $(sysctl -n kern.osrelease) != 27.2.0 ]]; then
    echo '仅适用于 Intel x86_64 macOS 27.2 (26B123)，已停止。' >&2
    exit 1
fi

record=/Library/NullMoth/GeekAudio-System-26B123-r5.2
admin() {
    /usr/bin/sudo /usr/bin/env -i HOME=/var/root PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C /bin/bash -c '
        set -euo pipefail
        code=$(cat "$1/install.sh")
        [[ "$(printf "%s\n" "$code" | shasum -a 256 | cut -d " " -f1)" == "93b7018d822cbb7e61b005d45ef98a8170eb5c50a41ebd987f3085226110f0ad" ]] || { echo "安装脚本校验失败" >&2; exit 1; }
        exec /bin/bash -c "$code" "$1/install.sh" "$2"
    ' installer "$here" "$1"
}

settings() {
    local rc=0
    if [[ "$EUID" != "$(stat -f %u /dev/console)" ]]; then
        echo '跳过系统设置检查，请在发生问题的桌面账户中运行。' >&2
        return 1
    fi
    echo '核对系统设置的链接和图标。'
    if [[ "$1" == apply ]]; then
        echo '若刚更新 Metal 规则，当前会话可能仍用旧渲染方式。请重启后再核验。'
        /bin/bash bin/system-settings.sh --apply || rc=1
        bin/settings_icons --refresh-blank >/dev/null || :
    else
        /bin/bash bin/system-settings.sh || rc=1
    fi
    if bin/settings_icons | awk '/foreground=[0-9-]+$/ {n++; if ($NF ~ /=(0|-[0-9]+)$/) {bad++;print}} END {printf "图标检查 %d 项，异常 %d 项。\n",n,bad; if (n != 136 || bad) exit 1}'; then :
    else rc=1; fi
    if (( rc )); then echo '系统设置仍有异常或无法读取。请参阅使用说明，安装文件的核验结果单独列出。' >&2; fi
    return "$rc"
}

if [[ $# == 1 && "$1" == --check ]]; then
    /bin/bash install.sh check
    echo '只读预检完成。未执行安装、刷新或重启。'
    exit 0
fi
[[ $# == 0 ]] || { echo '用法：./Install.command [--check]' >&2; exit 2; }
if [[ -d "$record" ]]; then
    echo '已有 R5.2 记录，未重复安装。如需检查，请使用 Verify.command。'
    exit 0
fi
echo '将完整安装并备份所有匹配的原版组件，并在当前账户按需刷新系统设置链接和空白图标。'
summary=$(/bin/bash install.sh check)
echo "$summary"
if [[ "$summary" == *"可安装 | dp-kc "* ]]; then
    echo '本次包含 NVRMFB 和辅助内核集合。存在启动黑屏风险，请先准备可启动的备用系统。'
fi
if [[ "$summary" == *"本次适用 0 项。"* ]]; then
    echo '没有匹配的原版组件，未执行安装。'
    exit 0
else
    echo '需要管理员授权以核对备份和安装。输入密码时终端不显示字符。'
    admin install
fi
echo 'Quick Look 需要单独使用 QuickLook.command 生成配置副本。未改动 EFI。'
settings apply
