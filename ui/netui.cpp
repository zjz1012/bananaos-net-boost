// netui.cpp — BananaOS-style DRM/KMS UI for the net-boost add-on
// 画布 / 字体 / DRM 那一层照 extras/pinyin-loader/pinyin-ui.cpp（同仓库，作者 Zhimiao）的写法，
// 保证外挂的观感一致：同样的像素字体、同样的卡片和网络格背景。
//
//   --preview <out.ppm> <mode>   离线渲染一帧，不碰 DRM（CI 里出预览图用）
//   （无参数）                    接管面板，跑界面
//
// 界面只做三件事：看状态、测连通、装一次。因为 Ports 里没有终端，
// 这是唯一能把结果直接显示在掌机上的方式。

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
#include <cerrno>
#include <string>
#include <vector>
#include <fstream>
#include <algorithm>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

#include <ft2build.h>
#include FT_FREETYPE_H

// 界面版本。改这个数 = 改二进制，入口脚本靠"卡上和 /data 里不是同一个文件"来更新它，
// 界面上也会显示 —— 于是"跑的到底是不是新编译的那份"再也不用猜。
static const char *NETUI_VER = "netui 2026-12-14.1";

#ifndef PREVIEW_ONLY
#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <linux/input.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif

static constexpr int W = 640;
static constexpr int H = 480;

// ---------------------------------------------------------------- 画布

struct Canvas {
    int w = W, h = H;
    std::vector<uint32_t> px;
    Canvas(int w_ = W, int h_ = H) : w(w_), h(h_), px(w_ * h_, 0xFF1E2233) {}

    inline void blendPixel(int x, int y, uint32_t argb, uint8_t alpha) {
        if (x < 0 || x >= w || y < 0 || y >= h || alpha == 0) return;
        uint32_t &dst = px[y * w + x];
        if (alpha == 255) { dst = 0xFF000000 | (argb & 0xFFFFFF); return; }
        uint32_t sr = (argb >> 16) & 0xFF, sg = (argb >> 8) & 0xFF, sb = argb & 0xFF;
        uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
        uint32_t ia = 255 - alpha;
        dst = 0xFF000000 | (((sr * alpha + dr * ia) / 255) << 16) |
              (((sg * alpha + dg * ia) / 255) << 8) | ((sb * alpha + db * ia) / 255);
    }

    void fillRect(int x, int y, int rw, int rh, uint32_t col, uint8_t alpha = 255) {
        for (int j = std::max(0, y); j < std::min(h, y + rh); ++j)
            for (int i = std::max(0, x); i < std::min(w, x + rw); ++i)
                blendPixel(i, j, col, alpha);
    }

    void fillRoundRect(int x, int y, int rw, int rh, int r, uint32_t col, uint8_t alpha = 255) {
        for (int j = y; j < y + rh; ++j)
            for (int i = x; i < x + rw; ++i) {
                int dx = 0, dy = 0;
                if (i < x + r) dx = (x + r) - i; else if (i >= x + rw - r) dx = i - (x + rw - r - 1);
                if (j < y + r) dy = (y + r) - j; else if (j >= y + rh - r) dy = j - (y + rh - r - 1);
                if (dx * dx + dy * dy <= r * r) blendPixel(i, j, col, alpha);
            }
    }

    void strokeRoundRect(int x, int y, int rw, int rh, int r, int t, uint32_t col) {
        for (int j = y; j < y + rh; ++j)
            for (int i = x; i < x + rw; ++i) {
                int dx = 0, dy = 0;
                if (i < x + r) dx = (x + r) - i; else if (i >= x + rw - r) dx = i - (x + rw - r - 1);
                if (j < y + r) dy = (y + r) - j; else if (j >= y + rh - r) dy = j - (y + rh - r - 1);
                if (dx * dx + dy * dy > r * r) continue;
                int ix = x + t, iy = y + t, iw = rw - 2 * t, ih = rh - 2 * t, ir = std::max(0, r - t);
                bool inner = false;
                if (i >= ix && i < ix + iw && j >= iy && j < iy + ih) {
                    int idx = 0, idy = 0;
                    if (i < ix + ir) idx = (ix + ir) - i; else if (i >= ix + iw - ir) idx = i - (ix + iw - ir - 1);
                    if (j < iy + ir) idy = (iy + ir) - j; else if (j >= iy + ih - ir) idy = j - (iy + ih - ir - 1);
                    if (idx * idx + idy * idy <= ir * ir) inner = true;
                }
                if (!inner) blendPixel(i, j, col, 255);
            }
    }
};

static std::vector<uint32_t> utf8Decode(const std::string &s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < s.size()) {
        uint8_t c = (uint8_t)s[i];
        uint32_t cp = 0;
        if (c < 0x80) { cp = c; i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | (s[i+1] & 0x3F); i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | ((s[i+1] & 0x3F) << 6) | (s[i+2] & 0x3F); i += 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) { cp = ((c & 0x07) << 18) | ((s[i+1] & 0x3F) << 12) | ((s[i+2] & 0x3F) << 6) | (s[i+3] & 0x3F); i += 4; }
        else { i += 1; continue; }
        out.push_back(cp);
    }
    return out;
}

