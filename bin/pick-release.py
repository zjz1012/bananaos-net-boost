#!/usr/bin/env python3
"""从 GitHub releases 的 JSON 里挑出本机型最新的 .update.tar。

用法：pick-release.py <机型> < feed.json
输出（制表符分隔）：版本 \t 文件名 \t 下载地址 \t 校验文件地址
挑不到就退出 2（调用方据此判断"这个源里没有本机型的包"）。
"""

import json
import sys


def main():
    board = sys.argv[1] if len(sys.argv) > 1 else ""
    if not board:
        print("missing board", file=sys.stderr)
        return 2
    try:
        rel = json.load(sys.stdin)
    except ValueError as err:
        print("bad json: %s" % err, file=sys.stderr)
        return 2
    if not isinstance(rel, list):
        print("not a release list", file=sys.stderr)
        return 2

    pref = "banana-%s-" % board

    def owns(name):
        """banana-<机型>-<版本>.update.tar
        版本必须以数字开头：否则机型 rgds 会把 banana-rgds-plus-...（Plus 机的包）认成自己的，
        而刷错机型的包是能变砖的事。"""
        if not (name.startswith(pref) and name.endswith(".update.tar")):
            return None
        ver = name[len(pref) : -len(".update.tar")]
        return ver if ver[:1].isdigit() else None

    best = None
    for r in rel:
        if not isinstance(r, dict) or r.get("draft") or r.get("prerelease"):
            continue
        pkg = sums = None
        for a in r.get("assets") or []:
            name = a.get("name") or ""
            url = a.get("browser_download_url") or ""
            if owns(name):
                pkg = (name, url)
            elif name == "SHA256SUMS-%s.txt" % board:
                sums = url
        if not pkg:
            continue
        ver = owns(pkg[0])
        when = r.get("published_at") or ""
        cand = (when, ver, pkg[0], pkg[1], sums or "")
        if best is None or cand[0] > best[0] or (cand[0] == best[0] and cand[1] > best[1]):
            best = cand

    if not best:
        return 2
    print("\t".join([best[1], best[2], best[3], best[4]]))
    return 0


sys.exit(main())
