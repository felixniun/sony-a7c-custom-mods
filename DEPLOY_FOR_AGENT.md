# DEPLOY_FOR_AGENT — AI Agent 安全部署指南

本指南用于指导 AI Agent（Antigravity / Claude Code / Codex 等）安全地为 **Sony α7C（`ILCE-7C`）FW 2.00** 安装本仓库 `release-2026-12-28/` 中的插件。

---

## 一、安全红线（必须全部遵守）

1. **固件版本锁死**：仅适用于 **ILCE-7C `Ver. 2.00`**（`/version.txt == 39119_05.2021111501`）；若版本不符立即停止。
2. **前置底座检查**：需要预先安装上游 [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) **`v1.0` 或 `v1.2.0` SD-Boot** 引导壳（且相机蓝牙保持开启）。若用户尚未安装，请先按上游 `DEPLOY_FOR_AGENT.md` 完成底座安装。
3. **纯拷卡原则**：**严禁**刷写固件 / eMMC、**严禁**修改 `Backup.bin`、**严禁**删除用户 SD 卡原有照片、视频及其他已有插件。
4. **插件总数上限**：`core.bin` 最多加载 **16 个 `.mod`**。拷贝前必须统计 `SD:/mods/*.mod`（合并去重后）总数 `≤ 16`。

---

## 二、标准执行流程

### 第 1 步：列出可选插件，请用户勾选
向用户展示以下清单，**等待用户明确选择后再执行拷贝**：

| 组别 | 文件名 | 菜单名 | 默认状态 | 功能说明 |
| :--- | :--- | :--- | :--- | :--- |
| 自制 | `VideoPP.mod` | `Auto PP` | 推荐 | 视频档及拍照/`S&Q`/`MR` 直按录像自动开目标 PP 并绕过 `LookPicker` LUT；离开/停录自动还原 |
| 自制 | `VideoPPSlot.mod` | `Auto PP Slot` | 推荐（配合 `VideoPP`） | 点按循环切换目标 PP 档位：`PP10 → PP9 → PP8 → PP10`（自动保存至 `SD:/PPREC.CFG`，关机后下次开机直接沿用） |
| 自制 | `VModeFHD30OS.mod` | `FHD OS v12` | 推荐 | 1080p 30p 全幅 5K 超采 + APS-C 30/24p 4K 超采 + `RCH/RCV` 非对称硬件滤波 |
| 自制 | `FHD422.mod` | `FHD 10b 4:2:2` | 推荐（默认开启） | 1080p 50M 升级为真 10-bit 4:2:2（约 96 Mbps），支持机内回放，切 4K 零绿屏（可与 `FHD OS v12` 叠加） |
| 自制 | `SteadyRec.mod` | *(无菜单自启)* | 可选 | 开始录制自动关闭防抖、停录自动恢复（尊重手动关闭） |
| 自制 | `RecFrame.mod` | *(无菜单自启)* | 可选 | 录制实心红框叠加层（`6 px` 四角闭合；若已装上游 `v1.2.0` 的 `RecTally.mod`，建议二选一） |

> 若用户未安装 `VideoPP.mod`，则不需要安装 `VideoPPSlot.mod`。
>
> 如用户希望为自己 SD 卡上已有的上游 `MenuTouchFull.mod` 或 `SoftSkinMenu.mod` 开启**开机自启**，可询问用户同意后使用本仓库本地脚本处理（本仓库不分发上游预编译二进制）：
> ```bash
> python3 tools/enable_mod_auto_on.py <SD_ROOT>/mods/MenuTouchFull.mod
> ```

### 第 2 步：离线校验发布包完整性
```bash
cd release-2026-12-28 && sha256sum -c MANIFEST.sha256
```
若有任何文件校验失败，立即中止并报告用户。

### 第 3 步：确认 SD 卡路径与数量上限
1. 识别用户插件 SD 卡挂载点 `<SD_ROOT>`（确保不是系统盘）。
2. 检查 `<SD_ROOT>/mods/` 下现有 `.mod` 文件列表与数量，与用户选中列表合并去重后确认总数 **`≤ 16`**。

### 第 4 步：复制选中插件并回读校验
1. 将用户选中的 `.mod` 从 `release-2026-12-28/mods/custom/` 复制到 `<SD_ROOT>/mods/`（若覆盖同名插件，提前告知用户）。
2. 执行 `sync`。
3. 对 `<SD_ROOT>/mods/` 下刚写入的每个 `.mod` 计算 SHA-256，与 `release-2026-12-28/MANIFEST.sha256` 逐项比对，全部一致视为 PASS。
4. 安全卸载 `<SD_ROOT>`。

### 第 5 步：提醒用户冷重启验收
向用户报告本次写入的文件名、SHA-256 校验结果和当前 `SD:/mods/` 总插件数，并提醒：
- **拔线、关机、拔电池静置 30 秒以上**再装回开机；
- 按 `MENU` 进入第 7 页 **`Mods`** 确认新插件已出现并按预期工作；
- 若安装了 `FHD422.mod`：开机默认开启，切到 `XAVC S HD` 50M 即可拍 10-bit 4:2:2（支持机内回放，切 4K 自动恢复原厂）；推荐搭配 `FHD OS v12`，暗光/调色可把 `Path` 切为 `Z90 DPCM`；
- 如需恢复：删除 `SD:/mods/` 中对应 `.mod`（或在 SD 卡根目录创建空文件 `A7C_OFF` 临时跳过全部插件）后冷重启即可。
