# Release Notes — `2026-12-28`

目标设备：**Sony ILCE-7C (α7C) FW 2.00**（`/version.txt == 39119_05.2021111501`）  
底座基线：`waisiwei17/sony-a7c-open-plugin` **`v1.0` SD-Boot**（`core.bin` / `zvc_fl4.ko` Stage 2.3.2）

本次整合将项目下**所有自制插件**按最新可用版本归档到 `release-2026-12-28/`，全部为纯内存 `SMOD v2` 模块，零刷写固件/eMMC，冷重启即可恢复原厂状态。

---

## 一、自制主力插件（`mods/custom/`）

建议直接拷入 `SD:/mods/` 使用：

| 文件名 | 菜单名 | 版本 | 大小 (B) | `flags` | 核心功能 | SHA-256 |
| :--- | :--- | :---: | ---: | :---: | :--- | :--- |
| `VideoPP.mod` | `视频自动PP` | v2.0 | 7,388 | `0x28` | 已合并原 `VideoPPSlot` 为单模块子菜单（`目标PP: PP10/9/8`、`滤镜联动: 录像暂停/保持开启`），按 MENU 自启 | `0d637fc95b6f73ddf70b304bdfe757bb73631e5a268c0d2cabae1d044fc717cc` |
| `VideoPPSlot.mod` | *(已合并)* | v1.3 | 2,212 | `0x10` | 旧版独立切槽模块，已被 `VideoPP.mod` v2.0 替代（无需再安装） | `869b87b2273a976448a23ee17411a71892d21b70c439c265c4fcfad33e6cc2e7` |
| `VModeFHD30OS.mod` | `1080p 5K超采` | v12.1 | 2,200 | `0x08` | 1080p 30p 全幅 5K 超采 + APS-C 30/24p 4K 超采；NTSC/PAL 全制式通用，按 MENU 自启（建议拍照档开机按 MENU 激活） | `db992c6e12d9c7f7f8c4284a2e4681753b05721573c948ae50aae1d94152c72c` |
| `FHD422.mod` | `1080p 10b 422` | v1.1 | 3,428 | `0x28` | 按 MENU 自启，1080p 50M `High 4:2:2` 10-bit (~96 Mbps)；NTSC/PAL 全制式通用，支持机内回放，切 4K 不影响，含 `OpenGate32` 互斥保护 | `fda235177a0ab0667bb04fa32bc3a43afb0a23affdd48a85ae76f2eedefff02e` |
| `SteadyRec.mod` | `录影自动关防抖` | v1.2 | 3,428 | `0x08` | 录影自动关防抖、停录恢复；按 MENU 自启（注意：录影中途断电会使防抖留在关，按需开启） | `057ebc48ceacb0f64047fdb67570d6f8a85b7c66183348a887b9bafd447f4b27` |
| `RecFrame.mod` | *(无菜单自启)* | v4.2 | 9,328 | `0x08` | 录制实心红框叠加层（`6 px` 四角闭合，挂钩 `libMWF.so + 0x043b18`，支持 `SD:/RECFRAME.CFG` 微调） | `8195c8df9e95869c21e0fb68862d7a5ea2067d45c508c510f22eb302d82bbb21` |

---

## 二、上游插件开机自启（合规调整说明）

为遵守上游 `waisiwei17/sony-a7c-open-plugin` 的 `NOTICE` 再分发条款，本仓库已移除此前直接分发的 `mods/modded/MenuTouchFull.mod` 与 `mods/modded/SoftSkinMenu.mod` 预编译二进制。

如需为自行下载的上游原版开启开机自启，请使用仓库根目录的本地脚本（仅修改 `SMOD v2` 文件头偏移 `0x08` 的 `AUTO_ON` 位 `0x08`，例如 `0x04 → 0x0c`）：

```bash
python3 tools/enable_mod_auto_on.py <路径>/MenuTouchFull.mod
python3 tools/enable_mod_auto_on.py <路径>/SoftSkinMenu.mod
```

---

## 三、Hook 分配与槽位核对

| 目标模块 / GOT 偏移 | 符号 | 归属与协作方式 |
| :--- | :--- | :--- |
| `libObj.so + 0x013d0264` | `MWF::ObjPin::Send` | `ShutterSound.mod` 独占 |
| `libMWF.so + 0x043b18` | `MWF::ObjMsg::AddParam` | `RecFrame` → `SteadyRec` → `VideoPP`（延迟跳板链式） |
| `libObj.so + 0x013cf434` | `MWF::ObjIf::IssueCommandAsync` | `SteadyRec` ↔ `VideoPP`（永久跳板链式） |
| `libObj.so + 0x013d09d8` | `MWF::ObjMsg::AddParam`（PLT） | `SteadyRec` ↔ `VideoPP`（永久跳板链式） |
