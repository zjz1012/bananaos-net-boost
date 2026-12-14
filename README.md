# BananaOS 国内网络加速（外挂）

**[⬇ 下载 net-boost-full.zip](https://github.com/zjz1012/bananaos-net-boost/releases/latest/download/net-boost-full.zip)**（含编好的 `network-ui`，解压即用）

解决四件事：**商店加载/下载、PortMaster 闪退与超时、在线更新拉不动、以及"公共镜像有一天会失效"**。
纯 `/data` 外挂，零系统分区改动、不用重编固件、可一键还原。

> 设计上不内置任何代理工具。它只是让掌机**认得**你在局域网里已经跑着的那台 clash / 软路由，
> 并且在没有代理时退回现在的镜像方案 —— 两条路都当作"下载端点"，按顺序试。

## 它接管了什么

| 组件 | 接管点 | 怎么接的 |
|---|---|---|
| 商店启动 | `/data/banana/systems.conf` 的 `[rocknixdsstore] run` | 系统自带的卡上覆盖机制（`systems-merge` 只改它指定的键） |
| 商店下载 | 同上，转由 `bin/run-store.sh` 导出 `https_proxy` 后原样交回 `run-store` | curl 全部是 https，天然生效 |
| PortMaster | `/roms/ports/PortMaster.sh`（备份后替换） | `PYTHONPATH` 注入 `pm/sitecustomize.py`，不动它自己的文件，自我更新后仍有效 |
| 在线更新 | `bin/ota-fetch.sh` | 外挂自己把 `.update.tar` 下到 `banana/updates/`，系统原有的离线安装直接认 |

**刻意不做的事**：不改 `/usr/libexec/banana/update`，不改 `/usr/share/banana/apps/store/rocknixds-store`，
不写系统分区，不动 `settings.conf`。

## 为什么只导出 `https_proxy`，不导出 `http_proxy`

商店跟菜单通信走 `http://localhost:1234/notify`，curl 与 requests 都按 URL 的 scheme 选代理，
**只导出 `https_proxy` 就天然把它排除在外**。导出 `http_proxy` 会让 notify 也进代理，商店直接卡死；
顺带 Syncthing（Go 读 `HTTP_PROXY`）同步局域网终端也会一起坏掉。

同理，PortMaster 那边连环境变量都不设，而是用 requests 的 per-request `proxies=`，
这个进程里其他 https 调用完全不受影响。

## 文件

| 文件 | 作用 |
|---|---|
| `lib.sh` | 公共库：读配置、路由表、代理探测（5 分钟缓存）、镜像记忆（10 分钟）、统一下载 |
| `net.conf` | 唯一配置。代理、优先级、镜像池、各组件开关、更新源 |
| `bin/netctl` | 命令行：`status / proxy / priority / on|off / test / update / forget` |
| `bin/run-store.sh` | 商店包装。找不到 `run-store` 时会去系统 `systems.conf` 里找当前命令兜底 |
| `bin/ota-fetch.sh` | 代下载升级包，带断点续传、SHA256 校验、空间预检 |
| `bin/pick-release.py` | 从 releases JSON 里挑本机型的包（**版本号必须以数字开头**，否则 rgds 会认领 rgds-plus 的包） |
| `bin/merge-systems.py` | 只改 `[rocknixdsstore]` 的 `run` 一个键，其余字节原样；`--get` 记原值，`--remove` 精确还原 |
| `pm/sitecustomize.py` | PortMaster 补丁：镜像 → 直连 → 代理 的逐跳重试 + 异常归一 |
| `pm/PortMaster.sh` | 替换后的站内入口，只多一行 `PYTHONPATH` |
| `ui/netui.cpp` | **界面**：DRM/KMS + FreeType 一屏，状态 + 连通性 + 按 A 安装。`--preview` 可离线出图 |
| `ui/preview.py` | 开发期在本机用同一套绘制逻辑出图（CI 不用它） |
| `network-ui` | 上面那个编出来的 aarch64 可执行文件（CI 产出，不进 git） |
| `网络加速.sh` | Ports 入口：补界面到 `/data` → 缺东西就装 → **从 `/data/banana-net/network-ui` 开界面**；全程写 `netui.log` |
| `网络加速-卸载.sh` | Ports 入口：点一次 = 卸载一次 |
| `install.sh` / `uninstall.sh` | 安装 / 卸载。卸载会先撤覆盖再删包装，避免中间态把商店弄打不开 |

## 部署（不需要 SSH）

1. `net-boost` 整个目录 → `roms/ports/net-boost/`
2. 目录里的 `网络加速.sh` 和 `网络加速-卸载.sh` → 拷到 `roms/ports/` 下

在菜单 **Ports** 里点「网络加速」：

- **有界面** → 第一次点会先装到 `/data/banana-net`（几秒黑屏），装完**同一个进程里直接把界面开出来**；
  之后每次点都是秒开。界面显示装没装、代理、商店接管状态，**右下角有界面版本号**
  （换包没生效时，一眼就能看出跑的还是旧版）。
  **按键只有两种操作：短按任意键 = 确认（测连通；没装时就是安装），按住 0.8 秒 = 返回主菜单。**
  （不认具体键码——有些掌机 A/B 是反的，物理 A 发的是 `BTN_EAST`，
  按「A=304」硬绑的后果就是「一按 A 直接退出」；这个问题真机日志里抓到过。）
- **界面二进制只从 `/data` 跑，不从 TF 卡跑** —— roms 分区常带 `noexec`（或本身是 FAT，没有执行位），
  从卡上 `exec` 会失败，表现就是**整屏黑、什么都不出来**。这一点和同机的 `pinyin-loader` 一致。

装完**重启一次菜单**，商店的接管才生效。

> **怎么判断成没成？** 不用看日志 —— 直接进商店，列表能刷出来、能下载到 100% 就是成了。

### 黑了先看这张卡上的 `netui.log`

每次点击都会在 **`roms/ports/net-boost/netui.log`** 记：入口脚本在哪、找到的源目录、
`install` 的退出码、界面启没启动、以及界面自己打出来的全部细节 ——
打开了哪张 `card*`、几个 connector、接管了哪个 crtc、`SetCrtc` 成没成功、
**每一次按键的键码和按了多久**、每个动作（安装 / 测试）的起止、
进程是被信号杀掉的还是自己退出的（`SIGTERM` = 被菜单掐掉，`SIGSEGV` = 崩了）。
插到电脑上用记事本打开就能看。界面里跑的安装与测试，完整输出也会以 `    | ` 开头追加进这个文件
（屏幕上只有 10 行，日志里是全文）。

要界面就得有 `network-ui` 那个二进制 —— 它由 `.github/workflows/build-net-boost.yml` 交叉编译，
产物 `net-boost-full.zip` 挂在 Release `net-boost-v1`。也可以在本机编（见下）。

## 自己编界面

界面和 `pinyin-loader` 同一套画法，编译命令也一样：

```sh
# 本机看长相（不出二进制，只出 PPM）
g++ -O2 -std=c++17 -DPREVIEW_ONLY ui/netui.cpp \
    -I/usr/include/freetype2 -lfreetype -o /tmp/netui-preview
/tmp/netui-preview --preview /tmp/ok.ppm ok

# 给掌机编
aarch64-linux-gnu-g++ -O2 -std=c++17 ui/netui.cpp \
    -I/usr/include/libdrm -I/usr/include/freetype2 -ldrm -lfreetype -o network-ui
```

`--preview` 的 mode：`fresh`（未装）、`idle`（装好没测）、`running`（测试中）、`ok`、`fail`。

## 命令行（不用界面时）

```sh
/data/banana-net/bin/netctl proxy http://192.168.1.2:7890
/data/banana-net/bin/netctl test
```

**点完没反应就看日志**：TF 卡插电脑，打开 `roms/ports/net-boost/netui.log`，
里面记了每次点击的时间、执行到哪一步、`install` 的退出码和当前状态。

## 配置（改卡上那份：`roms/ports/net-boost/net.conf`）

**不要改 `/data/banana-net/net.conf`**：没 SSH 根本进不去，而且它是副本。

正确的是把 TF 卡插到电脑，用记事本打开 `roms/ports/net-boost/net.conf`，
改 `proxy = ` 那一行，插回掌机，**再点一次「网络加速」**——入口会先把卡上这份同步到 `/data`，再开界面。

只改这一行，比如：

```
proxy = http://192.168.1.100:7890
```

- 地址 = 跑 clash 的那台机器的局域网 IP（不是掌机自己的，也不是 `.2` 这个例子值）
- 端口 = clash 的混合端口，默认 `7890`；**必须带 `http://`**
- 留空 = 不用代理，行为和原版完全一样

`priority` 想改成代理优先就写 `priority = proxy`，其余键一般不用动。

| 键 | 默认 | 说明 |
|---|---|---|
| `proxy` | 空 | 局域网里 clash / 软路由的地址，如 `http://192.168.1.2:7890` |
| `priority` | `mirror` | `mirror` 镜像优先（保持现状）；`proxy` 代理优先（常开 clash 的人更快） |
| `mirrors` | ghfast / gh-proxy | 空格分隔，按顺序试；只对 github.com / api / raw / codeload 生效 |
| `store` `portmaster` `ota` | `on` | 单独关掉某个组件，用来排查"是不是这一步引起的" |
| `ota_feed` | 空（官方） | 中国区特供版应填自己的 Releases，例如 `https://api.github.com/repos/zjz1012/BananaLinux/releases?per_page=10` |

**生效时机**（它不是后台服务，没有"重启服务"这回事）：

| 改的是 | 什么时候生效 |
|---|---|
| `proxy` / `mirrors` / `priority` | OTA、PortMaster、下载：**下一次调用就生效**；商店：要**重启一次菜单**（它的环境变量在进程启动那一刻就定下了） |
| `store` / `portmaster` / `ota` | 同上 |

## 它是怎么生效的：没有后台进程

全程**不常驻**：没有守护进程、不监听端口、不接管流量、不开机自启。它只在三个地方把"代理"交给要联网的那个进程：

| 组件 | 做法 | 影响范围 |
|---|---|---|
| 商店 | `systems.conf` 的 `[rocknixdsstore] run` 指向 `run-store.sh`，它 `export https_proxy` 后 `exec` 真正的商店 | 只有商店这个进程树 |
| PortMaster | `PYTHONPATH` 注入 `sitecustomize.py`，每条请求用 `proxies=` 传代理 | 只有 pugwash |
| OTA 下载 | `ota-fetch.sh` 每个请求自己带 `-x` | 只有这一次下载 |

三个共同点：**只导出 `https_proxy`，绝不导出 `http_proxy`**（否则 `localhost:1234/notify` 这类本机通信也会被塞进代理，商店直接卡死）；**代理先探测通了才启用**（结果写 `.proxy-ok`，5 分钟内复用）。

所以电脑关机、clash 关掉，都不会有东西卡着：下一次启动商店时先探测一次（最多 15 秒），不通就写日志「按无代理继续」，照常走镜像或直连。

## 排查

界面里的「测试」现在是**逐段**给结论，不再只有一句"连不上"：

```
== 掌机 ==
掌机 192.168.1.30/24  网关 192.168.1.1
== 代理 ==
192.168.1.155:7890 · 端口 通（应答 400）
转发 连不上（curl 28 · 超时）
提示 端口超时：防火墙拦了，或掌机和电脑不在同一网段
== 镜像 ==
...
```

看到哪一行就对应改哪一处：

| 屏幕上的那行 | 实际含义 | 要动的地方 |
|---|---|---|
| `端口 连不上（被拒绝）` | 电脑上没人监听这个端口 | clash 没启动；或没开 **Allow LAN**（只监听 127.0.0.1）；或端口写错 |
| `端口 超时` | 包发出去没人回 | Windows 防火墙拦了（专用网络要允许）；或掌机和电脑不同网段 |
| `端口 通` + `转发 连不上` | 代理收到了但出不去 | 节点没连上/挂了；或规则把 `github.com` 走了直连 |
| `地址写错了` | DNS 解析不了这个主机名 | IP 打错，或电脑 DHCP 换了地址（`ipconfig` 重看一次） |
| `转发 可用` | 代理这条通了 | 剩下就是镜像的事 |
| `配置 [http://…7890] 24 字节` | 代理值原样打出，含看不见的字符 | 字节数要比肉眼看到的串长 1~2 以内；多出来就是行尾空格或 `\r` |
| `http 转发 不通` | 端口通，但代理连纯 http 都发不出去 | 节点挂了 / 订阅到期 / 规则全 REJECT |
| `轨迹 CONNECT 没被受理` | 代理收到 TCP 但没回 `200 Connection established` | 规则 `REJECT`，或代理要认证 |
| `轨迹 CONNECT 已被代理受理` + `TLS 没开始` | 隧道建好了，可上游那条连不上 | 节点挂了 / 订阅到期，与局域网无关 |
| `轨迹 TLS 握手已开始` 仍报 28 | 隧道与 TLS 都开了，卡在传输 | MTU/PMTU 或分流规则，改用镜像即可绕过 |

**动手前的三条硬条件**（缺一条，界面一定报"连不上"，不是外挂的问题）：

1. 代理软件的「**允许局域网连接 / Allow LAN**」必须打开；
2. 端口要填**混合端口 / HTTP 端口**：Clash 常见 `7890`，Clash Verge 常见 `7897`，
   填成 socks 端口（`7891`）在 HTTP 上连不上；
3. 掌机和电脑在**同一个网段**（都是 `192.168.1.x`），掌机连的是热点就不行了。

| 症状 | 看什么 |
|---|---|
| 设了代理但还是慢 | 界面测试里 `转发` 那一行是不是"可用"；再看上面的三条硬条件 |
| 商店还是打不开 | `netctl off store` 还原成原版行为，先确认不是外挂引起的；再看 `tail /data/banana-net/net.log` |
| PortMaster 闪退 | `cat /data/roms/ports/PortMaster/log.txt`；确认 `PortMaster.sh` 里有那行 `PYTHONPATH` |
| 更新下不动 | `netctl update --dry` 看挑到哪个包；镜像不支持 Range 会导致续传失败，换 `mirrors` 里的下一家 |

`net.log` 每次下载都会写一行"走哪条路成功/失败"，排查基本靠它。

## 验收（改完至少跑一遍）

1. **代理开且可用** → 商店列表、下载、PortMaster、`netctl update` 全部走通；
2. **代理开着但 clash 关了** → 各处 5 秒内安静回退到镜像，不闪退、不卡死（探测缓存会让它 5 分钟内不再重试代理）；
3. **代理关（默认）** → 与未装外挂时行为一致；
4. **局域网功能不受影响**：Syncthing、家庭服务器/RomM、商店与菜单的 notify 都正常。

## 还原

```sh
sh /data/banana-net/uninstall.sh
```

会先撤 `systems.conf` 的覆盖（并**还原成安装前那个原值**），再把 PortMaster 入口还原、删掉 Ports 条目和文件。
备份保留在：

- `/data/banana/systems.conf.before-netboost`
- `/data/roms/ports/PortMaster.sh.before-netboost`

## 已知局限

- **代理只在同一局域网可达**。掌机连手机热点、或者在外面用 4G，代理就失效 —— 不是故障，是原理决定的。
- **SOCKS 只当实验**。curl 直接支持 `socks5h://`，但 PortMaster 走 Python requests，socks 需要 PySocks，
  它自带的 exlibs 里大概率没有。日常用 clash 的**混合端口（7890）**即可，HTTP 够用。
- **商店这边没有 fail-fast**：没有改 `rocknixds-store` 本身，所以仍是它自己的 `--max-time 30`，
  代理/镜像不通时会更慢一点，但不会崩。要更快就得给那个脚本打补丁，属于下一步。
- **界面依赖 `network-ui` 这个二进制**。它不在 git 里，由 CI 交叉编译产出（或本机编，见上）。
  没有它时入口会退回「装一次 + 写日志」，不会闪退。
- 界面用的是 DRM/KMS 独占面板（和 `pinyin-loader` 同一条路），所以进去后**不会同时看到系统菜单**，
  长按 0.8 秒才把面板还回去。
- 界面里**不设代理地址**（掌机没有键盘）。代理写在 `net.conf` 的 `proxy =`，在电脑上改，插回卡再点一次安装。
- 与旧的 `extras/portmaster-optimize` 功能重叠，本外挂是它的超集。两个都装时 `PYTHONPATH` 会优先用本外挂；
  旧目录留着不影响，删掉也行。