struct Font {
    FT_Library lib = nullptr;
    FT_Face face = nullptr;
    bool load(const std::string &path) {
        return FT_Init_FreeType(&lib) == 0 && FT_New_Face(lib, path.c_str(), 0, &face) == 0;
    }
    int measure(const std::string &text, int px) {
        if (!face) return 0;
        FT_Set_Pixel_Sizes(face, 0, px);
        int w = 0;
        for (uint32_t cp : utf8Decode(text))
            if (FT_Load_Char(face, cp, FT_LOAD_DEFAULT) == 0) w += face->glyph->advance.x >> 6;
        return w;
    }
    void drawRight(Canvas &cv, const std::string &text, int rightX, int y, int px, uint32_t col) {
        draw(cv, text, rightX - measure(text, px), y, px, col);
    }
    void draw(Canvas &cv, const std::string &text, int x, int y, int px, uint32_t col, bool center = false) {
        if (!face) return;
        FT_Set_Pixel_Sizes(face, 0, px);
        if (center) x -= measure(text, px) / 2;
        int penX = x, baseY = y + px;
        for (uint32_t cp : utf8Decode(text)) {
            if (FT_Load_Char(face, cp, FT_LOAD_RENDER) != 0) continue;
            FT_GlyphSlot g = face->glyph;
            int gx = penX + g->bitmap_left, gy = baseY - g->bitmap_top;
            for (unsigned row = 0; row < g->bitmap.rows; ++row)
                for (unsigned col_i = 0; col_i < g->bitmap.width; ++col_i)
                    cv.blendPixel(gx + col_i, gy + row, col, g->bitmap.buffer[row * g->bitmap.pitch + col_i]);
            penX += g->advance.x >> 6;
        }
    }
};

// ---------------------------------------------------------------- 状态

// 取 <文件> 里 "<键> = <值>" 的值（第一个命中），没有就空
static std::string iniGet(const std::string &path, const std::string &key) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        size_t h = line.find_first_not_of(" \t");
        if (h == std::string::npos || line[h] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos || eq < h) continue;
        std::string k = line.substr(h, eq - h);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        if (k != key) continue;
        size_t v = line.find_first_not_of(" \t", eq + 1);
        if (v == std::string::npos) return "";
        std::string val = line.substr(v);
        while (!val.empty() && (val.back() == '\r' || val.back() == ' ' || val.back() == '\t')) val.pop_back();
        return val;
    }
    return "";
}

static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t h = s.find_first_not_of(" \t");
    if (h > 0 && h != std::string::npos) s = s.substr(h);
    return s;
}

static bool fileExists(const std::string &p) {
    struct stat sb;
    return stat(p.c_str(), &sb) == 0;
}

// 外挂装在哪：跟本程序同一个目录（install.sh 就在旁边），或 /data/banana-net
static std::string selfDir() {
#ifndef PREVIEW_ONLY
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = 0;
        std::string p(buf);
        size_t s = p.rfind('/');
        if (s != std::string::npos) return p.substr(0, s);
    }
#endif
    return "/data/banana-net";
}

struct State {
    bool installed = false;
    bool storeHooked = false;
    std::string proxy;
    std::string version;
    std::string dir;

    int job = 0;              // 0 空闲 1 安装中 2 测试中
    bool tested = false;      // 这一轮跑过测试
    std::vector<std::string> lines;
    int verdict = 0;          // 0 没测 1 通 2 不通
};

static State queryState() {
    State st;
    st.dir = selfDir();
    st.installed = fileExists(st.dir + "/bin/netctl") || fileExists("/data/banana-net/bin/netctl");
    if (!st.installed) st.dir = selfDir();
    else if (!fileExists(st.dir + "/bin/netctl")) st.dir = "/data/banana-net";

    st.proxy = iniGet(st.dir + "/net.conf", "proxy");

    std::ifstream vf("/etc/banana/version");
    if (vf) { std::getline(vf, st.version); st.version = trim(st.version); }
    if (st.version.empty()) st.version = "未知";

    // 商店是否已被接管：systems.conf 里 [rocknixdsstore] 的 run 指向我们的包装
    std::ifstream sf("/data/banana/systems.conf");
    std::string line;
    bool inSec = false;
    while (std::getline(sf, line)) {
        std::string t = trim(line);
        if (!t.empty() && t[0] == '[') {
            std::string id;
            for (char c : t) if (c != '[' && c != ']' && c != ' ' && c != '\t') id += (char)tolower(c);
            inSec = (id == "rocknixdsstore");
            continue;
        }
        if (inSec && t.rfind("run", 0) == 0 && t.find('=') != std::string::npos) {
            if (t.find("banana-net") != std::string::npos) st.storeHooked = true;
            break;
        }
    }
    return st;
}

// ---------------------------------------------------------------- 绘制

