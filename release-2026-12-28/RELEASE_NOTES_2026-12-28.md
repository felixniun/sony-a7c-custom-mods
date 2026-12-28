# Release Notes — `2026-12-28`

目标设备：**Sony ILCE-7C (α7C) FW 2.00**（`/version.txt == 39119_05.2021111501`）  
底座基线：`waisiwei17/sony-a7c-open-plugin` **`v1.0` SD-Boot**（`core.bin` / `zvc_fl4.ko` Stage 2.3.2）

本次整合将项目下**所有自制插件**与**魔改上游插件**按最新可用版本归档到 `release-2026-12-28/`，全部为纯内存 `SMOD v2` 模块，零刷写固件/eMMC，冷重启即可恢复原厂状态。

---

## 一、自制主力插件（`mods/custom/`）

建议直接拷入 `SD:/mods/` 使用：

| 文件名 | 菜单名 | 版本 | 大小 (B) | `flags` | 核心功能 | SHA-256 |
| :--- | :--- | :---: | ---: | :---: | :--- | :--- |
| `VideoPP.mod` | `Auto PP` | v1.7 | 15,892 | `0x08` | 标准视频档及拍照/S&Q/MR 直按红点录像时自动开启目标 PP（默认 `PP10 HLG`）并无损绕过 `LookPicker` LUT；离开/停录自动还原；零写 `Backup.bin`，永久跳板零冲突 | `35f03e5399403b341f7a26d7bd05eccdd78a92f6f6a6b068b1ef9cd1cc3fa613` |
| `VideoPPSlot.mod` | `Auto PP Slot` | v1.2 | 836 | `0x10` | 配合 `VideoPP.mod` 点按循环切换目标档位 `PP10 → PP9 → PP8 → PP10`，右侧 `FSL1` 实时显示当前档位 | `27aab7f567bbdc1d7a0f49df405ea6b116e679bf698e5b943f1a4717851a9637` |
| `VModeFHD30OS.mod` | `FHD OS v12` | v12 | 3,308 | `0x08` | 1080p 30p 全幅 5K 超采 + APS-C 30/24p 4K 超采 + 非对称 `RCH/RCV` 硬件滤波（`Y_H=-34 / Y_V=-7 / C=0`），真机 MTF 横竖均衡接近 4K 缩图 | `6469f479efa82a9b6790a218e46b8f4c2a907b886151729bbe5e48ed9c43a784` |
| `SteadyRec.mod` | *(无菜单自启)* | v1.1 | 5,808 | `0x08` | 开始录制自动关闭防抖、停录自动恢复（尊重手动关闭）；v1.1 修复异步回显误清零导致停录不恢复的 Bug | `4d02cdb78d6209e0f6c3bad4289be152aedc31a76af7bb8e9412beb156ca05d7` |
| `RecFrame.mod` | *(无菜单自启)* | v4.2 | 9,328 | `0x08` | 录制实心红框叠加层（`6 px` 四角闭合，挂钩 `libMWF.so + 0x043b18`，支持 `SD:/RECFRAME.CFG` 微调） | `8195c8df9e95869c21e0fb68862d7a5ea2067d45c508c510f22eb302d82bbb21` |

---

## 二、魔改上游插件（`mods/modded/`）

仅保留与上游 **`v1.0`** 同源、仍可直接使用的 2 个开机自启魔改插件：

| 文件名 | 基于上游版本 | 大小 (B) | 差异字节数 | `flags` 变更 | 魔改内容 | SHA-256 |
| :--- | :--- | ---: | ---: | :---: | :--- | :--- |
| `MenuTouchFull.mod` | `v0.5.1` / `v1.0` (`v3.5.4`) | 11,568 | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** | `b883c675f6512b3ebc854819788e54c9a1882531702e15e81b4667d39c6e8eb4` |
| `SoftSkinMenu.mod` | `v1.0` 可选包 | 288 | 1 B | `0x04 → 0x0c` | 开启 `AUTO_ON` 位，改为**开机自启** | `904e5b20abff15ad16652d5140b8f2d29389a8bd64d28f5b102e2a14b6aa2aaa` |

> 注：早期基于 `v0.5.1` 魔改的 `ShutterSound.mod`、`LookPicker.mod`、`ScreenCal.mod` 已因上游 GitHub 更新至 `v1.0`（含稳定性修复）而从本发布包移除，请直接使用上游 `v1.0` 原版。

---

## 三、只读探针与已结案实验插件（`mods/custom-tools/`）

默认**不建议**拷入日常拍摄卡：

| 文件名 | 大小 (B) | `flags` | 说明 | SHA-256 |
| :--- | ---: | :---: | :--- | :--- |
| `VModeProbe.mod` | 2,852 | `0x10` | 纯只读签字校验探针（`ALL_6_MATCH`） | `cc5370485efb2067072c91cb09e75c30a34c9e94361a6f786e5e90933d657454` |
| `VModeDiag.mod` | 3,704 | `0x10` | 纯只读运行态观测探针（AE 阈值 / `MCONV` / 传感器时序） | `2218912d2d5afbe486b8677c375ed7d89d6ef216e66e709539841271aa2f0a8c` |
| `VMode4K30FF.mod` | 2,556 | `0x10` | `v6.8p` `d3` 极限探针（主线 2 已硬件实测结案：BIONZ X DFE 6000px 宽度下 `d3≤696` 触及物理硅片上限，不可行） | `f69a57636fe082a4399a40102e6e58607921182e82e73744c6555e51733219ed` |

---

## 四、Hook 分配与槽位核对

| 目标模块 / GOT 偏移 | 符号 | 归属与协作方式 |
| :--- | :--- | :--- |
| `libObj.so + 0x013d0264` | `MWF::ObjPin::Send` | `ShutterSound.mod` 独占 |
| `libMWF.so + 0x043b18` | `MWF::ObjMsg::AddParam` | `RecFrame` → `SteadyRec` → `VideoPP`（延迟跳板链式） |
| `libObj.so + 0x013cf434` | `MWF::ObjIf::IssueCommandAsync` | `SteadyRec` ↔ `VideoPP`（永久跳板链式） |
| `libObj.so + 0x013d09d8` | `MWF::ObjMsg::AddParam`（PLT） | `SteadyRec` ↔ `VideoPP`（永久跳板链式） |
