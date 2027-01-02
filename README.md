# Sony α7C (ILCE-7C FW 2.00) 自制与魔改插件合集

[![Target](https://img.shields.io/badge/Camera-Sony%20%CE%B17C%20(ILCE--7C)-black)](#)
[![Firmware](https://img.shields.io/badge/Firmware-Ver.%202.00%20Only-blue)](#)
[![Release](https://img.shields.io/badge/Release-2027--01--02-brightgreen)](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)
[![Safety](https://img.shields.io/badge/Mode-Pure%20RAM%20SMOD%20v2-orange)](#)
[![License](https://img.shields.io/badge/License-PolyForm%20NC%201.0.0-64748B)](LICENSE)

> **🔥 最新更新（2027-01-02）**：
> - **`HevcRec.mod`（v0.23 · H.265/HEVC 视频录制）**：新增纯 **8-bit 4:2:0 H.265 (`hvc1`)** 录制，支持 **4K（60M/100M）** 与 **1080p 60p/50p**（内置多档省码率），**默认关闭**，需要时在 `MENU → Mods` 手动开启。注意：相机无 H.265 硬件解码器，机内仅可看缩略图，回放请在手机/电脑上进行。
> - **`HDFilter.mod`（新功能 · 机内高光柔光滤镜）**：拍完 JPG 自动在机内叠加类似黑柔（Black Pro-Mist）的高光扩散柔光效果，无需后期！在 `MENU → Mods` 中开启，内置二级菜单可调 **强度（1 弱 / 2 中 / 3 强）** 和 **画质（Q92 / Q95 / Q97 / Q99 极清）**，4 核并行加速（实拍 `Q99` 约 `13.9 秒/张`，`Q92` 约 `11.3 秒/张`）。默认关闭，需要时在菜单手动开启。
>
> **历史更新（2026-12-30）**：
> - **`VModeFHD30OS.mod`（v12.2）**：**修复切到 1080p 60p/50p 卡死的问题**！现在严格只对 1080p 30p（PAL 25p）开启超采，原厂 60p/50p/24p/4K 完全不受影响；菜单名改为 `1080p 30帧 5K超采`。
> - **`VideoPP.mod`（v2.0 精简版）**：子菜单精简为只选 `目标PP（PP10/PP9/PP8）`，视频/录像期间自动暂停滤镜、退出自动恢复；旧版 `VideoPPSlot.mod` 已正式移除（**只需装 `VideoPP.mod` 一个**，省 1 个插件槽位）。
> - **`FHD422.mod`（v1.1）**：NTSC / PAL 全制式通用，增加防冲突保护。
> - **`SteadyRec.mod`（v1.2）**：按 `MENU` 自动开启，优化稳定性；小提示：录像中途突然断电会导致防抖留在关闭状态，需要回原厂菜单手动打开。

> **🤖 AI Agent 一句话刷入（永久通用，每次更新无需改词）**
>
> 请从 https://github.com/felixniun/sony-a7c-custom-mods 拉取最新 `main` 分支，阅读最新的 `DEPLOY_FOR_AGENT.md` 和 `MANIFEST.sha256`，先列出当前全部可选插件清单让我勾选，再按指南校验 SHA-256 与 16 个上限后安全部署到 Sony α7C（FW 2.00）SD 卡。

基于 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin)（**`v1.0` / `v1.2.0` SD-Boot**）制作的 **Sony α7C（`ILCE-7C`）FW 2.00** 开源 `SMOD v2` 增量插件仓库：

- **6 个自制主力插件**（含 **`HDFilter` 机内高光柔光**、**`1080p 30帧 5K超采`**、**`FHD422` 10-bit 4:2:2**、**`VideoPP` 自动 PP** 等）
- **1 个本地 `AUTO_ON` 开关脚本**（[`tools/enable_mod_auto_on.py`](tools/enable_mod_auto_on.py)，用于在您自行下载的上游 `.mod` 上本地开启开机自启）

> **安全声明**：所有插件均为**纯内存 `SMOD v2` 模块**，**不刷写固件 / eMMC、不写入 `Backup.bin`**。拔电池冷重启或移除 `SD:/mods/` 下对应 `.mod` 文件即可 100% 恢复原厂状态。  
> 仅适用于 **Sony ILCE-7C 固件 Ver. 2.00**（`/version.txt == 39119_05.2021111501`），切勿在 FW 2.03 或其他机型上使用。

---

## 最新整合发布

所有最新 `.mod` 产物与 SHA-256 校验清单位于 [`release-2026-12-28/`](release-2026-12-28/)：

- 校验文件：[`release-2026-12-28/MANIFEST.sha256`](release-2026-12-28/MANIFEST.sha256)
- 发布说明：[`release-2026-12-28/RELEASE_NOTES_2026-12-28.md`](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)

### 一、自制主力插件（`release-2026-12-28/mods/custom/`）

| 插件 | 菜单名 | 版本 | 大小 | 启动方式 | 功能简介 |
| :--- | :--- | :---: | ---: | :---: | :--- |
| **`HevcRec.mod`** | `H265 Video v0.23` | v0.23 | 18.5 KB | 默认关闭 + 子菜单 | 纯 8-bit 4:2:0 H.265 录制，支持 4K + 1080p60/50 与多档省码率；机内看缩略图（回放需导出） |
| **`HDFilter.mod`** | `HDF` | 最新 | 51.6 KB | 默认关闭 + 子菜单 | 拍完 JPG 自动在机内叠加黑柔风格高光柔光效果，4 核并行加速；可调 `强度 (弱/中/强)` 与 `画质 (Q92/95/97/99)` |
| **`VideoPP.mod`** | `视频自动PP` | v2.0 | 7.0 KB | 按 MENU 自启 + 子菜单 | 已合并 `VideoPPSlot`（**只需装这一个**），切视频档或录像自动开 PP 并暂停滤镜，子菜单直接切换 `PP10/9/8` |
| **`VModeFHD30OS.mod`** | `1080p 30帧 5K超采` | v12.2 | 2.2 KB | 按 MENU 自启 + 开关 | 只对 1080p 30p/25p 开启超采（**修复 60p/50p 卡死**），NTSC/PAL 通用，画质更清晰锐利 |
| **`FHD422.mod`** | `1080p 10b 422` | v1.1 | 3.4 KB | 按 MENU 自启 + 子菜单 | 1080p 50M 升级为真 10-bit 4:2:2（约 96 Mbps），NTSC/PAL 通用，支持机内直接回放，切 4K 不影响 |
| **`SteadyRec.mod`** | `录影自动关防抖` | v1.2 | 3.4 KB | 按 MENU 自启 + 开关 | 开始录像自动关闭防抖、停录恢复；录像中途断电防抖会留在关，建议按需开启 |
| **`RecFrame.mod`** | *(无菜单)* | v4.2 | 9.3 KB | 无菜单自启 | 录像时屏幕四周显示实心红框提示，停止/进菜单自动隐藏 |

### 二、`HDFilter.mod`（机内高光柔光滤镜）使用说明

在 **`MENU → Mods`** 中开启即可对新拍的 JPG 自动叠加黑柔风格高光扩散效果，默认关闭，需要时手动开启即可：

- **强度**：`1 弱` / **`2 中`（默认）** / `3 强`
- **画质**：`Q92 标准` / `Q95 高清` / `Q97 超清` / **`Q99 极清`（默认）**
- **耗时参考**（α7C 6000×4000 实拍）：默认 `Q99` 约 **13.9 秒/张**（文件约 10.6 MB，细节极清）；想要更快速出片可在子菜单切到 `Q92`，约 **11.3 秒/张**。

### 三、为上游插件本地开启开机自启（`tools/enable_mod_auto_on.py`）

为遵守上游 `NOTICE` 中“不得未经书面许可二次再分发未开源预编译二进制产物”的条款，本仓库**已移除**此前直接分发的 `MenuTouchFull.mod` 与 `SoftSkinMenu.mod` 预编译副本。

如果您想让自行从上游仓库下载的 `MenuTouchFull.mod` 或 `SoftSkinMenu.mod` **开机自启**，只需在本地运行：

```bash
python3 tools/enable_mod_auto_on.py <SD或本地路径>/MenuTouchFull.mod
python3 tools/enable_mod_auto_on.py <SD或本地路径>/SoftSkinMenu.mod
```

该脚本仅在本地修改 `SMOD v2` 文件头偏移 `0x08` 处的 `flags` 字段，置位 `AUTO_ON`（`0x08`，例如 `0x04 → 0x0c`），不改动任何代码段或重定位表；加 `--disable` 可恢复默认关闭，加 `--dry-run` 可预览改动。

### 四、`FHD422.mod`（10-bit 4:2:2）推荐使用说明

插件**开机默认开启**，切到 **`XAVC S HD` 50M** 档位即可直接开拍（支持机内回放，切回 4K 自动恢复原厂模式）。如需调整，进入 `MENU → Mods → FHD 10b 4:2:2 >`：

- **推荐搭配**：同时开启 **`FHD OS v12`**，拍 1080p 30p 50M 兼顾超采清晰度与后期调色空间。
- **`Path`（画质模式）**：
  - **`Z90 DPCM`（推荐）**：日常、暗光、调色、S-Log3 首选，暗部更干净、过渡更柔和。
  - **`Raw UYVY`（默认项）**：适合光线充足、低 ISO 场景，画面更原始。
- **`GOP`（流畅度/压缩）**：
  - **`Stock`（推荐 / 默认）**：画质最稳、抗断层最好。
  - **`Short no-B`**：剪辑拖动更流畅，适合大动态运动拍摄。
  - **`Short`**：画质与流畅度折中。
- **拍摄建议**：调色首选 **`HLG2` / `HLG3`** 或 **`Cine2` / `Cine4`**；拍 **S-Log3** 建议向右曝光 **`+1.3 ~ +2.0 EV`**（高光不过曝）、色彩空间选 **`S-Gamut3.Cine`**、手动设准白平衡。

![FHD422 实拍素材达芬奇属性示例：1920x1080 29.97fps H.264 High 4:2:2 L5.1 Linear PCM](assets/fhd422-sample.jpg)

#### `FHD OS v12` 原生 1080p vs 超采 1080p vs 原生 4K 放大对比

同机位等比例放大瓶身标签区域对比（左：原厂原生 1080p；中：开启 `FHD OS v12` 超采 1080p；右：原生 4K 参考）：

![原生 1080p、FHD OS v12 超采 1080p 与原生 4K 放大对比](assets/fhd-os-compare.jpg)

---

## 快速安装与使用

详细步骤与安全红线见 [`DEPLOY_FOR_AGENT.md`](DEPLOY_FOR_AGENT.md)。

### 1. 前置条件
1. 相机为 **Sony ILCE-7C FW 2.00**。
2. 已按上游 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) 安装 **`v1.0` 或 `v1.2.0` SD-Boot** 机身引导壳（确保蓝牙开启）。若已升级至上游 `v1.2.0`，请注意其默认预装的 `RecTally.mod` 与本仓库 `RecFrame.mod` 功能同类，建议二选一。

### 2. 部署插件
将所需 `.mod` 文件复制到插件 SD 卡根目录的 `mods/` 文件夹下（`core.bin` 插件总数上限为 16 个）：

```text
SD:/mods/
├── HevcRec.mod                  # H.265/HEVC 录制（默认关闭）
├── HDFilter.mod                 # 机内高光柔光滤镜（默认关闭）
├── VideoPP.mod
├── VModeFHD30OS.mod
├── FHD422.mod
├── SteadyRec.mod
├── RecFrame.mod
├── MenuTouchFull.mod            # 上游原版（可选本地脚本开启自启）
└── ...（其他上游 v1.0 / v1.2.0 核心插件）
```

拔电池静置 30 秒后冷启动相机，按 `MENU` 进入第 7 页 **`Mods`** 即可看到并开关对应插件。

> **⚠️ 正确开机顺序（使用 `VModeFHD30OS.mod` / `FHD422.mod` 必看）**：
> - **在拍照档（P/A/S/M）下开机 → 按一次 `MENU` 自动激活 → 之后随意切视频档录像或来回切换**，一直生效到拔电池冷重启。
> - 如需中途在菜单里手动关闭这两个插件，同样先切回拍照档再点关即可干净还原。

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

## 从源码构建

全部 7 个自制主力插件的完整 C 源码均位于 [`src/`](src/)（使用 `clang` + `ld.lld` 编译为 Cortex-A5 Thumb-2 软浮点 `SMOD v2` 模块，零依赖本机路径，构建产物输出至 `build/`）：

```bash
python3 src/build_fhd30os.py    # VModeFHD30OS.mod (FHD OS v12 5K/4K 超采 + 非对称滤波)
python3 src/build_fhd422.py     # FHD422.mod       (1080p 10-bit 4:2:2)
python3 src/build_video_pp.py   # VideoPP.mod + VideoPPSlot.mod
python3 src/build_steady_rec.py # SteadyRec.mod
python3 src/build_rec_frame.py  # RecFrame.mod
python3 src/build_hevc_rec.py   # HevcRec.mod      (8-bit 4:2:0 H.265)
cd src/hdfilter && bash build.sh && python3 verify_mod.py  # HDFilter.mod
```

> `src/smod/` 中的 `pack_smod.py` 与 `mod_v2.ld` 衍生自 `ivica00/bionz-x-research`（MIT License，见 [`src/smod/LICENSE_MIT.txt`](src/smod/LICENSE_MIT.txt)）。

---

## 仓库目录结构

```text
sony-a7c-custom-mods/
├── LICENSE                      # PolyForm Noncommercial 1.0.0 许可原文
├── NOTICE                       # 非商业用途与强制署名声明（含上游 Required Notice）
├── THIRD_PARTY_NOTICES.md       # 第三方与上游致谢及再分发边界
├── README.md                    # 项目总览与快速安装（本文件）
├── DEPLOY_FOR_AGENT.md          # AI Agent 安全部署指南
├── src/                         # 自制插件 C 源码与独立构建脚本
│   ├── vmode_fhd30os.c          # 1080p 30帧 5K超采（v12.2）源码
│   ├── fhd422.c                 # FHD 10-bit 4:2:2 源码
│   ├── video_pp.c / video_pp_slot.c / video_pp_common.h
│   ├── steady_rec.c
│   ├── rec_frame.c
│   ├── build_*.py               # 零硬编码路径构建脚本（输出到 build/）
│   ├── hdfilter/                # HDFilter 机内高光柔光滤镜完整源码与构建脚本
│   └── smod/                    # MIT SMOD v2 打包器与链接脚本
├── tools/
│   └── enable_mod_auto_on.py    # 本地开启/关闭 SMOD v2 AUTO_ON 位的零依赖脚本
└── release-2026-12-28/          # 最新自制插件发布包 + SHA-256 清单
    ├── MANIFEST.sha256
    ├── RELEASE_NOTES_2026-12-28.md
    └── mods/
        └── custom/              # 6 个自制主力插件（含 HDFilter.mod）
```

---

## 交流联系

- 🌏：`iankage`

---

## 致谢

衷心感谢每一位推动项目演进的社区开发者与上游开源先驱：

- **[@waisiwei17](https://github.com/waisiwei17)** & [`sony-a7c-open-plugin`](https://github.com/waisiwei17/sony-a7c-open-plugin) — `v0.5.1` / `v1.0` SD-Boot 引导框架与核心插件生态
- **jerry（[@jbera123](https://github.com/jbera123)）** — 核心 `zvc_fl4.ko`、`OpenGate32.mod` 与 `10-bit 4:2:2` 参考方案（`FHD422.mod`）
- **[`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators)** — `qemu-a7c` 离线模拟器

> **合规提示**：本项目依据 [`LICENSE`](LICENSE)（**PolyForm Noncommercial 1.0.0**）与 [`NOTICE`](NOTICE) 发布，仅用于个人学习、研究与非商业交流，**严禁收费代装、淘宝/闲鱼/付费群倒卖或去署名再分发**。完整上游致谢与许可边界见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。使用前请做好备份并自行承担风险。`Sony` / `α7C` / `ILCE-7C` 为 Sony Corporation 注册商标，本项目与索尼公司无关。