static void renderUI(Canvas &cv, Font &font, const State &st) {
    // 版本显示在右下角：升级后一眼能确认跑的是不是新二进制（旧版会显示旧号）
    const uint32_t BG = 0x1E2233, GRID = 0x252A40, CARD = 0x24283B, PANEL = 0x1A1E2E,
                   EDGE = 0x3B4261, DIM = 0x787C99, BODY = 0xC0CAF5, GRAY = 0x9AA5CE,
                   GOLD = 0xF5C542, GREEN = 0x73DACA, GREEN2 = 0x9ECE6A,
                   RED = 0xF7768E, PINK = 0xFFA0B0, BLUE = 0x7AA2F7, INK = 0x1A1B26;

    cv.fillRect(0, 0, cv.w, cv.h, BG);
    for (int y = 0; y < cv.h; y += 16) cv.fillRect(0, y, cv.w, 1, GRID);
    for (int x = 0; x < cv.w; x += 16) cv.fillRect(x, 0, 1, cv.h, GRID);

    cv.fillRoundRect(24, 20, 592, 440, 14, CARD, 240);
    cv.strokeRoundRect(24, 20, 592, 440, 14, 2, 0x565F89);

    // 标题
    cv.fillRoundRect(44, 40, 552, 58, 10, PANEL);
    cv.strokeRoundRect(44, 40, 552, 58, 10, 2, EDGE);
    font.draw(cv, "国内网络加速", 64, 52, 24, GOLD);
    font.drawRight(cv, st.installed ? "已接管商店与更新" : "外挂尚未安装", 576, 60, 14, GRAY);

    // 状态
    cv.fillRoundRect(44, 110, 552, 56, 10, PANEL);
    cv.strokeRoundRect(44, 110, 552, 56, 10, 2, st.installed ? 0x41A6B5 : EDGE);
    if (st.installed) {
        cv.fillRoundRect(60, 122, 128, 28, 14, 0x1F4D3A);
        cv.strokeRoundRect(60, 122, 128, 28, 14, 2, 0x4FD6BE);
        font.draw(cv, "● 已安装", 124, 127, 17, GREEN, true);
    } else {
        cv.fillRoundRect(60, 122, 128, 28, 14, 0x33384D);
        cv.strokeRoundRect(60, 122, 128, 28, 14, 2, 0x565F89);
        font.draw(cv, "○ 未安装", 124, 127, 17, 0xA9B1D6, true);
    }
    // 代理行：写错格式（漏 http://、少了端口）时当场标红，别让人等测完才反应过来。
    // 位置只有 376px 宽，所以格式错时不回显原值（太长会压到边框），只给能照抄的写法。
    {
        const char *bad = "格式不对，要写 http://IP:端口";
        bool looksOk = st.proxy.empty() ||
                       st.proxy.rfind("http://", 0) == 0 || st.proxy.rfind("socks5", 0) == 0;
        if (st.proxy.empty())
            font.draw(cv, "代理 未设代理（只走镜像）", 200, 127, 15, DIM);
        else if (!looksOk)
            font.draw(cv, std::string("代理 ") + bad, 200, 127, 14, RED);
        else
            font.draw(cv, "代理 " + st.proxy, 200, 127, 15, BLUE);
    }
    font.draw(cv, st.storeHooked ? "商店已接管" : "商店未接管", 200, 147, 13,
              st.storeHooked ? GREEN2 : DIM);
    font.drawRight(cv, "系统 " + st.version, 576, 147, 13, DIM);

    // 结果框
    const int boxY = 170, boxH = 178;
    cv.fillRoundRect(44, boxY, 552, boxH, 10, PANEL);
    cv.strokeRoundRect(44, boxY, 552, boxH, 10, 1, 0x414868);
    font.draw(cv, "连通性", 64, boxY + 10, 14, 0xA9B1D6);
    if (st.job == 2)
        font.drawRight(cv, "测试中…", 576, boxY + 10, 13, GOLD);
    else if (st.job == 1)
        font.drawRight(cv, "安装中…", 576, boxY + 10, 13, GOLD);

    if (st.job == 2 && st.lines.empty()) {
        font.draw(cv, "测试中…（代理最多 15 秒，镜像各 8 秒）", 64, boxY + 40, 15, GOLD);
        font.draw(cv, "别按键，等结果出来", 64, boxY + 68, 14, DIM);
    } else if (st.job == 1 && st.lines.empty()) {
        font.draw(cv, "正在安装…", 64, boxY + 40, 15, GOLD);
        font.draw(cv, "不改系统分区，只写 /data", 64, boxY + 68, 14, DIM);
    } else if (!st.tested && st.job == 0) {
        font.draw(cv, st.installed ? "短按任意键，测一次连通性" : "短按任意键安装（几秒钟，不改系统分区）",
                  64, boxY + 40, 15, BODY);
        font.draw(cv, "结果会出现在这里，不用再插卡看日志", 64, boxY + 68, 14, DIM);
        font.draw(cv, "短按任意键 = 确认 · 长按 0.8 秒 = 返回", 64, boxY + 100, 13, DIM);
    } else {
        int y = boxY + 24;
        size_t start = st.lines.size() > 10 ? st.lines.size() - 10 : 0;
        for (size_t i = start; i < st.lines.size(); ++i, y += 14) {
            const std::string &ln = st.lines[i];
            uint32_t col = GRAY;
            if (ln.find("可用") != std::string::npos || ln.find("→ 200 ") != std::string::npos)
                col = GREEN2;
            else if (ln.find("连不上") != std::string::npos || ln.find("失败") != std::string::npos)
                col = RED;
            else if (ln.rfind("==", 0) == 0)
                col = BLUE;
            font.draw(cv, ln, 64, y, 11, col);
        }
    }

    // 结论
    const int pillY = boxY + boxH + 4;
    if (st.tested && st.job == 0) {
        if (st.verdict == 1) {
            cv.fillRoundRect(44, pillY, 552, 28, 8, 0x1F4D3A);
            cv.strokeRoundRect(44, pillY, 552, 28, 8, 2, 0x4FD6BE);
            font.draw(cv, "有通路能到 GitHub —— 商店和更新可以用了", 320, pillY + 4, 15, GREEN2, true);
        } else if (st.verdict == 2) {
            cv.fillRoundRect(44, pillY, 552, 28, 8, 0x4C1D24);
            cv.strokeRoundRect(44, pillY, 552, 28, 8, 2, RED);
            font.draw(cv, "三条路都不通 —— 看上面哪一段先断的", 320, pillY + 4, 15, PINK, true);
        }
    }

    // 按钮
    if (st.job != 0) {
        cv.fillRoundRect(44, 384, 264, 50, 10, 0x33384D);
        font.draw(cv, st.job == 2 ? "测试中…" : "安装中…", 176, 398, 20, DIM, true);
    } else if (!st.installed) {
        cv.fillRoundRect(44, 384, 264, 50, 10, GOLD);
        font.draw(cv, "[短按] 安装外挂", 176, 398, 19, INK, true);
    } else {
        cv.fillRoundRect(44, 384, 264, 50, 10, GOLD);
        font.draw(cv, "[短按] 测试连通", 176, 398, 19, INK, true);
    }
    cv.fillRoundRect(332, 384, 264, 50, 10, 0x2F3549);
    cv.strokeRoundRect(332, 384, 264, 50, 10, 2, BLUE);
    font.draw(cv, "长按 0.8 秒 返回主菜单", 464, 396, 15, 0xE0E6FF, true);
    font.drawRight(cv, NETUI_VER, 576, 442, 11, DIM);
}

