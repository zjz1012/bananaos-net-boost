# -*- coding: utf-8 -*-
"""把 netui.cpp 的绘制逻辑复刻到本机，出 PPM 看长相。
仅用于开发期预览（CI 用 netui --preview 出 PPM，不依赖 python）。"""
import ctypes, os, sys, struct
import freetype

W, H = 640, 480
_REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
_CANDS = [
    os.path.join(_REPO, "ui", "assets", "rnds", "fonts", "fusion-pixel-12px-proportional-zh_hans.ttf"),
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "netui-font.ttf"),
]
FONT = os.environ.get("NETUI_FONT") or next((p for p in _CANDS if os.path.exists(p)), _CANDS[0])

face = freetype.Face(FONT)

class Canvas:
    def __init__(self, w=W, h=H):
        self.w, self.h = w, h
        self.px = [0xFF1E2233] * (w * h)

    def blend(self, x, y, argb, a):
        if x < 0 or x >= self.w or y < 0 or y >= self.h or a == 0: return
        i = y * self.w + x
        dst = self.px[i]
        if a == 255:
            self.px[i] = 0xFF000000 | (argb & 0xFFFFFF); return
        sr, sg, sb = (argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF
        dr, dg, db = (dst >> 16) & 0xFF, (dst >> 8) & 0xFF, dst & 0xFF
        ia = 255 - a
        self.px[i] = 0xFF000000 | (((sr*a + dr*ia)//255) << 16) | (((sg*a + dg*ia)//255) << 8) | ((sb*a + db*ia)//255)

    def fillRect(self, x, y, w, h, col, alpha=255):
        for j in range(max(0, y), min(self.h, y+h)):
            for i in range(max(0, x), min(self.w, x+w)):
                self.blend(i, j, col, alpha)

    def fillRound(self, x, y, w, h, r, col, alpha=255):
        for j in range(y, y+h):
            for i in range(x, x+w):
                dx = dy = 0
                if i < x+r: dx = (x+r)-i
                elif i >= x+w-r: dx = i-(x+w-r-1)
                if j < y+r: dy = (y+r)-j
                elif j >= y+h-r: dy = j-(y+h-r-1)
                if dx*dx+dy*dy <= r*r: self.blend(i, j, col, alpha)

    def strokeRound(self, x, y, w, h, r, t, col):
        for j in range(y, y+h):
            for i in range(x, x+w):
                dx = dy = 0
                if i < x+r: dx = (x+r)-i
                elif i >= x+w-r: dx = i-(x+w-r-1)
                if j < y+r: dy = (y+r)-j
                elif j >= y+h-r: dy = j-(y+h-r-1)
                if dx*dx+dy*dy > r*r: continue
                ix, iy, iw, ih = x+t, y+t, w-2*t, h-2*t
                ir = max(0, r-t)
                inner = False
                if ix <= i < ix+iw and iy <= j < iy+ih:
                    idx = idy = 0
                    if i < ix+ir: idx = (ix+ir)-i
                    elif i >= ix+iw-ir: idx = i-(ix+iw-ir-1)
                    if j < iy+ir: idy = (iy+ir)-j
                    elif j >= iy+ih-ir: idy = j-(iy+ih-ir-1)
                    if idx*idx+idy*idy <= ir*ir: inner = True
                if not inner: self.blend(i, j, col, 255)

def measure(text, px):
    face.set_pixel_sizes(0, px)
    total = 0
    for ch in text:
        face.load_char(ch, freetype.FT_LOAD_DEFAULT)
        total += face.glyph.advance.x >> 6
    return total

def draw(cv, text, x, y, px, col, center=False):
    face.set_pixel_sizes(0, px)
    if center: x -= measure(text, px)//2
    penX, baseY = x, y + px
    for ch in text:
        try:
            face.load_char(ch, freetype.FT_LOAD_RENDER)
        except Exception:
            continue
        g = face.glyph
        gx = penX + g.bitmap_left
        gy = baseY - g.bitmap_top
        buf = g.bitmap.buffer
        pitch = g.bitmap.pitch
        for row in range(g.bitmap.rows):
            yy = gy + row
            if yy < 0 or yy >= cv.h: continue
            base = row * pitch
            for c in range(g.bitmap.width):
                a = buf[base + c]
                if a: cv.blend(gx + c, yy, col, a)
        penX += g.advance.x >> 6


def drawRight(cv, text, rightX, y, px, col):
    draw(cv, text, rightX - measure(text, px), y, px, col)

def savePPM(cv, path):
    with open(path, "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (cv.w, cv.h))
        buf = bytearray()
        for p in cv.px:
            buf += bytes(((p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF))
        f.write(buf)

def render(state):
    BG, GRID, CARD, PANEL, EDGE = 0x1E2233, 0x252A40, 0x24283B, 0x1A1E2E, 0x3B4261
    DIM, BODY, GRAY, GOLD = 0x787C99, 0xC0CAF5, 0x9AA5CE, 0xF5C542
    GREEN, GREEN2, RED, BLUE, INK = 0x73DACA, 0x9ECE6A, 0xF7768E, 0x7AA2F7, 0x1A1B26
    cv = Canvas()
    cv.fillRect(0, 0, cv.w, cv.h, BG)
    for y in range(0, cv.h, 16): cv.fillRect(0, y, cv.w, 1, GRID)
    for x in range(0, cv.w, 16): cv.fillRect(x, 0, 1, cv.h, GRID)
    cv.fillRound(24, 20, 592, 440, 14, CARD, 240)
    cv.strokeRound(24, 20, 592, 440, 14, 2, 0x565F89)

    cv.fillRound(44, 40, 552, 58, 10, PANEL)
    cv.strokeRound(44, 40, 552, 58, 10, 2, EDGE)
    draw(cv, "国内网络加速", 64, 52, 24, GOLD)
    drawRight(cv, "已接管商店与更新" if state['installed'] else "外挂尚未安装", 576, 60, 14, GRAY)

    cv.fillRound(44, 110, 552, 56, 10, PANEL)
    cv.strokeRound(44, 110, 552, 56, 10, 2, 0x41A6B5 if state['installed'] else EDGE)
    if state['installed']:
        cv.fillRound(60, 122, 128, 28, 14, 0x1F4D3A)
        cv.strokeRound(60, 122, 128, 28, 14, 2, 0x4FD6BE)
        draw(cv, "● 已安装", 124, 127, 17, GREEN, True)
    else:
        cv.fillRound(60, 122, 128, 28, 14, 0x33384D)
        cv.strokeRound(60, 122, 128, 28, 14, 2, 0x565F89)
        draw(cv, "○ 未安装", 124, 127, 17, 0xA9B1D6, True)

    _ok = (not state['proxy']) or state['proxy'].startswith(('http://', 'socks5'))
    if not state['proxy']:
        draw(cv, "代理 未设代理（只走镜像）", 200, 127, 15, DIM)
    elif not _ok:
        draw(cv, "代理 格式不对，要写 http://IP:端口", 200, 127, 14, RED)
    else:
        draw(cv, "代理 " + state['proxy'], 200, 127, 15, BLUE)
    draw(cv, "商店已接管" if state['hooked'] else "商店未接管", 200, 147, 13, GREEN2 if state['hooked'] else DIM)
    drawRight(cv, "系统 " + state['version'], 576, 147, 13, DIM)

    boxY, boxH = 178, 154
    cv.fillRound(44, boxY, 552, boxH, 10, PANEL)
    cv.strokeRound(44, boxY, 552, boxH, 10, 1, 0x414868)
    draw(cv, "连通性", 64, boxY+10, 14, 0xA9B1D6)

    if state['job'] == 2:
        draw(cv, "测试中…（代理最长等 8 秒，镜像各 12 秒）", 64, boxY+40, 15, GOLD)
        draw(cv, "别按键，等结果出来", 64, boxY+68, 14, DIM)
    elif not state['tested']:
        draw(cv, "按 A 测一次连通性" if state['installed'] else "按 A 安装（几秒钟，不改系统分区）",
             64, boxY+40, 15, BODY)
        draw(cv, "结果会出现在这里，不用再插卡看日志", 64, boxY+68, 14, DIM)
    else:
        y = boxY + 34
        for ln in state['lines'][-5:]:
            col = GRAY
            if '可用' in ln or ' 200 ' in ln: col = GREEN2
            elif '连不上' in ln or '失败' in ln: col = RED
            elif ln.startswith('=='): col = BLUE
            draw(cv, ln, 64, y, 13, col)
            y += 19

    pillY = boxY + boxH + 8
    if state['tested'] and state['job'] == 0:
        if state['verdict'] == 1:
            cv.fillRound(44, pillY, 552, 30, 8, 0x1F4D3A)
            cv.strokeRound(44, pillY, 552, 30, 8, 2, 0x4FD6BE)
            draw(cv, "有通路能到 GitHub —— 商店和更新可以用了", 320, pillY+5, 15, GREEN2, True)
        elif state['verdict'] == 2:
            cv.fillRound(44, pillY, 552, 30, 8, 0x4C1D24)
            cv.strokeRound(44, pillY, 552, 30, 8, 2, RED)
            draw(cv, "三条路都不通 —— 检查 clash 的 Allow LAN 和网段", 320, pillY+5, 15, 0xFFA0B0, True)

    if state['job']:
        cv.fillRound(44, 384, 264, 50, 10, 0x33384D)
        draw(cv, "测试中…" if state['job'] == 2 else "安装中…", 176, 398, 20, DIM, True)
    else:
        cv.fillRound(44, 384, 264, 50, 10, GOLD)
        draw(cv, "[A]  测试连通" if state['installed'] else "[A]  安装外挂", 176, 398, 20, INK, True)
    cv.fillRound(332, 384, 264, 50, 10, 0x2F3549)
    cv.strokeRound(332, 384, 264, 50, 10, 2, BLUE)
    draw(cv, "[B]  返回主菜单", 464, 398, 20, 0xE0E6FF, True)
    return cv

BASE = dict(installed=True, hooked=True, proxy="http://192.168.1.2:7890", version="0.7.0",
            job=0, tested=False, lines=[], verdict=0)
MODES = {
    "fresh":   dict(BASE, installed=False, hooked=False, proxy=""),
    "idle":    dict(BASE),
    "running": dict(BASE, job=2),
    "ok":      dict(BASE, tested=True, verdict=1,
                    lines=["== 代理", "http://192.168.1.2:7890 可用",
                           "== 镜像", "https://ghfast.top/ → 200 0.412",
                           "== 直连", "官方 → 200 1.084"]),
    "badip":   dict(BASE, proxy="192.168.1.5:7890"),
    "fail":    dict(BASE, tested=True, verdict=2,
                    lines=["== 代理", "http://192.168.1.2:7890 连不上",
                           "== 镜像", "https://ghfast.top/ → 失败 -",
                           "== 直连", "官方 → 失败 -"]),
}
out = sys.argv[1] if len(sys.argv) > 1 else "/tmp/netui"
modes = sys.argv[2:] or list(MODES)
for m in modes:
    savePPM(render(MODES[m]), f"{out}-{m}.ppm")
    print("wrote", f"{out}-{m}.ppm")
