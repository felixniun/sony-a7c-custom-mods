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
| **`SteadyRec.mod`** | *(无菜单)* | v1.1 | 5.8 KB | 无菜单自启 | 开始录像自动关闭机身防抖，停录自动恢复（原本手动关闭则不干预） |
| **`RecFrame.mod`** | *(无菜单)* | v4.2 | 9.3 KB | 无菜单自启 | 录像时屏幕四周显示实心红框提示，停止/进菜单自动隐藏 |

### 二、魔改上游插件（`release-2026-12-28/mods/modded/`）

| 插件 | 基于上游版本 | 差异字节 | `flags` 变更 | 魔改内容说明 |
| :--- | :--- | ---: | :---: | :--- |
| **`MenuTouchFull.mod`** | `v0.5.1` / `v1.0` (`v3.5.4`) | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |
| **`SoftSkinMenu.mod`** | `v1.0` 可选包 | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** |

> 注：早期基于 `v0.5.1` 魔改的 `ShutterSound.mod`、`LookPicker.mod`、`ScreenCal.mod` 已因上游 GitHub 更新至 `v1.0` 而移除，请直接使用上游 `v1.0` 原版。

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
        └── modded/              # 2 个魔改上游插件
```

---

## 研究笔记 · Cine10b 的 1080p 10-bit 4:2:2 实测

**同样用 Cine10b 的 Full 阶段，选 50M 录出了 10-bit 4:2:2，选 100M 仍是 8-bit。** 成功的两段录像来自初代 α7C（ILCE-7C，FW 2.00），设置为 XAVC S HD、1920×1080、24p（约 23.976 帧/秒）。以下只分享独立实验的方法与教训，发行包不含 Cine10b。

<details>
<summary>展开查看七段录像对照、分阶段验证方法和容易误判的结果</summary>

### 为什么先查录制档位

50M 和 100M 会选中不同的编码配置。我们在 HD 50M 对应的五组参数和配套通道上做实验，前四段却一直用 100M 录制。改回 50M 后，实测码率反而接近 100 Mb/s。只看码率，很容易把前两段失败样片也判成成功。

| 历史片号 | 菜单档位 | 实验阶段 | 原片视频流 |
| --- | --- | --- | --- |
| C0317、C0318 | 100M | Rows+Path | 8-bit 4:2:0，约 95 Mb/s |
| C0319 | 100M | Full | 8-bit 4:2:0 |
| C0320 | 100M | Full+AIC | 8-bit 4:2:0 |
| **C0321、C0322** | **50M** | **Full** | **10-bit 4:2:2，约 95–97 Mb/s** |
| C0323 | 50M | Check only（恢复后对照） | 8-bit 4:2:0，约 46 Mb/s |

结果取自 2026-12-07 当天的原片分析记录。成功样片为 1920×1080 逐行、H.264 High 4:2:2 Level 5.1，解码正常，未见条纹。C0319 对比 C0321、C0322 可以看出档位的影响。C0323 则给出了同一 50M 档的恢复对照。这些原片能回答编码格式问题。手持拍摄的构图不同，无法据此判断锐度是否提高。

### 如何拆分实验

1. **先建立对照。** 在本机固件上独立核对编码配置、通道和模式表。同代机型只提供结构线索，不沿用地址。实验限于 RAM，先核对目标与原值，异常即停。后续离线版本已移除早期调试用的大范围内存扫描。上表只记录原始实验。
2. **把改动按层分开。** `Rows` 为 HD 50M 选择 High 4:2:2 10-bit 配置，配合相应通道和 100M 级码率参数。`Rows+Path` 再处理色度、宽度和读出路径。`Full` 再调整模式表中的六个条目。要找出最少改动，需在同一 50M 档逐层对照。不能用 100M 的失败排除前两层。
3. **区分通道选择和实际输入。** 通道选择还取决于流类型、编码帧率、扫描方式、质量档和尺寸。仅查静态调用关系容易漏掉按编号分派的请求。后续 `Swap` 实验在模拟器里重放通道选择，验证了请求能选中 4:2:2 配置，仍无法确认实际输入精度。两段成功录像均未用到额外的 AIC 参数或 `Swap`。
4. **把恢复也当成一次测试。** 初次进入 `Check only` 时检查原始状态。从生效阶段返回该项时还要恢复原值。菜单显示关闭后仍要核对恢复结果，并用同档位原片确认输出回到了基线。若状态不明或恢复失败，停止测试。
5. **明确仿真能回答什么。** 这次 QEMU 环境无法模拟完整的传感器和编码器。两次尝试都没有真正开始录像。离线可验证状态检查、失败回退和通道选择，最终的格式和画面必须用实拍原片复核。

### 在电脑上复核原片

对实验片和恢复对照片分别执行下面两条命令。将 `clip.MP4` 换成未转码的相机原片。第一条读取视频流，第二条完整解码并在错误时退出，不生成新视频。

```sh
ffprobe -v error -select_streams v:0 \
  -show_entries stream=codec_name,profile,level,pix_fmt,bits_per_raw_sample,width,height,field_order,avg_frame_rate,bit_rate \
  -of default=noprint_wrappers=1 "clip.MP4"