static void savePPM(const Canvas &cv, const std::string &path) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", cv.w, cv.h);
    for (uint32_t p : cv.px) {
        uint8_t rgb[3] = { uint8_t((p >> 16) & 0xFF), uint8_t((p >> 8) & 0xFF), uint8_t(p & 0xFF) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static std::string findFont() {
    const char *paths[] = {
        "/usr/share/banana/rnds/fonts/fusion-pixel-12px-proportional-zh_hans.ttf",
        "ui/assets/rnds/fonts/fusion-pixel-12px-proportional-zh_hans.ttf",
        "/data/banana-net/netui-font.ttf",
        "netui-font.ttf",
    };
    struct stat sb;
    for (auto p : paths) if (stat(p, &sb) == 0) return p;

    // 系统换了字体文件名时兜个底：那个目录里任何一款 ttf 都比"直接退出黑屏"好
    const char *dirs[] = { "/usr/share/banana/rnds/fonts", "/usr/share/fonts", "/usr/share/fonts/truetype" };
    for (auto d : dirs) {
        DIR *dp = opendir(d);
        if (!dp) continue;
        while (auto *e = readdir(dp)) {
            size_t n = strlen(e->d_name);
            if (n > 4 && strcasecmp(e->d_name + n - 4, ".ttf") == 0) {
                std::string p = std::string(d) + "/" + e->d_name;
                closedir(dp);
                return p;
            }
        }
        closedir(dp);
    }
    return paths[0];
}

// ---------------------------------------------------------------- 子进程

#ifndef PREVIEW_ONLY
struct Job {
    int fd = -1;
    pid_t pid = -1;
    std::string cmd;
};

static bool jobStart(Job &j, const std::string &cmd) {
    int p[2];
    if (pipe(p) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); return false; }
    if (pid == 0) {
        close(p[0]);
        dup2(p[1], STDOUT_FILENO);
        dup2(p[1], STDERR_FILENO);
        close(p[1]);
        setenv("LANG", "C.UTF-8", 1);
        execl("/bin/sh", "sh", "-c", cmd.c_str(), (char *)nullptr);
        _exit(127);
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    j.fd = p[0];
    j.pid = pid;
    j.cmd = cmd;
    return true;
}

// 返回 true 表示这个任务结束了
// code 回来的是退出码；被信号杀掉时按 128+sig 记（和 shell 的习惯一致），
// 这样"测试为什么没跑完"能分出"脚本自己退的"和"被杀掉的"。
static bool jobPump(Job &j, std::string &out, int &code) {
    if (j.fd < 0) return true;
    char buf[512];
    bool eof = false;
    for (;;) {
        ssize_t n = read(j.fd, buf, sizeof(buf));
        if (n > 0) { out.append(buf, (size_t)n); continue; }
        if (n == 0) eof = true;
        break;
    }
    if (!eof) return false;
    close(j.fd);
    j.fd = -1;
    int status = 0;
    waitpid(j.pid, &status, 0);
    if (WIFEXITED(status)) code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) code = 128 + WTERMSIG(status);
    else code = -1;
    j.pid = -1;
    return true;
}

static std::vector<std::string> splitLines(const std::string &s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\n') {
            std::string t = trim(cur);
            if (!t.empty()) out.push_back(t);
            cur.clear();
        } else cur += c;
    }
    std::string t = trim(cur);
    if (!t.empty()) out.push_back(t);
    return out;
}

