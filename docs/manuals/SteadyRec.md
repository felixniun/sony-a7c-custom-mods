# `SteadyRec.mod`（录制自动开关机身防抖）

- **最终版本**：**v1.2**（`3,428 B`，`flags=0x08` 按 `MENU` 自动开启）
- **当前状态**：已彻底移除 `SYS_NANOSLEEP`（改原子 `in_hook` + `sched_yield` 静默等待），改用 `GetObjIf(8)` 精简为 2 个 GOT 槽（`libMWF+0x043b18`、`libObj+0x013d09d8`），默认零日志；待冷重启复验
- **源码**：[`src/steady_rec.c`](../../src/steady_rec.c)
- **构建脚本**：[`src/build_steady_rec.py`](../../src/build_steady_rec.py)

## 核心行为

| 场景 | 行为 |
| :--- | :--- |
| 开始录制（原防抖为 **开**） | 自动发送电影与静态/菜单同步 **OFF** 命令 |
| 开始录制（原防抖已手动 **关**） | 保持关闭，不干预 |
| 停止录制（或进菜单/回放/USB/快门） | 仅当本次是插件自动关闭时，自动恢复为 **ON** |
| 录制中手动切换防抖 | 实时监听 `key=0x95d4` 并更新用户偏好 |

## v1.2 关键修复与 `Backup.bin` 风险说明

- 彻底移除 `SYS_NANOSLEEP`，消除 CPU 2/3 关闭插件冻机风险；
- 改用 `libObj.so + 0x0034d60c`（`GetObjIf(8)`）获取 `obj_if_8`，不再占用 `libObj+0x013cf434` GOT 槽；
- **⚠️ `Backup.bin` 写入提示**：经 `libObj.so` 反汇编确认，`0x3100:0x7560` 会在 `ModelMovieRec` 状态回调（`0x64d9a0 → 0x661374 → 0x661314 → Bkup_Write@0x109d68`）中将防抖状态写入 `/setting/Backup.bin`；若录影中途意外掉电，防抖会留在 OFF，需重新开机后在原厂菜单手动打开。

## 排障与回滚

- 默认构建零日志（`-DDEBUG_LOG` 编译时输出 8 KiB 封顶日志至 `/tmp_bt/mods/steady_rec.log`）。
- 删除 `SD:/mods/SteadyRec.mod` 并冷重启即可恢复原状。

---

## 相关文档

- [源码](../../src/steady_rec.c) · [构建脚本](../../src/build_steady_rec.py)
