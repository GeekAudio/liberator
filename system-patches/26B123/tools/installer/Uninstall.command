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


[[ $# == 0 ]] || exit 2
if [[ ! -d "$record" ]]; then echo '没有本包的安装记录，未更改任何文件。'; exit 0; fi
echo '将回退 R4.1 写入的转译文件。不会撤销桌面账户的注册刷新、图标重绘或另行部署的 EFI 条目。'
admin uninstall
