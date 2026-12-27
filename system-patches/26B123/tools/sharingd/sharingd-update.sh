#!/bin/bash
# Optional repair of a known stale, separately installed sharingd host.
set -euo pipefail
umask 077
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
pkg=$(cd -P "$1" && pwd); action=$2; user_id=$3
[[ "$user_id" =~ ^[0-9]+$ && "$user_id" != 0 ]] || exit 2
T=/usr/local/libexec/sharingd
B=/Library/NullMoth/GeekAudio-System-26B123-r3-sharingd
OLD=f2798560ecaaa19c3b47384c516b8400c0095abe11d3db18c00e82d65d5b6f4d
LOCAL=3c1e6978a9ea86524ffbb1f664cb8c46bfb10444551944f07abf9aa3491f0cda
NEW=59b1c2353f7bb543bfff6b32d7b2c035b71a43f84ca2c4977ddb1cb5d93446bb
GEN=37934c7dd2c4adc031c5eb3f02e07a85a93fa90ef4fe53c4fd6bdf386fb09315
PL=5aad7a2471d6e6589b13d5350eb03768d5d40a52fbc57ced617e1cf3667b689e
digest(){ shasum -a 256 "$1" | awk '{print $1}'; }
die(){ printf '停止 | %s\n' "$*" >&2; exit 1; }
valid(){ [[ -f "$1" && ! -L "$1" && $(stat -f %l "$1") == 1 ]]; }
[[ $(sw_vers -buildVersion) == 26B123 && $(sysctl -n hw.cputype) == 7 && $(sysctl -n hw.optional.x86_64) == 1 && $(sysctl -n kern.osrelease) == 27.2.0 ]] || die '仅适用 Intel 26B123'
[[ -d /usr/local/libexec && ! -L /usr/local/libexec && $(stat -f '%u:%g:%Lp' /usr/local/libexec) == 0:0:755 ]] || die '目标目录不匹配'
if [[ ! -e "$T" && ! -L "$T" ]];then echo '不适用 | 未发现独立 sharingd 宿主'; exit 0;fi
valid "$T" || die '目标不是普通单链接文件'
if ! launchctl print "gui/$user_id/com.apple.sharingd" 2>/dev/null | grep -E "^[[:space:]]*program = /usr/local/libexec/sharingd[[:space:]]*$" >/dev/null;then echo '保留 | 当前账户未配置该独立宿主'; exit 0;fi
state=$(digest "$T"); mode=$(stat -f %Lp "$T"); uid=$(stat -f %u "$T"); gid=$(stat -f %g "$T")
[[ "$mode" == 755 ]] || die '目标权限不匹配'
case "$state" in
 "$OLD") if [[ $action == check ]];then echo '适用 | 已知崩溃循环旧宿主'; exit 0;fi;;
 "$NEW") if [[ $action != rollback ]];then echo '无需更新 | 已使用本工具的候选'; exit 0;fi;;
 "$LOCAL") echo '保留 | 已验证的本机定制修复，未覆盖'; exit 0;;
 *) echo '保留 | 未知宿主，不修改'; exit 0;;
esac
[[ $EUID == 0 ]] || die '安装或回退需要本机管理员授权'
[[ -d /Library/NullMoth && ! -L /Library/NullMoth && $(stat -f %u /Library/NullMoth) == 0 ]] || die '备份父目录不匹配'
codesign --verify --strict --all-architectures "$T" || die '原文件签名不匹配'
work=$(mktemp -d /private/tmp/geekaudio-sharingd.XXXXXXXX); temp=''
cleanup(){ [[ -z "$temp" ]] || rm -f -- "$temp"; rm -rf -- "$work"; }
trap cleanup EXIT
if [[ $action == install ]];then
  [[ "$state" == "$OLD" ]] || die '不匹配旧文件'
  for f in "$pkg/payload/sharingd-generic" "$pkg/bin/sharingd-fat.pl";do valid "$f" || die '包文件异常'; done
  install -m 600 "$pkg/payload/sharingd-generic" "$work/generic"
  install -m 600 "$pkg/bin/sharingd-fat.pl" "$work/fat.pl"
  [[ $(digest "$work/generic") == "$GEN" && $(digest "$work/fat.pl") == "$PL" ]] || die '包校验失败'
  install -m 600 "$T" "$work/original"
  [[ $(digest "$work/original") == "$OLD" ]] || die '目标发生变化'
  codesign -d --arch x86_64 --entitlements :- "$work/original" >"$work/ent.plist" 2>/dev/null
  plutil -lint -s "$work/ent.plist"
  perl "$work/fat.pl" prepare "$work/original" "$work/generic" "$work/thin"
  chmod 755 "$work/thin"
  codesign -fs - --timestamp=none -i .a2xhost-mac --entitlements "$work/ent.plist" "$work/thin"
  codesign --verify --strict "$work/thin"
  perl "$work/fat.pl" assemble "$work/original" "$work/thin" "$work/candidate"
  perl "$work/fat.pl" verify "$work/original" "$work/candidate"
  codesign --verify --strict --all-architectures "$work/candidate"
  codesign -d --arch x86_64 --entitlements :- "$work/candidate" >"$work/new-ent.plist" 2>/dev/null
  cmp "$work/ent.plist" "$work/new-ent.plist"
  [[ $(digest "$work/candidate") == "$NEW" ]] || die '生成结果不匹配已验证版本'
  if [[ ! -e "$B" && ! -L "$B" ]];then mkdir -m 700 "$B"; fi
  [[ -d "$B" && ! -L "$B" && $(stat -f '%u:%Lp' "$B") == 0:700 ]] || die '备份目录异常'
  if [[ ! -e "$B/original" && ! -L "$B/original" ]];then install -m 600 "$work/original" "$B/original"; printf '%s:%s:%s\n' "$uid" "$gid" "$mode" >"$B/metadata";fi
  valid "$B/original" && valid "$B/metadata" || die '备份不完整'
  [[ $(digest "$B/original") == "$OLD" && $(cat "$B/metadata") == "$uid:$gid:$mode" ]] || die '原备份不匹配'
  source="$work/candidate"; wanted=$NEW
elif [[ $action == rollback ]];then
  [[ "$state" == "$NEW" ]] || die '非本工具安装的版本'
  [[ -d "$B" && ! -L "$B" && $(stat -f '%u:%Lp' "$B") == 0:700 ]] || die '备份目录异常'
  valid "$B/original" && valid "$B/metadata" || die '备份不存在'
  [[ $(digest "$B/original") == "$OLD" && $(cat "$B/metadata") == "$uid:$gid:$mode" ]] || die '备份不匹配'
  source="$B/original"; wanted=$OLD
else die '用法 check/install/rollback';fi
temp=$(mktemp /usr/local/libexec/.geekaudio-sharingd.XXXXXX)
install -o "$uid" -g "$gid" -m "$mode" "$source" "$temp"
[[ $(digest "$temp") == "$wanted" && $(digest "$T") == "$state" && $(stat -f '%u:%g:%Lp' "$T") == "$uid:$gid:$mode" ]] || die '替换前核对失败'
codesign --verify --strict --all-architectures "$temp"
mv -f "$temp" "$T"; temp=''
[[ $(digest "$T") == "$wanted" ]] || die '替换后核对失败'
codesign --verify --strict --all-architectures "$T"
echo '完成 | 文件和签名已核对；不主动结束服务、不重启系统，等待 launchd 自然加载。'
