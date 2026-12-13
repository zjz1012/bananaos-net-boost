#!/bin/sh
# 替系统把最新的 .update.tar 下到香蕉卡上，之后在「设置 > 系统 > 更新」里点安装即可。
#
# 为什么不用系统自己的在线更新：那条路是 banana-ui 直接 spawn /usr/libexec/banana/update，
# 环境变量在开机时就定死了，外挂插不进去。改成"外挂自己下载 + 系统原有离线安装"，
# 一个字节都不碰系统分区，效果一样，还多了断点续传和校验。
#
# 用法：ota-fetch.sh [--dry]

set -u
NET=${NET:-/data/banana-net}
CARD=${CARD:-/data}
BOARD=${BANANA_BOARD:-$(cat /etc/banana/board 2>/dev/null)}
CUR=${BANANA_VERSION:-$(cat /etc/banana/version 2>/dev/null)}
UPD=${BANANA_UPDATES:-$CARD/banana/updates}
DRY=0
[ "${1:-}" = "--dry" ] && DRY=1

. "$NET/lib.sh" 2>/dev/null || {
	echo "缺少 $NET/lib.sh" >&2
	exit 1
}

die() {
	echo "$*" >&2
	log "ota: $*"
	exit 1
}

[ -n "$BOARD" ] || die "读不到机型（/etc/banana/board），无法判断该下哪个包"

FEED=$(conf_get ota_feed "")
[ -n "$FEED" ] || FEED="https://api.github.com/repos/Bananalinux/BananaLinux/releases?per_page=10"

echo "机型 $BOARD，当前版本 ${CUR:-未知}"
echo "更新源 $FEED"

PY=python3
command -v python3 >/dev/null 2>&1 || PY=python

json=$(net_get "$FEED" 30) || die "取不到更新源（$FEED）"
line=$(printf '%s' "$json" | $PY "$NET/bin/pick-release.py" "$BOARD" 2>/dev/null) ||
	die "这个源里没有 $BOARD 的升级包"

ver=$(printf '%s' "$line" | cut -f1)
name=$(printf '%s' "$line" | cut -f2)
url=$(printf '%s' "$line" | cut -f3)
sums=$(printf '%s' "$line" | cut -f4)

echo "最新 $ver（$name）"
if [ -n "$CUR" ] && [ "$ver" = "$CUR" ]; then
	echo "与当前版本相同，不重复下载（要重下先删掉卡上那份）"
fi

[ "$DRY" = 1 ] && {
	echo "[dry] 会下到 $UPD/$name"
	exit 0
}

mkdir -p "$UPD" || die "建不了 $UPD"

dest=$UPD/$name
part=$dest.part

if [ -f "$dest" ]; then
	echo "卡上已有同名包，跳过下载：$dest"
else
	# 空间检查：按 1.6 倍留余量
	need=$(printf '%s' "$json" | $PY -c '
import json,sys
board=sys.argv[1]; pref="banana-%s-" % board
rel=json.load(sys.stdin)
for r in rel:
    for a in r.get("assets") or []:
        n=a.get("name") or ""
        if not (n.startswith(pref) and n.endswith(".update.tar")): continue
        if not n[len(pref):-len(".update.tar")][:1].isdigit(): continue
        print(a.get("size") or 0); sys.exit(0)
print(0)' "$BOARD" 2>/dev/null)
	if [ -n "$need" ] && [ "$need" -gt 0 ]; then
		free=$(df -Pk "$UPD" 2>/dev/null | awk 'NR==2 {print $4*1024}')
		if [ -n "${free:-}" ] && [ "$free" -lt $((need * 16 / 10)) ]; then
			die "空间不够：需要约 $((need / 1048576)) MB，剩 $((free / 1048576)) MB"
		fi
	fi
	resume=""
	[ -s "$part" ] && resume="-C -"
	echo "下载中（$((${need:-0} / 1048576)) MB）…"
	net_download "$url" "$part" 3600 "$resume" || die "下载失败，再试一次会从断开处续传"
	mv -f "$part" "$dest" || die "改名失败"
fi

# 校验：能拿到 SHA256SUMS 就一定要对上
if [ -n "$sums" ]; then
	want_file=$UPD/.sums.$$
	if net_download "$sums" "$want_file" 60; then
		want=$(grep " $name\$" "$want_file" 2>/dev/null | awk '{print $1}' | head -n 1)
		rm -f "$want_file"
		if [ -n "$want" ]; then
			got=$(sha256sum "$dest" 2>/dev/null | awk '{print $1}')
			if [ "$got" != "$want" ]; then
				rm -f "$dest"
				die "校验失败（文件已删除），请重试"
			fi
			echo "校验通过"
		fi
	else
		rm -f "$want_file"
		echo "拿不到校验文件，跳过校验"
	fi
fi

log "ota: 已下好 $name"
echo
echo "完成：$dest"
echo "去「设置 > 系统 > 更新」里点安装（离线包，游戏与存档都在数据分区，不会被覆盖）"
