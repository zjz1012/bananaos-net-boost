#!/bin/sh
# Ports 入口。优先开界面（network-ui：显示状态、测连通、按 A 安装）；
# 没有界面二进制时退回「装一次 + 写日志」，绝不闪退卡住。
#
# Ports 里没有终端（run-port 用 setsid 起 port），所以这里不做任何文本交互。

NET=${NET:-/data/banana-net}
CTL=$NET/bin/netctl
SELF=$(cd "$(dirname "$0")" 2>/dev/null && pwd)

# 找外挂目录：自己在源目录里，或者源目录在旁边 / 上一级
for d in "$SELF" "$SELF/net-boost" "$SELF/../net-boost" "$SELF/../../net-boost"; do
	if [ -f "$d/install.sh" ] && [ -f "$d/lib.sh" ]; then
		SRC=$(cd "$d" && pwd)
		break
	fi
done

# 卡上的 net.conf 是权威：没界面、没 SSH 时用户只能在电脑上改这一份。
# 已装的情况下，开界面前先把它同步到 /data —— 否则界面显示的是卡上的新值，
# 而商店 / PortMaster / OTA 实际读的是 /data 那份旧值，测出来的「可用」是假的。
sync_conf() {
	[ -n "${SRC:-}" ] || return 0
	[ -f "$SRC/net.conf" ] || return 0
	[ -f "$NET/net.conf" ] || return 0
	cmp -s "$SRC/net.conf" "$NET/net.conf" && return 0
	cp -f "$SRC/net.conf" "$NET/net.conf" 2>/dev/null &&
		logger -t net-boost "net.conf synced from SD card" 2>/dev/null
	return 0
}

# 有界面就开界面
for ui in "${SRC:-}/network-ui" "$NET/network-ui"; do
	if [ -x "$ui" ]; then
		sync_conf
		exec "$ui"
	fi
done

# 没有界面：装一次，过程写进卡上的 launch.log（TF 卡插电脑就能看）
if [ -z "${SRC:-}" ]; then
	logger -t net-boost "net-boost dir not found next to $SELF" 2>/dev/null
	echo "找不到 net-boost 目录（网络加速.sh 旁边应该有一个）" >&2
	exit 1
fi

LOG=$SRC/launch.log

# 已装、且 /data 里的脚本和卡上这份一模一样 → 不用重装，只把配置同步过去就返回。
# Ports 里没有屏幕（画面归 SDL 菜单），脚本多跑一秒 = 用户多盯一秒黑屏。
same_code() {
	cmp -s "$SRC/lib.sh" "$NET/lib.sh" 2>/dev/null || return 1
	cmp -s "$SRC/bin/netctl" "$NET/bin/netctl" 2>/dev/null || return 1
	cmp -s "$SRC/bin/run-store.sh" "$NET/bin/run-store.sh" 2>/dev/null || return 1
	cmp -s "$SRC/bin/ota-fetch.sh" "$NET/bin/ota-fetch.sh" 2>/dev/null || return 1
	return 0
}

if [ -x "$CTL" ] && same_code; then
	sync_conf
	echo "$(date '+%F %T') 已是最新，只同步配置，未重装" >>"$LOG" 2>&1
	exit 0
fi

{
	echo "==================== $(date '+%F %T') ===================="
	echo "SELF=$SELF"
	echo "SRC =$SRC"
	echo "NET =$NET"
	echo "没有 network-ui，只做安装"
	echo
	sh "$SRC/install.sh" 2>&1
	rc=$?
	echo "---- install 退出码：$rc ----"
	echo
	if [ -x "$CTL" ]; then
		echo "---- 状态 ----"
		"$CTL" status 2>&1
		echo
	fi
} >>"$LOG" 2>&1

exit 0
