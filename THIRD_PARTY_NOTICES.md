# 致谢与第三方上游声明（Third-Party Notices）

本项目（[`felixniun/sony-a7c-custom-mods`](https://github.com/felixniun/sony-a7c-custom-mods)）是面向 **Sony α7C（`ILCE-7C` FW 2.00）** 的增量 `SMOD v2` 插件发行仓。本仓库**仅分发本项目自制插件、本地补丁脚本与文档，不再分发任何上游预编译二进制产物**。

---

## 一、上游参考与依赖项目

| 项目 | 许可协议 | 本项目使用/致谢范围 |
| :--- | :--- | :--- |
| [`waisiwei17/sony-a7c-open-plugin`](https://github.com/waisiwei17/sony-a7c-open-plugin) | **PolyForm Noncommercial 1.0.0**（部分模块为 MIT） | 提供 SD-Boot 引导框架（`core.bin` / `a7c_bootd.elf` 等）与核心插件生态；本项目所有插件均运行于其 `SMOD v2` 加载器之上。Required Notice: `Copyright (c) 2026 Sony a7C (ILCE-7C) Open Plugin Project Contributors (https://github.com/waisiwei17/sony-a7c-open-plugin).` |
| jerry（[`@jbera123`](https://github.com/jbera123)） | MIT / PolyForm NC 1.0.0（视具体组件） | 核心 `zvc_fl4.ko`、`OpenGate32.mod` 及 `10-bit 4:2:2` 参考方案（致谢于 `FHD422.mod`）。 |
| [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) | GPL-2.0（宿主机离线仿真器） | `qemu-a7c` 离线开发与验证环境（仅开发期宿主机运行，不进入任何相机端 `.mod` 产物）。 |

---

## 二、关于上游插件的开机自启（`AUTO_ON`）说明

为遵守上游 `NOTICE` 中“不得未经书面许可二次再分发未开源预编译二进制产物”的条款，本仓库**已移除**此前存放的 `MenuTouchFull.mod` 与 `SoftSkinMenu.mod` 预编译副本。

如您希望在**本地**为自行从上游官方仓库下载的 `SMOD v2` 插件（如 `MenuTouchFull.mod`、`SoftSkinMenu.mod`）开启开机自启，请使用本仓库提供的独立脚本：

```bash
python3 tools/enable_mod_auto_on.py <路径>/MenuTouchFull.mod
python3 tools/enable_mod_auto_on.py <路径>/SoftSkinMenu.mod
```

该脚本仅在本地将文件头偏移 `0x08` 处的 `flags` 字段置位 `AUTO_ON`（`0x08`，例如 `0x04 → 0x0c`），不修改任何代码段或重定位表。
