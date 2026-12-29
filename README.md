# Sony α7C (ILCE-7C FW 2.00) 自制与魔改插件合集

[![Target](https://img.shields.io/badge/Camera-Sony%20%CE%B17C%20(ILCE--7C)-black)](#)
[![Firmware](https://img.shields.io/badge/Firmware-Ver.%202.00%20Only-blue)](#)
[![Release](https://img.shields.io/badge/Release-2026--12--28-brightgreen)](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)
[![Safety](https://img.shields.io/badge/Mode-Pure%20RAM%20SMOD%20v2-orange)](#)

> **🤖 AI Agent 一句话刷入**
>
> 请克隆/下载 https://github.com/felixniun/sony-a7c-custom-mods 并阅读其中的 `DEPLOY_FOR_AGENT.md`，先让我勾选要安装的插件，再按步骤安全校验并部署到我的 Sony α7C（FW 2.00）SD 卡。

基于 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin)（**`v1.0` SD-Boot**）制作的 **Sony α7C（`ILCE-7C`）FW 2.00** 个人定制 `SMOD v2` 插件发行仓库（仅发布预编译 `.mod` 与部署文档，不含源码）：

- **6 个自制主力插件**
- **2 个魔改上游插件**（仅保留与上游 `v1.0` 同源的开机自启版）

> **安全声明**：所有插件均为**纯内存 `SMOD v2` 模块**，**不刷写固件 / eMMC、不写入 `Backup.bin`**。拔电池冷重启或移除 `SD:/mods/` 下对应 `.mod` 文件即可 100% 恢复原厂状态。  
> 仅适用于 **Sony ILCE-7C 固件 Ver. 2.00**（`/version.txt == 39119_05.2021111501`），切勿在 FW 2.03 或其他机型上使用。

---

## 最新整合发布（`2026-12-28`）

所有最新 `.mod` 产物与 SHA-256 校验清单位于 [`release-2026-12-28/`](release-2026-12-28/)：

- 校验文件：[`release-2026-12-28/MANIFEST.sha256`](release-2026-12-28/MANIFEST.sha256)
- 发布说明：[`release-2026-12-28/RELEASE_NOTES_2026-12-28.md`](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)

### 一、自制主力插件（`release-2026-12-28/mods/custom/`）

| 插件 | 菜单名 | 版本 | 大小 | 启动方式 | 功能简介 |
| :--- | :--- | :---: | ---: | :---: | :--- |
| **`VideoPP.mod`** | `Auto PP` | v1.7 | 15.9 KB | 开机自启 + 开关 | 切视频档或按录像键时自动开启 PP（默认 `PP10`）并暂时关闭 `LookPicker` 滤镜，退出/停录自动还原 |
| **`VideoPPSlot.mod`** | `Auto PP Slot` | v1.2 | 836 B | 点按动作 | 配合 `VideoPP.mod`，点按循环切换目标档位 `PP10 → PP9 → PP8` |
| **`VModeFHD30OS.mod`** | `FHD OS v12` | v12 | 3.3 KB | 开机自启 + 开关 | 1080p 30p 改为 5K 超采（APS-C 4K 超采），画质更清晰锐利 |
| **`FHD422.mod`** | `FHD 10b 4:2:2` | v1.0 | 4.7 KB | 开机自启 + 子菜单 | 1080p 50M 升级为真 10-bit 4:2:2（约 96 Mbps），默认开启（`Raw UYVY` + `Stock` GOP），支持机内直接回放，切 4K 不影响 |
| **`SteadyRec.mod`** | *(无菜单)* | v1.1 | 5.8 KB | 无菜单自启 | 开始录像自动关闭机身防抖，停录自动恢复（原本手动关闭则不干预） |
| **`RecFrame.mod`** | *(无菜单)* | v4.2 | 9.3 KB | 无菜单自启 | 录像时屏幕四周显示实心红框提示，停止/进菜单自动隐藏 |

### 二、魔改上游插件（`release-2026-12-28/mods/modded/`）

| 插件 | 基于上游版本 | 差异字节 | `flags` 变更 | 魔改内容说明 |
| :--- | :--- | ---: | :---: | :--- |
| **`MenuTouchFull.mod`** | `v0.5.1` / `v1.0` (`v3.5.4`) | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |
| **`SoftSkinMenu.mod`** | `v1.0` 可选包 | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |

> 注：早期基于 `v0.5.1` 魔改的 `ShutterSound.mod`、`LookPicker.mod`、`ScreenCal.mod` 已因上游 GitHub 更新至 `v1.0` 而移除，请直接使用上游 `v1.0` 原版。

### 三、`FHD422.mod`（10-bit 4:2:2）推荐使用说明

在 `MENU → Mods → FHD 10b 4:2:2 >` 中按以下推荐配置即可：

- **推荐组合**：配合 **`FHD OS v12`（`ON`）** 一起开启，拍 1080p 30p 50M 时可同时获得超采锐度与 10-bit 4:2:2（约 96 Mbps），**α7C 实测支持直接机内回放**，切回 `XAVC S 4K` 自动恢复原厂 8-bit 4:2:0 零绿屏。
- **`Path`（数据路径）**：
  - **`Z90 DPCM`（推荐）**：日常、调色、S-Log3 首选。沿用索尼 PXW-Z90 原生路径并保留机内时域降噪，同码率下暗部色块更轻、过渡更稳。
  - **`Raw UYVY`（默认项）**：绕过机内降噪，适合低 ISO 顺光、想保留原始微颗粒的场景。
- **`GOP`（帧组结构）**：
  - **`Stock`（推荐 / 默认）**：保留原厂 B 帧，压缩效率最高、最抗断层。
  - **`Short no-B`**：无 B 帧短 GOP，时间线拖动更流畅、大动态运动更利落。
  - **`Short`**：保留 B 帧短 GOP，折中方案。
- **曲线与曝光**：大后期推荐 `HLG2` / `HLG3` 或 `Cine2` / `Cine4`；拍 **S-Log3** 建议向右曝光 **`+1.3 ~ +2.0 EV`**（高光不过曝）、色彩空间选 `S-Gamut3.Cine`、手动设准白平衡，以最大化发挥有效色阶（注：ISP 源头为 8-bit 4:2:2，经 IMOLA 真 10-bit 4:2:2 编码与翻倍码率输出，与 PXW-Z90 1080p 10-bit 4:2:2 架构一致）。

---

## 快速安装与使用

详细步骤与安全红线见 [`DEPLOY_FOR_AGENT.md`](DEPLOY_FOR_AGENT.md)。

### 1. 前置条件
1. 相机为 **Sony ILCE-7C FW 2.00**。
2. 已按上游 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) 安装 **`v1.0` SD-Boot** 机身引导壳（确保蓝牙开启）。

### 2. 部署插件
将所需 `.mod` 文件复制到插件 SD 卡根目录的 `mods/` 文件夹下（`core.bin` 插件总数上限为 16 个）：

```text
SD:/mods/
├── VideoPP.mod
├── VideoPPSlot.mod
├── VModeFHD30OS.mod
├── FHD422.mod
├── SteadyRec.mod
├── RecFrame.mod
├── MenuTouchFull.mod
└── ...（其他上游 v1.0 核心插件）
```

拔电池静置 30 秒后冷启动相机，按 `MENU` 进入第 7 页 **`Mods`** 即可看到并开关对应插件。

### 3. 可选只读配置文件（放在 SD 卡根目录）
- **`SD:/PPREC.CFG`**（`VideoPP.mod` 开机默认值）：
  ```text
  pp=10 enable=1
  ```
  支持 `pp=10` / `pp=9` / `pp=8`、`enable=1` / `enable=0`。
- **`SD:/RECFRAME.CFG`**（`RecFrame.mod` 视觉微调）：
  ```text
  thick=6 alpha=255 tint=0 demo=0
  ```

### 4. 一键禁用 / 回滚
- **临时跳过所有插件**：在 SD 卡根目录创建空文件 `A7C_OFF` 后冷重启。
- **卸载单个插件**：删除 `SD:/mods/<插件名>.mod` 后冷重启。

---

## 仓库目录结构

```text
sony-a7c-custom-mods/
├── README.md                    # 项目总览与快速安装（本文件）
├── DEPLOY_FOR_AGENT.md          # AI Agent 安全部署指南
└── release-2026-12-28/          # 最新整合发布包 + SHA-256 清单
    ├── MANIFEST.sha256
    ├── RELEASE_NOTES_2026-12-28.md
    └── mods/
        ├── custom/              # 6 个自制主力插件
        └── modded/              # 2 个魔改上游插件
```

---

## 致谢

衷心感谢每一位推动项目演进的社区开发者与上游开源先驱：

- **[@waisiwei17](https://github.com/waisiwei17)** & [`sony-a7c-open-plugin`](https://github.com/waisiwei17/sony-a7c-open-plugin) — `v0.5.1` / `v1.0` SD-Boot 引导框架与核心插件生态
- **jerry（[@jbera123](https://github.com/jbera123)）** — 核心 `zvc_fl4.ko`、`OpenGate32.mod` 与 `10-bit 4:2:2` 参考方案（`FHD422.mod`）
- **[`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators)** — `qemu-a7c` 离线模拟器

> **合规提示**：本项目仅用于个人学习、研究与非商业交流，严禁收费代装、淘宝/闲鱼/付费群倒卖或去署名再分发。使用前请做好备份并自行承担风险。`Sony` / `α7C` / `ILCE-7C` 为 Sony Corporation 注册商标，本项目与索尼公司无关。
