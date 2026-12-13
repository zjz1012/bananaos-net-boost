#!/bin/sh
# 安装「国内网络加速」外挂。零系统分区改动：只写 /data 和 TF 卡上的文件。
#
#   sh install.sh            （在解压出来的目录里跑，或 SSH 里指过来）
#   sh install.sh --dry     只看会改哪些文件，不动手
#
# 它会做四件事：
#   1) 把文件放进 /data/banana-net
#   2) 在 /data/banana/systems.conf 里把商店的 run 指向外挂的包装（只动这一个键，其余原样）
#   3) 备份并替换 /data/roms/ports/PortMaster.sh，让 PortMaster 走同一份配置
#   4) 在 Ports 里放一个「网络加速」入口

set -u
SRC=$(cd "$(dirname "$0")" && pwd)
NET=${NET:-/data/banana-net}
DATA=${DATA:-/data}
SYSCONF=$DATA/banana/systems.conf
PORTS=$DATA/roms/ports
RUNCMD="/data/banana-net/bin/run-store.sh %ROM%"
DRY=0
[ "${1:-}" = "--dry" ] && DRY=1

say() { printf '%s\n' "$*"; }
run() {
	if [ "$DRY" = 1 ]; then say "  [dry] $*"; else "$@"; fi
}

say "源目录 : $SRC"
say "装到   : $NET"
say

if [ ! -f /etc/banana/version ]; then
	say "警告：找不到 /etc/banana/version，这台机器可能不是 BananaOS。"
	say "      继续装也行，但接管商店那一步不会生效。"
	say
fi

PY=python3
command -v python3 >/dev/null 2>&1 || PY=python
command -v "$PY" >/dev/null 2>&1 || {
	say "缺少 python3，无法安全地合并 systems.conf"
	exit 1
}

say "1) 复制文件"
run mkdir -p "$NET/bin" "$NET/pm"

# 原子替换：内容相同就什么都不做；不同就跟到 .tmp 再 mv。
# 两个原因缺一不可：
#   ① 直接 cp -f 会**截断正在运行的文件** —— 入口脚本自己（从 /data 点入口时）、
#      或者正在跑的 network-ui，cp 会 "Text file busy"，截断脚本则会让 sh 读到半截代码直接崩；
#   ② 往 roms/ports 里反复写同一个文件会触发菜单的 inotify 重载，正跑着的 port 可能被掐掉。
put() {
	_s=$1; _d=$2
	if [ -f "$_d" ] && cmp -s "$_s" "$_d"; then return 0; fi
	if [ "$DRY" = 1 ]; then say "  [dry] $_s → $_d"; return 0; fi
	_t="$_d.netboost-tmp"
	if cp -f "$_s" "$_t" 2>/dev/null && mv -f "$_t" "$_d" 2>/dev/null; then return 0; fi
	rm -f "$_t" 2>/dev/null
	say "   ! 拷贝失败：$_s → $_d"
	return 1
}

put "$SRC/lib.sh" "$NET/lib.sh"
for f in netctl run-store.sh ota-fetch.sh pick-release.py merge-systems.py; do
	put "$SRC/bin/$f" "$NET/bin/$f"
done
for f in sitecustomize.py PortMaster.sh; do
	put "$SRC/pm/$f" "$NET/pm/$f"
done
put "$SRC/网络加速.sh" "$NET/网络加速.sh"
put "$SRC/网络加速-卸载.sh" "$NET/网络加速-卸载.sh"
put "$SRC/uninstall.sh" "$NET/uninstall.sh"
put "$SRC/install.sh" "$NET/install.sh"
# 界面二进制装到 /data 再跑：roms 分区可能是 noexec / FAT，
# 从卡上直接 exec 会失败（黑屏），pinyin-loader 也是这么放的。
if [ -f "$SRC/network-ui" ] && [ "$SRC/network-ui" != "$NET/network-ui" ]; then
	put "$SRC/network-ui" "$NET/network-ui"
	say "   network-ui → $NET/network-ui"
elif [ -f "$NET/network-ui" ]; then
	say "   network-ui 已在 $NET"
else
	say "   警告：源目录里没有 network-ui，界面上不了（脚本功能照常）"
