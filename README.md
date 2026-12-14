# BananaOS 国内网络加速（外挂）

**[⬇ 下载最新 net-boost-full.zip](https://github.com/zjz1012/bananaos-net-boost/releases/latest/download/net-boost-full.zip)**（含编译好的 `network-ui`，解压即用）

## 干什么用

纯 `/data` 外挂，零系统分区改动、无需重编固件、可一键还原，用于解决国内网络环境下 BananaOS 的三类问题：

- **商店加载慢 / 下载失败**：通过局域网代理或镜像加速访问。
- **PortMaster 闪退 / 超时**：自动按 镜像 → 直连 → 代理 逐跳重试，并兜底异常避免闪退。
- **在线更新拉不动**：支持断点续传与 SHA256 校验，自动下好离线升级包交给系统安装。

> 不内置任何代理工具：有局域网 Clash / 软路由时自动走代理，没有或断开时自动回退到 GitHub 镜像 / 直连。

## 技术路线

全程**无后台常驻进程、不改系统分区、不动 `settings.conf`**，只在对应入口按需生效：

| 组件 | 接管方式 | 说明 |
|---|---|---|
| 商店 | `/data/banana/systems.conf` 覆盖 `[rocknixdsstore] run` | 经 `bin/run-store.sh` 探测代理可用后**仅导出 `https_proxy`**（不导 `http_proxy`，避免影响 `localhost:1234/notify` 与局域网服务） |
| PortMaster | 备份并替换 `/roms/ports/PortMaster.sh` | 通过 `PYTHONPATH` 注入 `pm/sitecustomize.py`，按每条请求设置 `proxies=`，PortMaster 自我更新后仍有效 |
| 在线更新 | `bin/ota-fetch.sh` | 经代理/镜像池将 `.update.tar` 下到 `/data/banana/updates/`，由系统自带离线更新安装 |
| 掌机界面 | `/data/banana-net/network-ui`（DRM/KMS + FreeType） | 从 `/data` 运行（避开 TF 卡 `noexec`/FAT 限制），查看状态、测连通性并落盘日志 `netui.log` |

## 使用教程

### 1. 部署到 TF 卡

1. 下载并解压 `net-boost-full.zip`。
2. 将 `net-boost` 整个目录复制到 `roms/ports/net-boost/`。
3. 将目录里的 `网络加速.sh` 和 `网络加速-卸载.sh` 复制到 `roms/ports/` 下。

### 2. 配置代理（可选）

不配代理默认走镜像。如需使用局域网 Clash / 软路由，用记事本打开 TF 卡上的 `roms/ports/net-boost/net.conf`，修改 `proxy` 一行：

```ini
proxy = http://192.168.1.100:7890
```

- 需打开代理软件的 **Allow LAN（允许局域网连接）**，端口填 **HTTP / 混合端口**（如 `7890` / `7897`），且掌机与电脑在同一局域网。
- 想让代理优先于镜像，可把 `priority = mirror` 改为 `priority = proxy`。
- 改完插回掌机，在 Ports 里再点一次「网络加速」即可自动同步生效。

### 3. 安装与操作

1. 在掌机 **Ports** 中打开「**网络加速**」：首次点击会自动安装到 `/data/banana-net` 并打开状态界面。
2. 界面按键操作：
   - **短按任意键**：安装 / 测试连通性（实时显示结果）。
   - **长按 0.8 秒**：返回主菜单。
3. 安装完成后**重启一次菜单**，商店接管即可生效。

### 4. 命令行与卸载

- **命令行**（SSH 可用时）：
  ```sh
  /data/banana-net/bin/netctl status        # 查看状态
  /data/banana-net/bin/netctl test          # 逐段测连通性
  /data/banana-net/bin/netctl update        # 下载最新系统升级包
  ```
- **一键卸载**：在 Ports 中点击「**网络加速-卸载**」，或运行 `sh /data/banana-net/uninstall.sh`（自动还原 `systems.conf` 与 `PortMaster.sh`）。
- **排查日志**：插卡到电脑查看 `roms/ports/net-boost/netui.log`（界面与测试日志）及 `net-trace.log`（商店/下载记录）。
