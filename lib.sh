#!/bin/sh
# BananaOS「国内网络加速」外挂 · 公共库
#
# 只做三件事：读 net.conf、决定走哪条路（代理 / 镜像 / 直连）、按需把 https_proxy 导出给子进程。
# 被 bin/netctl、bin/run-store.sh、pm/ 的 PortMaster 入口、bin/ota-fetch.sh 共用。
#
# 两条硬约定，改动前先读：
#   1) 只导出 https_proxy，绝不导出 http_proxy。
#      curl 与 requests 都按 URL 的 scheme 选代理，而商店跟菜单通信是 http://localhost:1234/notify。
#      导出 http_proxy 会把它一起塞进代理，商店直接卡死；只导出 https_proxy 天然不碰它。
#   2) 代理必须先探测能连上 github.com:443 才启用，结果缓存 5 分钟。
#      这样 clash 没开的时候各处只是"跳过代理"，而不是每个请求先等一下超时。

: "${NET:=/data/banana-net}"
CONF=$NET/net.conf
LOG=$NET/net.log
PROXY_CACHE=$NET/.proxy-ok
MIRROR_CACHE=$NET/.mirror-ok
GH_DEFAULT_MIRRORS="https://ghfast.top/ https://gh-proxy.com/"

log() {
	[ -d "$NET" ] || return 0
	printf '%s %s\n' "$(date '+%m-%d %H:%M:%S')" "$*" >>"$LOG" 2>/dev/null || return 0
	n=$(wc -l <"$LOG" 2>/dev/null || echo 0)
	if [ "$n" -gt 400 ]; then
		tail -n 300 "$LOG" >"$LOG.tmp" 2>/dev/null && mv -f "$LOG.tmp" "$LOG"
	fi
}

# conf_get 键 默认值 —— net.conf 与 settings.conf 同款 "键 = 值"，# 之后是注释
conf_get() {
	_v=$(tr -d '\r' <"$CONF" 2>/dev/null | sed -n "s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*//p" | tail -n 1)
	_v=$(printf '%s' "$_v" | sed 's/#.*//; s/[[:space:]]*$//')
	if [ -n "$_v" ]; then printf '%s' "$_v"; else printf '%s' "$2"; fi
}

proxy_url() { conf_get proxy ""; }

# 镜像池：上次从哪家下成功过，就先试它（10 分钟内有效）。
# 不这么做的话，一家通不了的时候每个请求都要先等它超时一次 —— 商店一次要发几十个请求。
mirrors() {
	_ms=
	for _x in $(conf_get mirrors "$GH_DEFAULT_MIRRORS"); do
		case $_x in */) ;; *) _x=$_x/ ;; esac
		_ms="$_ms $_x"
	done
	if [ -r "$MIRROR_CACHE" ]; then
		read -r _memo _when <"$MIRROR_CACHE" 2>/dev/null
		if [ -n "${_memo:-}" ] && [ $(( $(date +%s) - ${_when:-0} )) -lt 600 ]; then
			case " $_ms " in
			*" $_memo "*)
				_out="$_memo"
				for _x in $_ms; do
					[ "$_x" = "$_memo" ] || _out="$_out $_x"
				done
				printf '%s' "${_out# }"
				return
				;;
			esac
		fi
	fi
	printf '%s' "${_ms# }"
}

# conf_set 键 值 —— 原地改一行，注释与顺序都保留
conf_set() {
	[ -d "$NET" ] || return 1
	_t=$NET/.conf.$$
	awk -v k="$1" -v v="$2" '
		BEGIN { done = 0 }
		{
			if (!done && $0 ~ "^[ \t]*" k "[ \t]*=") { print k " = " v; done = 1; next }
			print
		}
		END { if (!done) print k " = " v }
	' "$CONF" >"$_t" 2>/dev/null && mv -f "$_t" "$CONF"
	[ -f "$_t" ] && rm -f "$_t"
	return 0
}

# 代理能不能用：探测的是 github.com:443 能不能穿过它，而不是"互联网通不通"
proxy_ok() {
	_p=$(proxy_url)
	[ -n "$_p" ] || return 1
	_now=$(date +%s)
	if [ -r "$PROXY_CACHE" ]; then
		read -r _state _when <"$PROXY_CACHE" 2>/dev/null
		if [ "$_state" = ok ] && [ $((_now - ${_when:-0})) -lt 300 ]; then return 0; fi
	fi
	# ★ 清空 no_proxy 再测：curl 里 no_proxy/NO_PROXY 的优先级高于 -x，
	#   环境里只要有 no_proxy=*（PortMaster、某些启动脚本会设），
	#   -x 会被完全忽略、请求走直连 —— 表现就是"代理明明配了却连不上"。
	# 超时给到 15 秒：真机上节点首连要 7.1 秒（新包实测 200 用了 7.107s），
	# 8 秒的帽子会让"代理明明可用"被偶发判成不可用，于是整轮下载都跳过代理。
	if no_proxy= NO_PROXY= curl -sS -o /dev/null --connect-timeout 5 --max-time 15 \
		-x "$_p" https://github.com/ 2>/dev/null; then
		_state=ok
	else
		_state=fail
	fi
	printf '%s %s\n' "$_state" "$_now" >"$PROXY_CACHE" 2>/dev/null
	[ "$_state" = ok ]
}

