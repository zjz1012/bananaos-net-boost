#!/bin/sh
# 卸载「国内网络加速」外挂，尽量不留痕迹。
#
#   sh uninstall.sh            （或 netctl 菜单里的 9）
#   sh uninstall.sh --keep-config   保留代理设置（重装时还能用）
#
# 顺序很重要：先撤 systems.conf 的覆盖，再删包装脚本。
# 反过来的话，中间那一小段时间里商店会因为 run 指向不存在的文件而打不开。

set -u
NET=${NET:-/data/banana-net}
DATA=${DATA:-/data}
SYSCONF=$DATA/banana/systems.conf
PORTS=$DATA/roms/ports
RUNCMD="/data/banana-net/bin/run-store.sh %ROM%"
KEEP=0
[ "${1:-}" = "--keep-config" ] && KEEP=1

say() { printf '%s\n' "$*"; }

PY=python3
command -v python3 >/dev/null 2>&1 || PY=python

say "1) 撤掉商店启动的覆盖"
if [ -f "$SYSCONF" ] && command -v "$PY" >/dev/null 2>&1; then
	prev=$(cat "$NET/.store-run.prev" 2>/dev/null || true)
	if [ -n "$prev" ] && [ "$prev" != "$RUNCMD" ]; then
		res=$("$PY" "$NET/bin/merge-systems.py" "$SYSCONF" --set "$prev" 2>/dev/null || echo 失败)
		say "   [rocknixdsstore] run → 还原成原来的值（$res）"
	else
		res=$("$PY" "$NET/bin/merge-systems.py" "$SYSCONF" --remove "$RUNCMD" 2>/dev/null || echo absent)
		say "   [rocknixdsstore] run → $res（回落镜像自带的值）"
	fi
else
	say "   找不到 $SYSCONF 或 python3，跳过（要手动删掉其中 [rocknixdsstore] 的 run 那一行）"
fi

say "2) 还原 PortMaster 入口"
if [ -f "$PORTS/PortMaster.sh.before-netboost" ]; then
	mv -f "$PORTS/PortMaster.sh.before-netboost" "$PORTS/PortMaster.sh"
	chmod +x "$PORTS/PortMaster.sh"
	say "   已还原"
else
	say "   没有备份，PortMaster.sh 保持现在的样子（它还会去找 $NET/pm，不影响使用）"
fi

# 只清掉自己装的衔接处，不删用户自己放进 Ports 的入口脚本
if [ -f "$PORTS/网络加速.sh" ]; then
	say "3) Ports 入口保留（再点它就是重新安装；不想留就自己删掉 $PORTS/网络加速.sh）"
else
	say "3) Ports 里没有入口，跳过"
fi

say "4) 清理文件"
if [ "$KEEP" = 1 ]; then
	say "   保留 net.conf（--keep-config）"
fi
find "$NET" -mindepth 1 -maxdepth 1 ! -name net.conf ! -name net.log ! -name netui.log 2>/dev/null |
	while read -r p; do rm -rf "$p"; done
[ "$KEEP" = 1 ] || {
	rm -f "$NET/net.conf"
	rm -f "$NET/.proxy-ok"
}
rmdir "$NET" 2>/dev/null

say
say "卸载完成。备份还在："
say "  $SYSCONF.before-netboost"
say "  $PORTS/PortMaster.sh.before-netboost"
say "确认一切正常后可以自己删掉。"
