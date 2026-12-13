#!/bin/sh
# 商店入口的包装（由 /data/banana/systems.conf 里的 [rocknixdsstore] run 指过来）
#
# 只做一件事：把 https_proxy 导出给商店，然后原样交回系统的 run-store。
# 商店的下载走 curl、全部是 https，而它跟菜单通信走 http://localhost:1234/notify（http），
# 所以"只导出 https_proxy"这一条就让两件事互不干扰。
#
# 兜底：外挂被删掉而 systems.conf 里的覆盖还在时，绝不能把商店弄成打不开，
# 所以下面这段会自己去系统那份 systems.conf 里找当前的 run 命令。

ORIG=/usr/libexec/banana/run-store

if [ ! -x "$ORIG" ]; then
	ORIG=$(awk '
		BEGIN { insec = 0 }
		/^[[:space:]]*\[/ {
			id = tolower($0); gsub(/[][[:space:]]/, "", id)
			insec = (id == "rocknixdsstore")
			next
		}
		insec && /^[[:space:]]*run[[:space:]]*=/ {
			sub(/^[[:space:]]*run[[:space:]]*=[[:space:]]*/, "")
			print $1
			exit
		}' /etc/banana/systems.conf 2>/dev/null)
fi

if [ -z "$ORIG" ] || [ ! -x "$ORIG" ]; then
	echo "商店的启动脚本找不到（外挂的覆盖该清掉了）" >&2
	exit 1
fi

NET=${NET:-/data/banana-net}
if [ -r "$NET/lib.sh" ]; then
	. "$NET/lib.sh"
	net_export_env store
	# 记启动时刻与 pid：商店里"下载慢"的时候，靠这两条才能在 net.log 里
	# 确认那一次是真的带上了代理（而不是上一次启动留下的旧行）。
	log "store: 启动 pid $$"
fi

exec "$ORIG" "$@"
