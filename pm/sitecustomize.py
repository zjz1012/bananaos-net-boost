"""BananaOS「国内网络加速」外挂：让 PortMaster 在国内网络下能用。

不修改 PortMaster 自己的任何文件（它自我更新后依然有效），做法还是 PYTHONPATH 注入 sitecustomize：

1. 每条请求按 net.conf 的顺序试：镜像前缀 → 官方直连 → 代理（或 priority = proxy 时反过来）；
2. 代理用 per-request 的 proxies= 传，**不设环境变量** —— 这个进程里其他 https 调用不会被牵连；
3. 把所有 requests 异常统一成 ConnectionError：原代码只 catch 这一个，ReadTimeout 漏到顶层
   会让 pugwash 直接退出（表现就是启动画面闪一下回主界面）。

只在 pugwash 进程里生效（PYTHONPATH 会传给子进程，别把别人的 python 也改了）。
"""

import os
import socket
import sys

try:
    from urllib.parse import urlparse
except ImportError:  # py2: 不该发生，留着不炸
    from urlparse import urlparse

NET = os.environ.get("NET", "/data/banana-net")
CONF = os.path.join(NET, "net.conf")
LOG = os.path.join(NET, "net.log")
FALLBACK_MIRRORS = ["https://ghfast.top/", "https://gh-proxy.com/"]

CORE_DIRS = ("/roms/ports/PortMaster", "/data/roms/ports/PortMaster")

# 套镜像前缀能通的域名。objects.githubusercontent.com 不在里面：release 的真实下载地址
# 是签名 URL，套前缀必然 403。
MIRROR_HOSTS = (
    "github.com",
    "api.github.com",
    "raw.githubusercontent.com",
    "codeload.github.com",
)


def _log(msg):
    try:
        with open(LOG, "a", encoding="utf-8") as fh:
            fh.write("pm: %s\n" % msg)
    except OSError:
        pass


def _conf(key, default=""):
    """net.conf 的 "键 = 值"，与 settings.conf 同款"""
    try:
        with open(CONF, encoding="utf-8") as fh:
            for line in fh:
                line = line.split("#", 1)[0].strip()
                if "=" not in line:
                    continue
                k, v = line.split("=", 1)
                if k.strip() == key:
                    default = v.strip() or default
    except OSError:
        pass
    return default


def _proxy():
    if _conf("portmaster", "on") != "on":
        return ""
    p = _conf("proxy", "")
    if not p:
        return ""
    try:
        u = urlparse(p)
        port = u.port or (1080 if (u.scheme or "").startswith("socks") else 8080)
        s = socket.create_connection((u.hostname, port), 3)
        s.close()
    except Exception as err:
        _log("代理 %s 连不上（%r），按无代理继续" % (p, err))
        return ""
    return p


def _mirrors():
    out = []
    for m in _conf("mirrors", " ".join(FALLBACK_MIRRORS)).split():
        out.append(m if m.endswith("/") else m + "/")
    return out or list(FALLBACK_MIRRORS)


def _core():
    for p in CORE_DIRS:
        if os.path.isdir(os.path.join(p, "exlibs")):
            return p
    return None


def _wanted():
    exe = os.path.basename(sys.argv[0] or "")
    return exe == "pugwash" or os.environ.get("BANANA_PMFIX") == "1"


def _install():
    if not _wanted():
        return
    core = _core()
    if core is None:
        return
    sys.path.insert(0, os.path.join(core, "exlibs"))
    try:
        import requests
    except Exception as err:
        _log("requests 不可用: %r" % (err,))
        return

    original = requests.Session.request
    if getattr(original, "_banana_net", False):
        return

    mirrors = _mirrors()
    proxy = _proxy()
    via = {"http": proxy, "https": proxy} if proxy else None
    pri = _conf("priority", "mirror")

    def attempts(url):
        """(要请求的地址, 这一跳用不用代理)，按顺序"""
        out = []
        if not isinstance(url, str) or not url.startswith("http"):
            return [(url, None)]
        host = (urlparse(url).hostname or "").lower()
        can_mirror = host in MIRROR_HOSTS
        if via and pri == "proxy":
            out.append((url, via))
        if can_mirror:
            out += [(m + url, None) for m in mirrors]
        out.append((url, None))
        if via and pri != "proxy":
            out.append((url, via))
        return out

    def request(self, method, url, *args, **kwargs):
        last = None
        for target, proxies in attempts(url):
            kw = dict(kwargs)
            if proxies:
                kw["proxies"] = proxies
            try:
                return original(self, method, target, *args, **kw)
            except requests.exceptions.RequestException as err:
                last = err
                _log("失败 %s: %s: %s" % (target, type(err).__name__, err))
        # 原代码只捕获 ConnectionError；别的异常会一路抛到顶层把菜单打死
        raise requests.exceptions.ConnectionError("%s: %s" % (type(last).__name__, last))

    request._banana_net = True
    requests.Session.request = request
    _log("---- 已启用：镜像 %s；代理 %s；顺序 %s" % (", ".join(mirrors), proxy or "无", pri))


_install()
