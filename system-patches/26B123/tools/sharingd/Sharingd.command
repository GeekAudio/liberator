#!/bin/bash
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
cd -P "$(dirname "$0")"
[[ $EUID != 0 ]] || { echo '请从桌面账户运行。'; exit 2; }
case "${1:---check}" in --check) action=check;; --install) action=install;; --rollback) action=rollback;; *) echo '用法: ./Sharingd.command --check|--install|--rollback'; exit 2;;esac
[[ $# -le 1 ]]
shasum -a 256 --strict -c SHA256SUMS --quiet
if [[ $action == check ]];then exec /bin/bash bin/sharingd-update.sh "$PWD" check "$EUID"; fi
exec /usr/bin/sudo /usr/bin/env -i HOME=/var/root PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C /bin/bash -c '
  set -euo pipefail
  code=$(cat "$1/bin/sharingd-update.sh")
  [[ $(printf "%s\n" "$code" | shasum -a 256 | cut -d " " -f1) == "fe659025e6c85eeac8d2dbf777ae33077102146679ca155f1b0c60e6ee858864" ]] || { echo "引擎校验失败"; exit 1; }
  exec /bin/bash -c "$code" updater "$1" "$2" "$3"
' updater "$PWD" "$action" "$EUID"
