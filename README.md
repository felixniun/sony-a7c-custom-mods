# Sony α7C (ILCE-7C FW 2.00) 自制与魔改插件合集

[![Target](https://img.shields.io/badge/Camera-Sony%20%CE%B17C%20(ILCE--7C)-black)](#)
[![Firmware](https://img.shields.io/badge/Firmware-Ver.%202.00%20Only-blue)](#)
[![Release](https://img.shields.io/badge/Release-2026--12--28-brightgreen)](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)
[![Safety](https://img.shields.io/badge/Mode-Pure%20RAM%20SMOD%20v2-orange)](#)

> **🤖 AI Agent 一句话刷入**
>
> 请克隆/下载 https://github.com/felixniun/sony-a7c-custom-mods 并阅读其中的 `DEPLOY_FOR_AGENT.md`，先让我勾选要安装的插件，再按步骤安全校验并部署到我的 Sony α7C（FW 2.00）SD 卡。

基于 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin)（**`v1.0` SD-Boot**）制作的 **Sony α7C（`ILCE-7C`）FW 2.00** 个人定制 `SMOD v2` 插件发行仓库（仅发布预编译 `.mod` 与部署文档，不含源码）：

- **5 个自制主力插件**
- **2 个魔改上游插件**（仅保留与上游 `v1.0` 同源的开机自启版）
- **3 个只读诊断探针 / 已结案实验插件**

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
| **`VideoPP.mod`** | `Auto PP` | v1.7 | 15.9 KB | 开机自启 + 开关 | 标准视频档（含冷开机视频档）及拍照 / `S&Q` / `MR` 直按红点录像时，自动开启目标 PP（默认 `PP10 HLG`）并无损绕过 `LookPicker` LUT；离开/停录自动还原；同步原生 `PP10/9/8` 屏幕图标；零写 `Backup.bin` |
| **`VideoPPSlot.mod`** | `Auto PP Slot` | v1.2 | 836 B | 点按动作 | 配合 `VideoPP.mod` 点按循环切换目标档位 `PP10 → PP9 → PP8 → PP10`，右侧 `FSL1` 实时显示当前档位 |
| **`VModeFHD30OS.mod`** | `FHD OS v12` | v12 | 3.3 KB | 开机自启 + 开关 | 解锁 1080p 30p 全幅 5K 超采 + APS-C 30/24p 4K 超采，并调优 `RCH/RCV` 非对称硬件滤波（`Y_H=-34 / Y_V=-7 / C=0`），真机 MTF 横竖均衡接近 4K 缩图 |
| **`SteadyRec.mod`** | *(无菜单)* | v1.1 | 5.8 KB | 无菜单自启 | 开始录制自动关闭机身防抖、停录自动恢复（若录制前已手动关闭则不干预）；v1.1 修复异步回显误清零导致停录不恢复的 Bug |
| **`RecFrame.mod`** | *(无菜单)* | v4.2 | 9.3 KB | 无菜单自启 | 录制实心红框叠加层（`6 px` 四角闭合，挂钩 `libMWF.so + 0x043b18`，不与 `ShutterSound` 冲突） |

### 二、魔改上游插件（`release-2026-12-28/mods/modded/`）

| 插件 | 基于上游版本 | 差异字节 | `flags` 变更 | 魔改内容说明 |
| :--- | :--- | ---: | :---: | :--- |
| **`MenuTouchFull.mod`** | `v0.5.1` / `v1.0` (`v3.5.4`) | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |
| **`SoftSkinMenu.mod`** | `v1.0` 可选包 | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |

> 注：早期基于 `v0.5.1` 魔改的 `ShutterSound.mod`、`LookPicker.mod`、`ScreenCal.mod` 已因上游 GitHub 更新至 `v1.0` 而移除，请直接使用上游 `v1.0` 原版。

### 三、诊断探针与已结案实验（`release-2026-12-28/mods/custom-tools/`）

默认**不要**拷入日常拍摄卡：

- **`VModeProbe.mod`**（2.8 KB，纯只读）：FW 2.00 视频管线签字校验探针。
- **`VModeDiag.mod`**（3.7 KB，纯只读）：运行态 AE 阈值 / `MCONV` / 传感器时序观测探针。
- **`VMode4K30FF.mod`**（2.5 KB，`v6.8p` 探针）：已通过硬件实验证实 BIONZ X DFE 在 6000px 宽度下 `d3≤696` 触及物理硅片上限，**全画幅无裁切 4K 30p 不可行并结案**。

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
        ├── custom/              # 5 个自制主力插件
        ├── modded/              # 2 个魔改上游插件
        └── custom-tools/        # 2 个只读探针 + 1 个已结案实验插件
```

---

## 致谢

- [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) — `v0.5.1` / `v1.0` SD-Boot 引导框架与核心插件生态
- [AlphaPrism-dev/emulators](https://github.com/AlphaPrism-dev/emulators) — `qemu-a7c` 离线模拟器
- 本项目仅供学习与个人研究使用，使用前请做好备份并自行承担风险。
