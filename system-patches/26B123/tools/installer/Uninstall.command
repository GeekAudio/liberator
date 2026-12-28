#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd -P "$(dirname "$0")"
here=$PWD
echo 'Liberator Beta 12  ·  26B123  ·  GeekAudio R5.2'
[[ $EUID != 0 ]] || { echo '请在当前桌面账户中双击运行，不要用 sudo 打开 .command。' >&2; exit 2; }
shasum -a 256 --strict -c SHA256SUMS --quiet
echo '安装包 SHA-256 校验通过。'
if [[ $# == 2 && "$1" == --recover ]]; then
    echo '离线抢救仅恢复目标卷备份中的原版 DP 驱动。进入 27.2 后请继续完整卸载。'
    /usr/bin/sudo /usr/bin/env -i HOME=/var/root PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C /bin/bash -c '
        set -euo pipefail
        code=$(cat "$1/install.sh")
        [[ "$(printf "%s\\n" "$code" | shasum -a 256 | cut -d " " -f1)" == "93b7018d822cbb7e61b005d45ef98a8170eb5c50a41ebd987f3085226110f0ad" ]] || exit 1
        exec /bin/bash -c "$code" "$1/install.sh" recover "$2"
    ' rollback "$here" "$2"
    exit 0
fi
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

[[ $# == 0 ]] || exit 2
if [[ ! -d "$record" ]]; then echo '没有本包的安装记录，未更改任何文件。'; exit 0; fi
echo '将回退 R5.2 写入的组件，包括本次安装记录中的 DP 驱动。不会撤销桌面账户的注册刷新、图标重绘或另行部署的 EFI 条目。'
admin uninstall
