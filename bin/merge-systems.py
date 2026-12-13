#!/usr/bin/env python3
"""把 /data/banana/systems.conf 里 [rocknixdsstore] 的 run 指向外挂的包装脚本，或把它撤掉。

为什么不用整文件覆盖：那张表是用户也能改的（他可能已经调过 [nds] 的着色器之类），
而且每张卡上的内容都不一样。所以这里只动一个键，其余字节原样保留。

  merge-systems.py <文件> --set "<命令>"
  merge-systems.py <文件> --remove "<命令>"
  merge-systems.py <文件> --show | --get

打印一行结论：added / updated / removed / unchanged / absent。
"""

import os
import re
import sys

SEC = "rocknixdsstore"
SEC_RE = re.compile(r"^\s*\[\s*([^\]]+?)\s*\]\s*$")
KEY_RE = re.compile(r"^(\s*run\s*=\s*)(.*)$")


def parse(lines):
    """返回 [(section_or_None, raw_line)]，section 小写"""
    out = []
    cur = None
    for ln in lines:
        m = SEC_RE.match(ln)
        if m:
            cur = m.group(1).strip().lower()
        out.append((cur, ln))
    return out


def find_run(rows):
    """返回该 section 里 run 那一行的下标与值"""
    idx = None
    val = ""
    sec_start = None
    for i, (sec, ln) in enumerate(rows):
        if sec != SEC:
            continue
        if sec_start is None:
            sec_start = i
        m = KEY_RE.match(ln)
        if m:
            idx, val = i, m.group(2).strip()
    return idx, val, sec_start


def section_end(rows, start):
    if start is None:
        return None
    for i in range(start + 1, len(rows)):
        if rows[i][0] != SEC:
            return i
    return len(rows)


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    path, mode = argv[1], argv[2]
    cmd = argv[3] if len(argv) > 3 else ""

    try:
        with open(path, encoding="utf-8", newline="") as fh:
            raw = fh.readlines()
    except FileNotFoundError:
        raw = []
    rows = parse(raw)
    idx, val, start = find_run(rows)

    if mode == "--show":
        print("%s: %s" % (SEC, val or "（无）"))
        return 0

    if mode == "--get":
        print(val)
        return 0

    if mode == "--set":
        if not cmd:
            print("--set 需要命令", file=sys.stderr)
            return 2
        if idx is not None:
            if val == cmd:
                print("unchanged")
                return 0
            rows[idx] = (SEC, "run = %s\n" % cmd)
            result = "updated"
        elif start is not None:
            end = section_end(rows, start)
            rows.insert(end, (SEC, "run = %s\n" % cmd))
            result = "added"
        else:
            if rows and not rows[-1][1].endswith("\n"):
                rows[-1] = (rows[-1][0], rows[-1][1] + "\n")
            if rows:
                rows.append((None, "\n"))
            rows.append((SEC, "[%s]\n" % SEC))
            rows.append((SEC, "run = %s\n" % cmd))
            result = "added"
    elif mode == "--remove":
        if idx is None or (cmd and val != cmd):
            print("absent")
            return 0
        del rows[idx]
        result = "removed"
        # 这一节只剩标题就一起删掉，别在用户的文件里留空壳
        rows2 = parse([ln for _, ln in rows])
        _i, _v, _s = find_run(rows2)
        if _s is not None:
            has_key = any(
                "=" in ln and not ln.lstrip().startswith("#")
                for sec, ln in rows2
                if sec == SEC
            )
            if not has_key:
                end = section_end(rows2, _s)
                if end is not None:
                    del rows2[_s:end]
                while rows2 and not rows2[-1][1].strip():
                    rows2.pop()
                rows = rows2
    else:
        print(__doc__, file=sys.stderr)
        return 2

    tmp = path + ".nbtmp"
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(tmp, "w", encoding="utf-8", newline="") as fh:
        for _, ln in rows:
            fh.write(ln)
    os.replace(tmp, path)
    print(result)
    return 0


sys.exit(main(sys.argv))
