# Sony α7C (ILCE-7C FW 2.00) 自制与魔改插件合集

**中文** | [English](README.en.md)

[![Target](https://img.shields.io/badge/Camera-Sony%20%CE%B17C%20(ILCE--7C)-black)](#)
[![Firmware](https://img.shields.io/badge/Firmware-Ver.%202.00%20Only-blue)](#)
[![License](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-lightgrey)](LICENSE)
[![Mode](https://img.shields.io/badge/Mode-Pure%20RAM%20SMOD%20v2-orange)](#)

基于 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin)（`v1.0` SD-Boot）开发的 **Sony α7C（`ILCE-7C`）固件 Ver. 2.00** 个人定制 `SMOD v2` 插件仓库。

> **🤖 AI Agent 一句话刷入**
>
> 请从 https://github.com/felixniun/sony-a7c-custom-mods 拉取最新 `main` 分支，阅读最新的 `DEPLOY_FOR_AGENT.md` 和 `MANIFEST.sha256`，先列出当前全部可选插件清单让我勾选，再按指南校验 SHA-256 与 16 个上限后安全部署到 Sony α7C（FW 2.00）SD 卡。

---

## 一、功能列表

### 自制主力插件

| 插件 | 菜单名 | 版本 | 大小 | 启动 / 触发方式 | 功能说明 | 详细说明文档 |
| :--- | :--- | :---: | :---: | :--- | :--- | :---: |
| **`HevcRec.mod`** | `H265 Video v0.23` | v0.23 | 18.5 KB | 默认关闭（在 `MENU → Mods` 手动开启） | 纯 8-bit 4:2:0 H.265/HEVC (`hvc1`) 录制，支持 4K（60M/100M）与 1080p 60p/50p；机内无 H.265 硬解，HEVC 素材仅可看缩略图 | [HevcRec.md](docs/manuals/HevcRec.md) |
| **`HDFilter.mod`** | `HDF 高光柔光` | 最新 | 51.6 KB | 默认关闭（在 `MENU → Mods` 手动开启） | 拍摄 JPG 后机内 4 核并行叠加黑柔风格高光柔光；二级菜单可调 `强度 (弱/中/强)` 与 `画质 (Q92/Q95/Q97/Q99)` | [HDFilter.md](docs/manuals/HDFilter.md) |
| **`VideoPP.mod`** | `视频自动PP` | v2.0 | 7.0 KB | 按 `MENU` 自启（`AUTO_ON` + 二级菜单） | 已合并原 `VideoPPSlot` 为单模块，仅保留 `目标PP (PP10/PP9/PP8)`，录像期间固定自动暂停 `LookPicker` LUT、退出自动恢复 | [VideoPP.md](docs/manuals/VideoPP.md) |
| **`VModeFHD30OS.mod`** | `1080p 30帧 5K超采` | v12.2 | 2.2 KB | 按 `MENU` 自启（`AUTO_ON` + 开关） | 仅针对 NTSC 30p / PAL 25p 启用超采（FF 5K/6K、APS-C 4K 超采），已移除会导致 60p/50p 卡死的分支；NTSC/PAL 通用 | [FHD30OS.md](docs/manuals/FHD30OS.md) |
| **`FHD422.mod`** | `1080p 10b 422` | v1.1 | 3.4 KB | 按 `MENU` 自启（`AUTO_ON` + 二级菜单） | 叠加 1080p 50M `High 4:2:2` 10-bit（~96 Mbps），支持 `Raw UYVY` / `Z90 DPCM` 与 `GOP` 切换；NTSC/PAL 通用，含 `OpenGate32` 互斥校验 | [FHD422.md](docs/manuals/FHD422.md) |
| **`SteadyRec.mod`** | `录影自动关防抖` | v1.2 | 3.4 KB | 按 `MENU` 自启（`AUTO_ON` + 开关） | 录影自动关闭防抖、停录恢复；已移除 `SYS_NANOSLEEP` 并精简为 2 个 GOT 槽；⚠️ 见下方 `Backup.bin` 说明 | [SteadyRec.md](docs/manuals/SteadyRec.md) |
| **`RecFrame.mod`** | *(无菜单)* | v4.2 | 9.3 KB | 无菜单自启 | 录制实心红框叠加层（`6 px` 四角闭合，可通过 `SD:/RECFRAME.CFG` 调整） | [RecFrame.md](docs/manuals/RecFrame.md) |

### 实拍效果对比

#### `FHD OS v12` 原生 1080p vs 超采 1080p vs 原生 4K 放大对比

同机位等比例放大瓶身标签区域对比（左：原厂原生 1080p；中：开启 `FHD OS v12` 超采 1080p；右：原生 4K 参考）：

![原生 1080p、FHD OS v12 超采 1080p 与原生 4K 放大对比](assets/fhd-os-compare.jpg)

#### `FHD422` 10-bit 4:2:2 实拍素材属性示例

![FHD422 实拍素材达芬奇属性示例：1920x1080 29.97fps H.264 High 4:2:2 L5.1 Linear PCM](assets/fhd422-sample.jpg)

### 上游插件开机自启（`AUTO_ON`）

本仓库不二次分发上游闭源预编译产物。如需为自行获取的上游 `SMOD v2` 插件（如 `MenuTouchFull.mod`、`SoftSkinMenu.mod`）开启开机自启，请使用本仓库提供的本地脚本 [`tools/enable_mod_auto_on.py`](tools/enable_mod_auto_on.py) 修改 `flags` 字段（`0x04 → 0x0c`），详见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。

---

## 二、安装步骤

### 1. 前置条件
1. 相机必须为 **Sony ILCE-7C，固件版本 Ver. 2.00**（`/version.txt == 39119_05.2021111501`）。
2. 已按上游 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) 完成 **`v1.0` SD-Boot** 引导安装。

### 2. 复制 `.mod` 文件到 SD 卡
将所需插件复制到 SD 卡根目录的 `mods/` 文件夹中（注意 `core.bin` 插件总数上限为 **16 个**，含上游插件）：

```text
SD:/
├── mods/
│   ├── HevcRec.mod
│   ├── HDFilter.mod
│   ├── VideoPP.mod         # 已合并原 VideoPPSlot
│   ├── VModeFHD30OS.mod
│   ├── FHD422.mod
│   ├── SteadyRec.mod
│   ├── RecFrame.mod
│   └── ...                 # 其他上游 v1.0 核心插件
├── PPREC.CFG               # 可选：VideoPP 默认配置文件
└── RECFRAME.CFG            # 可选：RecFrame 样式配置文件
```

> 参考发布包与校验文件位于 [`release-2026-12-28/`](release-2026-12-28/)（含 [`MANIFEST.sha256`](release-2026-12-28/MANIFEST.sha256) 与 [`RELEASE_NOTES_2026-12-28.md`](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)）。部署前请务必校验 SHA-256。

### 3. 相机端启动
1. 拔出电池静置约 30 秒，确保完全冷重启。
2. 将模式拨盘切至 **拍照档（P / A / S / M）** 后开机。
3. 按一次 `MENU` 进入第 7 页 **`Mods`**，即可看到插件列表并触发 `AUTO_ON` 插件激活。

---

## 三、使用与确认生效

### 拍照档激活守卫说明
`VModeFHD30OS.mod` 与 `FHD422.mod` 会热改 RTOS（`av-cam.bin`）中的视频管线指令/编码表，已内置 `MODE_PA` 拍照取景态安全守卫：
- **正确流程**：拍照档冷开机 → 按一次 `MENU` 触发激活 → 之后可自由切到视频档录像或在拍照/视频档之间切换，补丁在内存中持续生效直到拔电池冷重启。
- 如需手动关闭这两个插件，请先切回拍照档再在 `MENU → Mods` 中关闭。

### 确认生效方式
- **`MENU → Mods`**：查看各插件状态是否为 `ON`（需要手动开启的插件如 `HevcRec.mod`、`HDFilter.mod` 默认 `OFF`）。
- **状态/实拍核对**：
  - `VideoPP.mod`：切到视频档确认是否自动切换至目标 PP（默认 `PP10`），退回拍照档确认恢复。
  - `RecFrame.mod`：开始录制时屏幕四周出现红色实心框。
  - `HDFilter.mod`：拍摄 JPG 后约 11–14 秒处理完成，回放可见高光柔光效果。
  - `HevcRec.mod` / `FHD422.mod` / `VModeFHD30OS.mod`：按对应手册核对码率、采样格式（HEVC `hvc1` / 10-bit 4:2:2）与视角。

### 可选配置文件（放在 SD 卡根目录）
- **`SD:/PPREC.CFG`**（`VideoPP.mod`，修改 `目标PP` 会自动保存，删除即恢复默认 `PP10`）：
  ```text
  pp=10 enable=1
  ```
  支持 `pp=10` / `pp=9` / `pp=8`、`enable=1` / `enable=0`。
- **`SD:/RECFRAME.CFG`**（`RecFrame.mod`）：
  ```text
  thick=6 alpha=255 tint=0 demo=0
  ```

---

## 四、风险警告与恢复方法

> **⚠️ 刷机与内存热补丁存在风险，使用前请完整阅读以下说明：**

1. **仅限 ILCE-7C FW 2.00**：切勿在 FW 2.03 或其他索尼机型上运行本仓库任何 `.mod` 文件，否则可能导致死机、异常断电或未知故障。
2. **`SteadyRec.mod` 会写入 `/setting/Backup.bin`**：其余自制插件不刷写固件/eMMC、不修改 `/setting/Backup.bin`；但经 `libObj.so` 反汇编确认，`SteadyRec.mod` 在 `ModelMovieRec` 回调（`0x3100:0x7560`）中会写入 `/setting/Backup.bin`。**若在录影中途掉电，机内防抖会停留在 `OFF`，需在原厂菜单中手动重新开启。**
3. **HEVC 回放限制**：Sony α7C 无 H.265 硬件解码器，使用 `HevcRec.mod` 录制的 HEVC 视频在机内仅可查看缩略图，回放请在电脑/手机上进行。
4. **恢复原状的方法**：
   - **临时跳过所有插件**：在 SD 卡根目录创建空文件 `A7C_OFF`，拔电池冷重启。
   - **卸载单个插件**：删除 `SD:/mods/<插件名>.mod`，拔电池冷重启。
   - **彻底移除**：拔出插件 SD 卡或恢复原卡内容，冷重启即可。

---

## 五、致谢与引用

- [`waisiwei17/sony-a7c-open-plugin`](https://github.com/waisiwei17/sony-a7c-open-plugin) — 提供 SD-Boot 引导框架（`core.bin` / `a7c_bootd.elf`）与 `SMOD v2` 核心插件生态。
- [`jbera123/sony-a7c-jerry`](https://github.com/jbera123/sony-a7c-jerry)（Jerry / `@jbera123`）— 提供 α7C FW 2.00 `10-bit 4:2:2`、`zvc_fl4.ko` 与 `OpenGate32.mod` 参考与验证方案。
- [`PCIEARIA/A6400-Extra-Menu`](https://github.com/PCIEARIA/A6400-Extra-Menu) — `FHD422.mod` 参考其 14 字节自动联动 chroma guard 设计思路。
- [`ivica00/bionz-x-research`](https://github.com/ivica00/bionz-x-research) — `pack_smod.py` 与 `mod_v2.ld` 衍生自其 `SMOD` 打包工具链（MIT）。
- [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) — `qemu-a7c` 离线开发仿真环境。

完整第三方许可与署名说明见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) 与 [`NOTICE`](NOTICE)。

---

## 六、License

本项目原创插件代码、产物与文档采用 **[PolyForm Noncommercial License 1.0.0](LICENSE)** 发布（详见根目录 [`LICENSE`](LICENSE) 与 [`NOTICE`](NOTICE)）：

- 仅限个人学习、研究、摄影与非商业社区交流；
- **严禁任何商业用途**（包括收费代装、付费教程/网盘分发、电商平台出售或去署名重打包）；
- **未经作者书面许可，不得二次再分发本仓库的预编译 `.mod` 二进制产物**（请统一引导至本仓库 Releases 获取）；
- 转载或衍生时须保留仓库链接、`LICENSE`、`NOTICE` 与 `THIRD_PARTY_NOTICES.md`。

Sony、α7C、ILCE-7C、BIONZ X 为 Sony Corporation 注册商标。本项目为独立非官方社区研究，与索尼公司无关。

---

## 交流联系

- 🌏：`iankage`
