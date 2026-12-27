#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd -P "$(dirname "$0")"
here=$PWD
echo 'Liberator Beta 12  ·  26B123  ·  GeekAudio R4.1'
[[ $EUID != 0 ]] || { echo '请在当前桌面账户中双击运行，不要用 sudo 打开 .command。' >&2; exit 2; }
shasum -a 256 --strict -c SHA256SUMS --quiet
echo '安装包 SHA-256 校验通过。'
if [[ $(sw_vers -buildVersion) != 26B123 || $(sysctl -n hw.cputype) != 7 ||
      $(sysctl -n hw.optional.x86_64) != 1 || $(sysctl -n kern.osrelease) != 27.2.0 ]]; then
    echo '仅适用于 Intel x86_64 macOS 27.2 (26B123)，已停止。' >&2
    exit 1
fi


record=/Library/NullMoth/GeekAudio-System-26B123-r4.1
admin() {
    /usr/bin/sudo /usr/bin/env -i HOME=/var/root PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C /bin/bash -c '
        set -euo pipefail
        code=$(cat "$1/install.sh")
        [[ "$(printf "%s\n" "$code" | shasum -a 256 | cut -d " " -f1)" == "1a95fe7e0f159432cf300409538f257ba87a5b401d11dfe046e0adae9238d0da" ]] || { echo "安装脚本校验失败" >&2; exit 1; }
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
        echo '若刚更新 Metal 规则，当前会话可能仍用旧渲染方式。请重启后再核验，必要时再运行 Install.command 定向重绘。'
        /bin/bash bin/system-settings.sh --apply || rc=1
        bin/settings_icons --refresh-blank >/dev/null || :
    else
        /bin/bash bin/system-settings.sh || rc=1
    fi
    if bin/settings_icons | awk '/foreground=[0-9-]+$/ {n++; if ($NF ~ /=(0|-[0-9]+)$/) {bad++;print}} END {printf "图标检查 %d 项，异常 %d 项。\n",n,bad; if (n != 136 || bad) exit 1}'; then :
    else rc=1; fi
    if (( rc )); then echo '系统设置仍有异常或无法读取。请参阅使用说明，转译文件的核验结果单独列出。' >&2; fi
    return "$rc"
}


[[ $# == 0 ]] || exit 2
rc=0
if [[ -d "$record" ]]; then
    echo '需要管理员授权以读取本次安装的私有备份记录。'
    admin verify || rc=1
else
    echo '未找到本包安装记录，仅做预检。'
    /bin/bash install.sh check || exit 1
    rc=1
fi
settings verify || rc=1
exit "$rc"