ffmpeg -nostdin -v error -xerror -i "clip.MP4" -map 0:v:0 -f null -
```

- **判读格式。** 成功样片为 `profile=High 4:2:2`、`level=51`、`pix_fmt=yuv422p10le`、`avg_frame_rate=24000/1001`。原厂对照为 `High`、`yuv420p`。部分文件缺少位深或码率字段，不能只看单个字段。100M 素材的 XML 曾出现 `AVC_3840_2160`，据此推断 4K 读出是误判。
- **判读画面。** 再看每段的开头、中间和结尾，检查左右两半、边缘、接缝、条纹和运动连续性。平均帧率与正常解码无法排除重复帧。需要比较细节时，固定机位、焦距、对焦、曝光、防抖和画面配置，按“原厂 → 单项实验 → 恢复”拍同一场景，并保留原片和配套 XML。
- **分清文件位深与输入精度。** C0321 有一帧解出了 1,019 个不同的亮度值。后来的电脑对照实验把只有 220 个亮度值（16–235）的 8-bit 亮度样本扩展到 10-bit 并左移两位，低两位全为零。无损往返仍有 220 个值，用 x264 进行有损编码（约 98 Mb/s）后，首帧也解出了 1,019 个值。仅数解码后的灰阶，无法判断编码前是否保留了原生 10-bit 精度。
- **分开验证超采样。** Cine10b 同时改变码率、位深和色度采样。即使相同输入，压缩差异也会改变细节。研究 FHD OS 时，先固定编码条件和机位，测量视场变化，再比较共同画面里的细线、混叠和摩尔纹。现有录像无法证明超采样或原生 4:2:2 输入。其他帧率、4K 和长时间录制仍待单独验证。

记录来自 [Jerry](https://github.com/jbera123) 的 Cine10b 独立实验和后续编码对照。思路参考 [Cine422](https://github.com/AlphaPrism-dev/prism-research/tree/main/mods/cine422)、[A6400-Extra-Menu](https://github.com/PCIEARIA/A6400-Extra-Menu/blob/main/v5-tab7/mods/cine422.c) 及 [ZVE10-Plugin](https://github.com/nolan2628/ZVE10-Plugin)。插件框架来自 [Sony a7C Open Plugin Project](https://github.com/waisiwei17/sony-a7c-open-plugin)。

> Required Notice: Copyright (c) 2026 Sony a7C (ILCE-7C) Open Plugin Project Contributors (https://github.com/waisiwei17/sony-a7c-open-plugin).
>
> Required Notice: Source repository https://github.com/waisiwei17/sony-a7c-open-plugin MUST be explicitly credited whenever any part of this project (source code, reverse-engineering offsets, architecture findings, UI designs, documentation, tools, or compiled binaries) is referenced, forked, adapted, or redistributed.

</details>

---

## 致谢

- [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) — `v0.5.1` / `v1.0` SD-Boot 引导框架与核心插件生态
- [AlphaPrism-dev/emulators](https://github.com/AlphaPrism-dev/emulators) — `qemu-a7c` 离线模拟器
- 本项目仅供学习与个人研究使用，使用前请做好备份并自行承担风险。
