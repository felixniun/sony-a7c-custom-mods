# `VideoPP.mod` v2.0（统一 `SMNU` 自动切换 PP / LUT）

- **最终版本**：`VideoPP.mod` **v2.0**（`7,152 B`，`flags=0x28` **`SMNU + AUTO_ON`** 按 `MENU` 自动启动；已合并原 `VideoPPSlot.mod`，**无需再安装 `VideoPPSlot.mod`**）
- **菜单显示**：第 7 页 `Mods` → `视频自动PP >`（子菜单仅保留 `目标PP: PP10|PP9|PP8`；`LookPicker` LUT 在视频档/录像期间自动暂停、退出时自动恢复）
- **源码**：[`src/video_pp.c`](../../src/video_pp.c)
- **v2.0 安全加固**：彻底移除 `SYS_NANOSLEEP`（改原子 `in_hook` + `sched_yield`）、彻底移除运行时 RWX 跳板页与 `video_pp.shm`、移除失效的 `look_picker.log` 轮询（固定视频/录像自动暂停 LUT，不再提供冗余的`滤镜联动`子菜单项）、默认零日志、零 `Backup.bin` 写入。

## 核心功能

1. **标准视频档（`Movie`）**：拨盘切入视频档（含冷开机已在视频档）自动开启目标 PP（默认 `PP10 HLG`）并通过 `zvc_fl4.ko` 魔数 FD `0x7e58` 无损绕过 `LookPicker` LUT；切出视频档自动恢复 `PP 关 + 原 LUT 开`。
2. **拍照档 / `S&Q` / `MR` 直按红点录像**：平时不干预；按红点起录瞬间临时 `PP 开 + LUT 关`，停录后自动还原。
3. **目标档位热切换**：进入 `MENU → Mods → 视频自动PP >`，在 `目标PP` 子菜单中选择 **`PP10` / `PP9` / `PP8`**；在视频档内切换后会后台延迟异步热更新生效（不阻塞 UI 线程），且无需再额外安装 `VideoPPSlot.mod`。
4. **原生图标同步与零机身写盘**：读取机内真实调好的 `PP10/9/8` 全量参数并同步 LCD/EVF 原生 `PP10/9/8` 图标与伽马辅助，**零机身闪存 / 零 `Backup.bin` 写入**。
5. **智能还原**：若触发前你原本就手动开着 PP，离开/停录时不强关；在视频档内手动打开 `LookPicker` 选滤镜时自动放行实时预览。

## 回滚方式

删除 `SD:/mods/VideoPP.mod` 并拔电池冷重启即可（如卡中仍残留旧版 `VideoPPSlot.mod`，一并删除可省 1 个插件槽位）。

---

## 相关文档

- [源码](../../src/video_pp.c) · [构建脚本](../../src/build_video_pp.py)
