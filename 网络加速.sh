#!/bin/sh
# Ports 入口：开关界面（network-ui）。放着不动也能用——一切都在 /data/banana-net。
#
# 为什么界面二进制要放 /data、而不是直接从 TF 卡上跑：
#   1) roms 分区常常带 noexec（或者干脆是 FAT/exFAT，压根没有执行位），
#      从卡上 exec 会 EACCES/ENOEXEC —— 表现就是"黑屏、什么都不出来"；
#   2) Ports 的启动脚本是 `setsid sh 脚本` 起的，没有终端，出错也看不见。
# 所以这里的铁律：**界面只从 /data 跑**，卡上那份只当"安装源"。
# 这正是同机已验证能出图的外挂（pinyin-loader）用的结构。

set -u
NET=${NET:-/data/banana-net}
UI=$NET/network-ui

SELF=$(cd "$(dirname "$0")" 2>/dev/null && pwd) || SELF=.
LOG=$NET/netui.log

# /data 不可写时退回卡上的日志（正常情况下不会）
mkdir -p "$NET" 2>/dev/null
[ -w "$NET" ] 2>/dev/null || LOG=$SELF/netui.log

say() {
	printf '%s %s\n' "$(date '+%F %T')" "$*" >>"$LOG" 2>/dev/null ||
		printf '%s\n' "$*" >&2
}

# /data 在掌机里，没 SSH 看不到。所以每轮结束把日志抄一份到 TF 卡上，
# 插电脑就能读——这是"黑屏了到底为什么"唯一能带出来的东西。
dump_log() {
	[ -n "${SRC:-}" ] && [ -f "$LOG" ] && cp -f "$LOG" "$SRC/netui.log" 2>/dev/null
	[ -f "$LOG" ] && cp -f "$LOG" "$SELF/netui.log" 2>/dev/null
	# lib.sh 的日志也抄一份到卡上（独立文件名，别把 netui.log 覆盖掉）。
	# "商店有没有拿到代理、每次下载走了哪条路"只记在这个文件里，
	# 没有 SSH 时它是唯一能查的证据。
	[ -n "${SRC:-}" ] && [ -f "${NET:-/data/banana-net}/net.log" ] &&
		cp -f "${NET:-/data/banana-net}/net.log" "$SRC/net-trace.log" 2>/dev/null
	return 0
}

# 找卡上的 net-boost 源目录（里面有 install.sh + lib.sh）
SRC=""
for d in "$SELF/net-boost" "$SELF" "$SELF/net-boost/net-boost" \
         "$SELF/../net-boost" "$SELF/../../net-boost" \
         /data/roms/ports/net-boost /roms/ports/net-boost /storage/roms/ports/net-boost; do
	[ -d "$d" ] || continue
	if [ -f "$d/install.sh" ] && [ -f "$d/lib.sh" ]; then
		SRC=$(cd "$d" && pwd)
		break
	fi
done

# 卡上的 net.conf 是权威（没有 SSH 时用户只能在电脑上改这一份）：
# 开界面前先同步到 /data，否则界面显示新值、而商店实际读旧值，测出来的"可用"是假的。
sync_conf() {
	[ -n "$SRC" ] || return 0
	[ -f "$SRC/net.conf" ] || return 0
	[ -f "$NET/net.conf" ] || return 0
	cmp -s "$SRC/net.conf" "$NET/net.conf" && return 0
	cp -f "$SRC/net.conf" "$NET/net.conf" 2>/dev/null &&
		say "net.conf 已从卡上同步到 /data"
	return 0
}

