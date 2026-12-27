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


[[ $# -le 1 ]] || exit 2
if [[ $# == 1 ]]; then
    input=$1
    [[ "$input" == /* ]] || { echo '请传入 macOS 27 独立配置副本的绝对路径。' >&2; exit 2; }
else
    input=$(osascript -e 'POSIX path of (choose file with prompt "请选择独立的 macOS 27 OpenCore 配置副本。原文件不会被修改。")')
fi
[[ -f "$input" && ! -L "$input" && "$input" == *.plist && "$HOME" == /Users/* ]] || exit 2
out=$(mktemp -d "$HOME/Liberator-QuickLook-26B123.XXXXXXXX")
cd "$out"
if ! "$here/bin/ocmerge" "$input" "$here/payload/QuickLook.plist"; then
    echo '配置不适用，无法生成候选。请核对输入和已有 Kernel → Patch 条目。' >&2
    exit 1
fi
plutil -lint "$out/config27-candidate.plist"
echo "配置副本已保存到 $out/config27-candidate.plist"
echo '没有写入 EFI。请用对应版本的 ocvalidate 和独立的 macOS 27 启动配置核对。此文件含本机信息，请勿公开。'
if [[ $# == 0 ]]; then open -R "$out/config27-candidate.plist"; fi