fi
# 卡上的 net.conf 是权威：没有 SSH、没有界面，用户只能在电脑上改这一份，
# 所以内容不一样就把 /data 里的换掉（一样就什么都不动）
if [ -f "$NET/net.conf" ] && [ -f "$SRC/net.conf" ]; then
	if ! cmp -s "$SRC/net.conf" "$NET/net.conf"; then
		run cp -f "$SRC/net.conf" "$NET/net.conf"
		say "   卡上的 net.conf 与已装的配置不同，已同步过去"
	else
		say "   net.conf 没变"
	fi
elif [ -f "$NET/net.conf" ]; then
	say "   net.conf 已存在（卡上那份找不到），保留现在的配置"
else
	run cp -f "$SRC/net.conf" "$NET/net.conf"
fi
run chmod +x "$NET/bin/netctl" "$NET/bin/run-store.sh" "$NET/bin/ota-fetch.sh" \
	"$NET/网络加速.sh" "$NET/uninstall.sh" "$NET/install.sh"
if [ -f "$NET/network-ui" ]; then run chmod +x "$NET/network-ui"; fi
run chmod +x "$NET/bin/pick-release.py" "$NET/bin/merge-systems.py"
say

say "2) 接管商店启动"
if [ ! -f "$SYSCONF.before-netboost" ] && [ -f "$SYSCONF" ]; then
	run cp -f "$SYSCONF" "$SYSCONF.before-netboost"
	say "   备份到 $SYSCONF.before-netboost"
fi
if [ "$DRY" = 1 ]; then
	say "  [dry] merge-systems.py $SYSCONF --set \"$RUNCMD\""
else
	# 记下原来的值，卸载时好一字不差地还回去（--remove 只能删掉覆盖、回落到镜像自带的）。
	# 只在第一次记：重复安装时若再记一次，记到的就是我们自己的包装路径，卸载就还错了地方。
	if [ ! -f "$NET/.store-run.prev" ]; then
		"$PY" "$NET/bin/merge-systems.py" "$SYSCONF" --get >"$NET/.store-run.prev" 2>/dev/null || true
	fi
	res=$("$PY" "$NET/bin/merge-systems.py" "$SYSCONF" --set "$RUNCMD") || {
		say "   合并失败，没动你的 systems.conf"
		exit 1
	}
	say "   [rocknixdsstore] run → $res"
fi
say

say "3) PortMaster 入口"
if [ -f "$PORTS/PortMaster.sh" ]; then
	if [ ! -f "$PORTS/PortMaster.sh.before-netboost" ]; then
		run cp -f "$PORTS/PortMaster.sh" "$PORTS/PortMaster.sh.before-netboost"
		say "   备份到 PortMaster.sh.before-netboost"
	fi
	put "$NET/pm/PortMaster.sh" "$PORTS/PortMaster.sh"
	run chmod +x "$PORTS/PortMaster.sh"
	say "   已替换（PYTHONPATH → $NET/pm）"
else
	say "   没装 PortMaster，跳过（以后装了再跑一次 install.sh 即可）"
fi
if [ -d /data/portmaster-fix ]; then
	say "   注意：检测到旧外挂 /data/portmaster-fix，本外挂的功能是它的超集，"
	say "         PYTHONPATH 会优先用新的；那个目录可以留着不管，也可以删掉。"
fi
say

say "4) Ports 入口"
if [ -d "$PORTS" ] || [ "$DRY" = 1 ]; then
	put "$NET/网络加速.sh" "$PORTS/网络加速.sh"
	put "$NET/网络加速-卸载.sh" "$PORTS/网络加速-卸载.sh"
	run chmod +x "$PORTS/网络加速.sh" "$PORTS/网络加速-卸载.sh"
	say "   已放好 roms/ports/网络加速.sh（装）和 网络加速-卸载.sh（卸）"
else
	say "   没有 $PORTS，跳过（TF 卡上手动建一个也行）"
fi
say

if [ "$DRY" = 0 ]; then
	say "装好了。三件事："
	say "  · 重启一次菜单（或用 home 键回主界面再进），商店的接管才会生效"
	say "  · 代理写在这张卡上的 net.conf 里（proxy = http://192.168.1.2:7890），再点一次入口就会同步进去"
	say "  · 结果看同目录的 launch.log，TF 卡插电脑就能打开"
	say
	say "卸载：sh $NET/uninstall.sh，或点 Ports 里的「网络加速-卸载」"
fi