// 判定：任何一行 200 / 可用 → 通；否则不通
static int judge(const std::vector<std::string> &lines) {
    bool any = false, ok = false;
    for (auto &l : lines) {
        if (l.find("== ") == 0) continue;
        any = true;
        if (l.find("可用") != std::string::npos) return 1;
        if (l.find("→ 200 ") != std::string::npos) ok = true;
    }
    return ok ? 1 : (any ? 2 : 2);
}
#endif

// ---------------------------------------------------------------- DRM

#ifndef PREVIEW_ONLY
// 出错信息一律走 stderr：启动脚本会把 stderr 追加进 /data/banana-net/netui.log。
// 掌机上没有终端，这是唯一能把"为什么黑屏"带出来的通道。
static void uiLog(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

struct Screen {
    drmModeConnector *conn = nullptr;
    uint32_t crtcId = 0;
    drmModeModeInfo mode{};
    drmModeCrtc *saved = nullptr;
    uint32_t fbId = 0;
    drm_mode_create_dumb creq{};
    uint8_t *map = nullptr;
    bool errLogged = false;
};

// 按键码转名字，只为日志好读（不知道的码也照打，方便对上真机的实际映射）
static const char *keyName(int code) {
    switch (code) {
    case 304: return "BTN_SOUTH/BTN_A/0x130";   // 通常 = A
    case 305: return "BTN_EAST/BTN_B/0x131";    // 通常 = B
    case 307: return "BTN_NORTH/X";
    case 308: return "BTN_WEST/Y";
    case KEY_ENTER: return "KEY_ENTER";
    case KEY_ESC: return "KEY_ESC";
    default: return "其它";
    }
}

// 哪些键当"操作键"。不认具体是 A 还是 B —— 真机上物理 A 发的可能是 BTN_EAST
// （Nintendo 布局），按"A 就是 304"硬绑就会一按 A 直接退出。所以这里只排除
// 音量/电源/方向键这类"不该触发操作"的键，其余一律当操作键。
static bool isActionKey(int code) {
    switch (code) {
    case KEY_VOLUMEUP: case KEY_VOLUMEDOWN: case KEY_MUTE:
    case KEY_POWER: case KEY_SLEEP:
    case KEY_UP: case KEY_DOWN: case KEY_LEFT: case KEY_RIGHT:
    case BTN_DPAD_UP: case BTN_DPAD_DOWN: case BTN_DPAD_LEFT: case BTN_DPAD_RIGHT:
    case BTN_TL: case BTN_TR: case BTN_TL2: case BTN_TR2: case BTN_SELECT: case BTN_START:
        return false;
    default:
        return true;
    }
}

static long long nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// 进程被人杀了（还是自己崩了）也得留一句话，否则又回到"黑屏，不知道为什么"。
// 只做 async-signal-safe 的事：write + _exit。
static void fatalHandler(int sig) {
    const char *name = "?";
    switch (sig) {
    case SIGSEGV: name = "SIGSEGV（内存越界）"; break;
    case SIGBUS:  name = "SIGBUS"; break;
    case SIGABRT: name = "SIGABRT"; break;
    case SIGTERM: name = "SIGTERM（被 kill，可能是菜单/parent 结束）"; break;
    case SIGHUP:  name = "SIGHUP"; break;
    case SIGQUIT: name = "SIGQUIT"; break;
    case SIGINT:  name = "SIGINT"; break;
    case SIGPIPE: return;  // 子进程管道断了不该杀自己
    }
    if (sig == SIGPIPE) return;
    write(STDERR_FILENO, "!! 收到信号 ", 13);
    write(STDERR_FILENO, name, strlen(name));
    write(STDERR_FILENO, "\n", 1);
    _exit(3);
}

static void installFatalHandlers() {
    for (int s : { SIGSEGV, SIGBUS, SIGABRT, SIGTERM, SIGHUP, SIGQUIT, SIGINT })
        signal(s, fatalHandler);
    signal(SIGPIPE, SIG_IGN);
}

// 把一个已连接的输出接管过来。双屏机器上两个 connector 都会走一遍，
// 只认第一个会开到"另一块屏"上（用户看到主屏全黑）。
static bool screenSetup(int drmFd, Screen &s, drmModeConnector *c, uint32_t crtcId) {
    s.conn = c;
    s.crtcId = crtcId;
    s.mode = c->modes[0];
    s.saved = drmModeGetCrtc(drmFd, crtcId);

    s.creq.width = s.mode.hdisplay;
    s.creq.height = s.mode.vdisplay;
    s.creq.bpp = 32;
    if (drmIoctl(drmFd, DRM_IOCTL_MODE_CREATE_DUMB, &s.creq) != 0) {
        uiLog("  ! create dumb %ux%u 失败：%s", s.mode.hdisplay, s.mode.vdisplay, strerror(errno));
        return false;
    }
    if (drmModeAddFB(drmFd, s.creq.width, s.creq.height, 24, 32, s.creq.pitch, s.creq.handle, &s.fbId) != 0) {
        uiLog("  ! add fb 失败：%s", strerror(errno));
        return false;
    }
    drm_mode_map_dumb mreq{};
    mreq.handle = s.creq.handle;
    if (drmIoctl(drmFd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) != 0) {
        uiLog("  ! map dumb 失败：%s", strerror(errno));
        return false;
    }
    s.map = (uint8_t *)mmap(nullptr, s.creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, drmFd, mreq.offset);
    if (s.map == MAP_FAILED) {
        uiLog("  ! mmap 帧缓冲失败：%s", strerror(errno));
        s.map = nullptr;
        return false;
    }
    uiLog("  -> 接管 connector %u / crtc %u / %ux%u", c->connector_id, crtcId,
          s.mode.hdisplay, s.mode.vdisplay);
    return true;
}

static void screenTeardown(int drmFd, Screen &s) {
    if (s.saved) {
        drmModeSetCrtc(drmFd, s.saved->crtc_id, s.saved->buffer_id, s.saved->x, s.saved->y,
                       &s.conn->connector_id, 1, &s.saved->mode);
        drmModeFreeCrtc(s.saved);
    }
    if (s.map) munmap(s.map, s.creq.size);
    if (s.fbId) drmModeRmFB(drmFd, s.fbId);
    if (s.creq.handle) {
        drm_mode_destroy_dumb dreq{s.creq.handle};
        drmIoctl(drmFd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
    }
    if (s.conn) drmModeFreeConnector(s.conn);
}
#endif

// ---------------------------------------------------------------- main

int main(int argc, char **argv) {
    Font font;
    if (!font.load(findFont())) { fprintf(stderr, "Failed to load font\n"); return 1; }

    if (argc >= 3 && std::string(argv[1]) == "--preview") {
        State st;
        st.installed = true;
        st.storeHooked = true;
        st.proxy = "http://192.168.1.2:7890";
        st.version = "0.7.0";
        std::string mode = (argc >= 4) ? argv[3] : "fresh";
        if (mode == "fresh") {
            st.installed = false; st.storeHooked = false; st.proxy.clear();
        } else if (mode == "running") {
            st.job = 2;
        } else if (mode == "ok") {
            st.tested = true; st.verdict = 1;
            st.lines = { "== 代理", "http://192.168.1.2:7890 可用",
                         "== 镜像", "https://ghfast.top/ → 200 0.412",
                         "== 直连", "官方 → 200 1.084" };
        } else if (mode == "fail") {
            st.tested = true; st.verdict = 2;
            st.lines = { "== 代理", "http://192.168.1.2:7890 连不上",
                         "== 镜像", "https://ghfast.top/ → 失败 -",
                         "== 直连", "官方 → 失败 -" };
        }
        Canvas cv;
        renderUI(cv, font, st);
        savePPM(cv, argv[2]);
        return 0;
    }

#ifndef PREVIEW_ONLY
    installFatalHandlers();
    uiLog("==== %s 启动，字体 %s", NETUI_VER, findFont().c_str());

    int drmFd = -1;
    for (const char *p : { "/dev/dri/card0", "/dev/dri/card1", "/dev/dri/card2" }) {
        drmFd = open(p, O_RDWR | O_CLOEXEC);
        if (drmFd >= 0) { uiLog("打开 %s", p); break; }
    }
    if (drmFd < 0) { uiLog("! 没有可用的 /dev/dri/card*（%s）", strerror(errno)); return 1; }

    drmModeRes *res = drmModeGetResources(drmFd);
    if (!res) uiLog("! drmModeGetResources 失败：%s", strerror(errno));

    std::vector<Screen> screens;
    for (int i = 0; res && i < res->count_connectors; ++i) {
        drmModeConnector *c = drmModeGetConnector(drmFd, res->connectors[i]);
        if (!c) continue;
        uiLog("connector %u: connection=%d modes=%d", c->connector_id, c->connection, c->count_modes);
        if (c->connection != DRM_MODE_CONNECTED || c->count_modes == 0) {
            drmModeFreeConnector(c);
            continue;
        }
        drmModeEncoder *enc = c->encoder_id ? drmModeGetEncoder(drmFd, c->encoder_id) : nullptr;
        uint32_t crtcId = enc ? enc->crtc_id : (res->count_crtcs > 0 ? res->crtcs[0] : 0);
        if (enc) drmModeFreeEncoder(enc);

        bool dup = false;
        for (auto &s : screens) if (s.crtcId == crtcId) { dup = true; break; }
        if (dup) {
            uiLog("  connector %u 与前面的屏共用 crtc %u，跳过", c->connector_id, crtcId);
            drmModeFreeConnector(c);
            continue;
        }
        Screen s;
        if (screenSetup(drmFd, s, c, crtcId)) screens.push_back(s);
        else { screenTeardown(drmFd, s); }
    }
    if (screens.empty()) { uiLog("! 没有能接管的屏（DRM）"); return 1; }

    bool masterTried = false;
    auto blit = [&](const Canvas &cv) {
        for (auto &s : screens) {
            for (int y = 0; y < (int)s.creq.height; ++y) {
                int sy = y * cv.h / (int)s.creq.height;
                uint32_t *row = (uint32_t *)(s.map + y * s.creq.pitch);
                for (int x = 0; x < (int)s.creq.width; ++x)
                    row[x] = cv.px[sy * cv.w + (x * cv.w / (int)s.creq.width)];
            }
            int rc = drmModeSetCrtc(drmFd, s.crtcId, s.fbId, 0, 0, &s.conn->connector_id, 1, &s.mode);
            // 第一次失败且像是"别人还占着 DRM master"（EACCES/EBUSY）→ 抢一次再试。
            // 不抢的话表现就是整屏黑：菜单已把自己藏起来，我们又画不上去。
            if (rc != 0 && !masterTried && (errno == EACCES || errno == EBUSY)) {
                masterTried = true;
                uiLog("SetCrtc 失败（%s），试着抢 DRM master", strerror(errno));
                if (drmSetMaster(drmFd) == 0) {
                    rc = drmModeSetCrtc(drmFd, s.crtcId, s.fbId, 0, 0, &s.conn->connector_id, 1, &s.mode);
                    uiLog("抢到 master，再 SetCrtc：%s", rc == 0 ? "成功" : strerror(errno));
                } else {
                    uiLog("抢 master 失败：%s", strerror(errno));
                }
            }
            if (rc != 0 && !s.errLogged) {
                s.errLogged = true;
                uiLog("! SetCrtc(crtc %u) 失败：%s", s.crtcId, strerror(errno));
            }
        }
    };

    std::vector<pollfd> fds;
    DIR *d = opendir("/dev/input");
    if (d) {
        while (auto *e = readdir(d)) {
            if (strncmp(e->d_name, "event", 5) == 0) {
                int fd = open((std::string("/dev/input/") + e->d_name).c_str(), O_RDONLY | O_NONBLOCK);
                if (fd >= 0) fds.push_back({fd, POLLIN, 0});
            }
        }
        closedir(d);
    }

    State st = queryState();
    Canvas cv;
    renderUI(cv, font, st);
    blit(cv);
    uiLog("首帧已画：屏 %d 个，输入设备 %d 个，安装=%d，代理=%s",
          (int)screens.size(), (int)fds.size(), (int)st.installed,
          st.proxy.empty() ? "无" : st.proxy.c_str());
    if (fds.empty()) uiLog("! 一个输入设备都没打开，按键不会有反应");

    Job job;
    bool dirty = true, quit = false;
    const long long LONG_MS = 800;   // 按住超过这个时长 = 返回主菜单
    int pressCode = -1;
    long long pressAt = 0;

    // 子进程的输出除了上屏，也追加进 netui.log（入口脚本会给它加时间戳、抄到 TF 卡）。
    // 屏幕只有 10 行，而诊断恰恰需要完整的那几行。
    //
    // ★ jobOut 必须一路累积：poll 一次只可能读到一段（几行）。
    //   每次只把"这一段"当成整个结果，屏幕上就只剩最后几行，日志也会因为
    //   计数对不上而丢掉后面的输出 —— 真机上就是这么丢掉 "转发 连不上" 和
    //   镜像结果的（一路只剩 掌机 / == 代理 == / 端口 通）。
    std::string jobOut;
    size_t jobLogged = 0;
    auto logJobOutput = [&](const std::vector<std::string> &ls) {
        if (ls.size() <= jobLogged) return;
        FILE *lf = fopen((st.dir + "/netui.log").c_str(), "a");
        if (lf) {
            for (size_t i = jobLogged; i < ls.size(); ++i) fprintf(lf, "    | %s\n", ls[i].c_str());
            fclose(lf);
        }
        jobLogged = ls.size();
    };

    auto killJob = [&]() {
        if (job.pid > 0) {
            kill(job.pid, SIGTERM);
            waitpid(job.pid, nullptr, WNOHANG);
            uiLog("已结束子进程 %d", (int)job.pid);
        }
        if (job.fd >= 0) { close(job.fd); job.fd = -1; }
        job.pid = -1;
    };

    // 短按 = 确认（装 / 测）。装完顺带测一次，省得还要再按一下。
    auto confirmAction = [&]() {
        if (st.job != 0) { uiLog("有任务在跑，忽略这次确认"); return; }
        if (!st.installed) {
            std::string inst = st.dir + "/install.sh";
            if (!fileExists(inst)) inst = "/roms/ports/net-boost/install.sh";
            uiLog("开始安装：%s", inst.c_str());
            if (fileExists(inst)) {
                st.job = 1; st.tested = false; st.lines.clear(); st.verdict = 0; jobOut.clear(); jobLogged = 0;
                dirty = true;
                if (!jobStart(job, "sh '" + inst + "'")) { st.job = 0; uiLog("! 起不了 install.sh"); }
            } else {
                st.lines = { "找不到 install.sh", "把 net-boost 目录放在 roms/ports/ 下" };
                st.tested = true; st.verdict = 2; dirty = true;
            }
        } else {
            uiLog("开始测试：%s/bin/netctl test", st.dir.c_str());
            st.job = 2; dirty = true; jobOut.clear(); jobLogged = 0;
            if (!jobStart(job, st.dir + "/bin/netctl test")) {
                st.job = 0;
                st.lines = { "起不了 netctl test" };
                st.tested = true; st.verdict = 2; dirty = true;
                uiLog("! 起不了 netctl test");
            }
        }
    };

    while (!quit) {
        if (dirty) { renderUI(cv, font, st); blit(cv); dirty = false; }

        std::vector<pollfd> all = fds;
        int jobIdx = -1;
        if (job.fd >= 0) { jobIdx = (int)all.size(); all.push_back({job.fd, POLLIN, 0}); }
        if (all.empty()) { usleep(200000); continue; }

        int pr = poll(all.data(), all.size(), 100);
        // 不依赖内核发 EV_KEY value==2 自动重复事件：按住满 800ms 立即退出
        if (pressCode != -1 && nowMs() - pressAt >= LONG_MS) {
            uiLog("长按达到 %lldms，返回主菜单", (long long)LONG_MS);
            killJob();
            quit = true;
            break;
        }
        if (pr <= 0) continue;

        // 子进程输出
        if (jobIdx >= 0 && job.fd >= 0 && (all[jobIdx].revents & (POLLIN | POLLHUP))) {
            std::string out;
            int jcode = -1;
            bool done = jobPump(job, out, jcode);
            if (done) uiLog("任务结束：%s → 退出码 %d", job.cmd.c_str(), jcode);
            if (!out.empty() || done) {
                jobOut += out;                       // 累积整轮输出，不是"这一段"
                auto lines = splitLines(jobOut);
                logJobOutput(lines);
                if (done) {
                    if (st.job == 2) {
                        st.lines = lines;
                        st.tested = true;
                        st.verdict = judge(lines);
                    } else {
                        st = queryState();
                        if (st.installed) {
                            // 装完立刻测一次，省得用户还要再按一下
                            if (jobStart(job, st.dir + "/bin/netctl test")) {
                                st.job = 2; jobOut.clear(); jobLogged = 0;
                            } else {
                                st.job = 0;
                            }
                        } else {
                            st.lines = lines;
                            st.tested = true;
                            st.verdict = 2;
                            st.job = 0;
                        }
                    }
                    if (job.fd < 0 && st.job == 2 && job.pid < 0) {
                        // 安装完但没能起测试：收尾
                        st.job = 0;
                    }
                    dirty = true;
                } else if (!lines.empty()) {
                    // 还没跑完：也让用户看到在动
                    st.lines = lines;
                    dirty = true;
                }
            }
        }

        // 按键：**短按 = 确认，长按（800ms）= 返回主菜单**。
        // 不硬绑"A 就是 304、B 就是 305"：有些掌机的 A/B 是反的（Nintendo 布局，
        // 物理 A 发的是 BTN_EAST），硬绑的后果就是"一按 A 直接退出"——真机上撞到的就是这个。
        for (size_t i = 0; i < fds.size(); ++i) {
            if (!(all[i].revents & POLLIN)) continue;
            input_event ev;
            while (read(fds[i].fd, &ev, sizeof(ev)) == sizeof(ev)) {
                if (ev.type != EV_KEY) continue;
                if (!isActionKey(ev.code)) continue;

                if (ev.value == 1) {                       // 按下
                    pressCode = ev.code;
                    pressAt = nowMs();
                    uiLog("按下 code=%d（%s）", ev.code, keyName(ev.code));
                } else if (ev.value == 2) {                // 按住不放（自动重复）
                    if (pressCode == ev.code && nowMs() - pressAt >= LONG_MS) {
                        uiLog("长按达到 %lldms，返回主菜单", (long long)LONG_MS);
                        killJob();
                        quit = true;
                    }
                } else if (ev.value == 0) {                // 松开
                    long long held = (pressCode == ev.code) ? nowMs() - pressAt : 0;
                    uiLog("松开 code=%d，按了 %lldms", ev.code, held);
                    if (pressCode == ev.code && ev.code != -1) {
                        if (held >= LONG_MS) {
                            uiLog("按判定：长按 → 返回主菜单");
                            killJob();
                            quit = true;
                        } else if (held > 0) {
                            uiLog("按判定：短按 → 确认");
                            confirmAction();
                        }
                    }
                    pressCode = -1;
                }
            }
        }
    }

    for (auto &pf : fds) close(pf.fd);
    for (auto &s : screens) screenTeardown(drmFd, s);
    close(drmFd);
    uiLog("==== %s 正常退出", NETUI_VER);
#endif
    return 0;
}