proxy_forget() { rm -f "$PROXY_CACHE"; }

host_of() { printf '%s' "${1#*://}" | cut -d/ -f1 | cut -d: -f1; }

# 哪些域名适合套镜像前缀。
# objects.githubusercontent.com 故意不套：release 的真实下载地址是签名 URL，套前缀必然 403。
mirrorable() {
	case $1 in
	github.com | api.github.com | raw.githubusercontent.com | codeload.github.com) return 0 ;;
	*) return 1 ;;
	esac
}

# 路由表，一行一条：proxy / "mirror|<前缀>" / direct（用 | 分隔避免 for 拆词）
routes() {
	_pri=$(conf_get priority mirror)
	_has=0
	proxy_ok && _has=1
	[ "$_has" = 1 ] && [ "$_pri" = proxy ] && echo proxy
	for _m in $(mirrors); do
		echo "mirror|$_m"
	done
	[ "$_has" = 1 ] && [ "$_pri" != proxy ] && echo proxy
	echo direct
}

# 把代理导出给当前进程派生的子进程（只 https）
net_export_env() {
	_on=$(conf_get "$1" on)
	[ "$_on" = on ] || {
		log "$1: 已关闭，不启用代理"
		return 0
	}
	_p=$(proxy_url)
	[ -n "$_p" ] || return 0
	if ! proxy_ok; then
		log "$1: 代理 $_p 连不上，按无代理继续"
		return 0
	fi
	export https_proxy="$_p" HTTPS_PROXY="$_p"
	export no_proxy="localhost,127.0.0.1,::1" NO_PROXY="localhost,127.0.0.1,::1"
	log "$1: 已启用代理 $_p"
}

# net_download URL 输出文件 [超时秒数] [续传参数]
net_download() {
	_url=$1
	_out=$2
	_max=${3:-60}
	_resume=${4:-}
	_host=$(host_of "$_url")
	for _r in $(routes); do
		case $_r in
		proxy)
			# 同上：no_proxy 会压过 -x，下载前先清掉，否则"代理下载"其实是直连
			if no_proxy= NO_PROXY= curl -fsSL --connect-timeout 5 --max-time "$_max" \
				-x "$(proxy_url)" $_resume -o "$_out" "$_url" 2>/dev/null; then
				log "下载成功（代理）: $_url"
				return 0
			fi
			;;
		mirror\|*)
			_m=${_r#mirror|}
			mirrorable "$_host" || continue
			if curl -fsSL --connect-timeout 5 --max-time "$_max" $_resume -o "$_out" "$_m$_url" 2>/dev/null; then
				printf '%s %s\n' "$_m" "$(date +%s)" >"$MIRROR_CACHE" 2>/dev/null
				log "下载成功（镜像 $_m）: $_url"
				return 0
			fi
			;;
		direct)
			if curl -fsSL --connect-timeout 5 --max-time "$_max" $_resume -o "$_out" "$_url" 2>/dev/null; then
				log "下载成功（直连）: $_url"
				return 0
			fi
			;;
		esac
	done
	log "下载失败: $_url"
	return 1
}

# net_get URL [超时] —— 打到标准输出
net_get() {
	_t=$NET/.get.$$
	net_download "$1" "$_t" "${2:-20}" || {
		rm -f "$_t"
		return 1
	}
	cat "$_t"
	rm -f "$_t"
}

# 供 netctl status 用的一行摘要
net_summary() {
	printf '代理  : %s\n' "$(proxy_url || true)"
	if [ -n "$(proxy_url)" ]; then
		if proxy_ok; then printf '状态  : 可用\n'; else printf '状态  : 连不上\n'; fi
	fi
	printf '顺序  : %s\n' "$(conf_get priority mirror)"
	printf '镜像  : %s\n' "$(mirrors)"
	printf '商店  : %s\n' "$(conf_get store on)"
	printf 'PortMaster: %s\n' "$(conf_get portmaster on)"
}
