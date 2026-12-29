# Release Notes — `2026-12-28`

目标设备：**Sony ILCE-7C (α7C) FW 2.00**（`/version.txt == 39119_05.2021111501`）  
底座基线：`waisiwei17/sony-a7c-open-plugin` **`v1.0` SD-Boot**（`core.bin` / `zvc_fl4.ko` Stage 2.3.2）

本次整合将项目下**所有自制插件**按最新可用版本归档到 `release-2026-12-28/`，全部为纯内存 `SMOD v2` 模块，零刷写固件/eMMC，冷重启即可恢复原厂状态。

---

## 一、自制主力插件（`mods/custom/`）

建议直接拷入 `SD:/mods/` 使用：

| 文件名 | 菜单名 | 版本 | 大小 (B) | `flags` | 核心功能 | SHA-256 |
| :--- | :--- | :---: | ---: | :---: | :--- | :--- |
| `VideoPP.mod` | `Auto PP` | v1.7 | 15,924 | `0x08` | 标准视频档及拍照/S&Q/MR 直按红点录像时自动开启目标 PP（默认 `PP10 HLG`）并无损绕过 `LookPicker` LUT；离开/停录自动还原；零写 `Backup.bin`，永久跳板零冲突 | `11f9b239bdaac641270b4dfa1460a68c44952e06f5edbe1f1875a2c8cd01f44c` |
| `VideoPPSlot.mod` | `Auto PP Slot` | v1.3 | 2,212 | `0x10` | 配合 `VideoPP.mod` 点按循环切换目标档位 `PP10 → PP9 → PP8 → PP10`，右侧 `FSL1` 实时显示当前档位，并自动保存至 `SD:/PPREC.CFG`（关机/拔电池记忆） | `869b87b2273a976448a23ee17411a71892d21b70c439c265c4fcfad33e6cc2e7` |
| `VModeFHD30OS.mod` | `FHD OS v12` | v12 | 3,308 | `0x08` | 1080p 30p 全幅 5K 超采 + APS-C 30/24p 4K 超采 + 非对称 `RCH/RCV` 硬件滤波（`Y_H=-34 / Y_V=-7 / C=0`），真机 MTF 横竖均衡接近 4K 缩图 | `6469f479efa82a9b6790a218e46b8f4c2a907b886151729bbe5e48ed9c43a784` |
| `FHD422.mod` | `FHD 10b 4:2:2` | v1.0 | 4,724 | `0x28` | 开机自启（默认 `Raw UYVY` + `Stock` GOP），独立叠加 1080p 50M 档位 `High 4:2:2` 10-bit (~96 Mbps)，内置 `Raw UYVY` / `Z90 DPCM` 双路径与 `GOP` 子菜单；真 4:2:2 已像素级验证、α7C 实测支持机内回放；14B 自动防绿屏联动保 4K 零绿屏，与 `FHD OS v12` 零页冲突 | `33de47b2cb344d4f726c3d274647527dc56dfcde5c72ea7b3096cff58b28cd47` |
| `SteadyRec.mod` | *(无菜单自启)* | v1.1 | 5,808 | `0x08` | 开始录制自动关闭防抖、停录自动恢复（尊重手动关闭）；v1.1 修复异步回显误清零导致停录不恢复的 Bug | `4d02cdb78d6209e0f6c3bad4289be152aedc31a76af7bb8e9412beb156ca05d7` |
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
