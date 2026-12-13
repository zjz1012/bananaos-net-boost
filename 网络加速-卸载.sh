#!/bin/sh
# Ports 入口：点一次 = 卸载一次（还原商店启动、还原 PortMaster 入口、清掉 /data/banana-net）。
# 和「网络加速.sh」一样不交互，过程写进旁边 net-boost/launch.log（找不到就写 /tmp/uninstall.log）。
# 想再装回来，点一次「网络加速.sh」。

NET=${NET:-/data/banana-net}
SELF=$(cd "$(dirname "$0")" 2>/dev/null && pwd)

LOG=/tmp/net-boost-uninstall.log
for d in "$SELF/net-boost" "$SELF/../net-boost" "$SELF/../../net-boost"; do
	if [ -d "$d" ] && [ -w "$d" ]; then
		LOG=$d/launch.log
		break
	fi
done

{
	echo "==================== $(date '+%F %T') 卸载 ===================="
	if [ -f "$NET/uninstall.sh" ]; then
		sh "$NET/uninstall.sh" 2>&1
	else
		echo "找不到 $NET/uninstall.sh —— 可能本来就没装"
		for d in "$SELF/net-boost" "$SELF/../net-boost"; do
			if [ -f "$d/uninstall.sh" ]; then
				sh "$d/uninstall.sh" 2>&1
				break
			fi
		done
	fi
	echo "---- 退出码：$? ----"
	echo
} >>"$LOG" 2>&1

exit 0