# /data 里的脚本和卡上这份一样吗（一样就不用重装，省掉几秒黑屏）
same_code() {
	cmp -s "$SRC/lib.sh" "$NET/lib.sh" 2>/dev/null || return 1
	cmp -s "$SRC/bin/netctl" "$NET/bin/netctl" 2>/dev/null || return 1
	cmp -s "$SRC/bin/run-store.sh" "$NET/bin/run-store.sh" 2>/dev/null || return 1
	cmp -s "$SRC/bin/ota-fetch.sh" "$NET/bin/ota-fetch.sh" 2>/dev/null || return 1
	cmp -s "$SRC/bin/pick-release.py" "$NET/bin/pick-release.py" 2>/dev/null || return 1
	cmp -s "$SRC/bin/merge-systems.py" "$NET/bin/merge-systems.py" 2>/dev/null || return 1
	cmp -s "$SRC/pm/sitecustomize.py" "$NET/pm/sitecustomize.py" 2>/dev/null || return 1
	cmp -s "$SRC/pm/PortMaster.sh" "$NET/pm/PortMaster.sh" 2>/dev/null || return 1
	return 0
}

start_ui() {
	sync_conf
	t0=$(date +%s)
	say "启动界面：$UI"
	"$UI" >>"$LOG" 2>&1
	rc=$?
	say "界面退出，退出码 $rc，跑了 $(( $(date +%s) - t0 )) 秒"
	if [ "$rc" = 0 ] && [ $(( $(date +%s) - t0 )) -le 1 ]; then
		say "（不到 1 秒就退了：要么是崩了，要么是被菜单掐掉 —— 往上看 netui.log 里最后一行）"
	fi
	dump_log
	# 退出码交给 Ports 只会弹一个没人看得懂的错框，统一按 0 返回
	exit 0
}

say "==== 入口被点击（$SELF） 入口脚本 2026-12-14.1"

# ---------- 1) 把界面二进制补到 /data ----------
# 注意这里是"内容不同就换"，不是"不存在才拷"。
# 只判存在的话，用户换了新包、而 lib.sh 之类恰好没变（same_code 为真、不触发安装），
# /data 里就会一直留着旧版界面 —— 表现是"新功能一个都没有、按键还是老行为"。
# 之前"按 A 立刻退出"就是这么来的：跑的其实是第一版二进制。
if [ -n "$SRC" ] && [ -f "$SRC/network-ui" ]; then
	if [ ! -x "$UI" ]; then
		_why="还不在"
	elif ! cmp -s "$SRC/network-ui" "$UI"; then
		_why="卡上是新的"
	else
		_why=""
	fi
	if [ -n "$_why" ]; then
		if cp -f "$SRC/network-ui" "$UI.tmp" 2>/dev/null && chmod +x "$UI.tmp" 2>/dev/null &&
			mv -f "$UI.tmp" "$UI" 2>/dev/null; then
			say "已更新 network-ui（$_why）→ $UI"
		else
			rm -f "$UI.tmp" 2>/dev/null
			say "拷贝 network-ui 失败（$SRC/network-ui → $UI）"
		fi
	fi
fi

# ---------- 2) 缺东西（界面或接管代码）就装一次 ----------
if [ ! -x "$UI" ] || [ ! -x "$NET/bin/netctl" ]; then
	need=1
elif [ -n "$SRC" ] && ! same_code; then
	need=1
else
	need=0
fi

if [ "$need" = 1 ]; then
	if [ -n "$SRC" ] && [ -f "$SRC/install.sh" ]; then
		say "开始安装：$SRC/install.sh"
		sh "$SRC/install.sh" >>"$LOG" 2>&1
		say "install 退出码 $?"
		# install.sh 也会拷，但这里再兜一次，保证装完就有界面
		if [ ! -x "$UI" ] && [ -f "$SRC/network-ui" ]; then
			cp -f "$SRC/network-ui" "$UI" 2>/dev/null && chmod +x "$UI" 2>/dev/null
		fi
	elif [ -f "$NET/install.sh" ]; then
		say "开始安装：$NET/install.sh"
		sh "$NET/install.sh" >>"$LOG" 2>&1
		say "install 退出码 $?"
	else
		say "找不到 install.sh（卡上 net-boost 目录是不是没放对？）"
	fi
fi

# ---------- 3) 开界面 ----------
if [ -x "$UI" ]; then
	start_ui
fi

say "没有可用的 network-ui，也没有装成功。请确认 TF 卡 roms/ports/net-boost/ 里有 network-ui 和 install.sh；"
say "详细过程在上面几行，日志：$LOG（卡上也抄了一份 netui.log）"
dump_log
exit 1
