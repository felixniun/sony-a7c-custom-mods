# `RecFrame.mod`（录制实心红框叠加层）

- **最终版本**：**v4.2**（`9,328 B`，`flags=0x08` 无菜单开机自启）
- **源码**：[`src/rec_frame.c`](../../src/rec_frame.c)
- **构建脚本**：[`src/build_rec_frame.py`](../../src/build_rec_frame.py)

## 核心功能

- **视觉样式**：索尼四代机风格实心外框红（`#E51A1A`，100% 不透明，`6 px` 宽，四角重叠闭合无接缝）。
- **显隐逻辑**：录制时显示；停录、进入 `MENU` 或回放时自动隐藏；自动适配 LCD / EVF 当前分辨率。
- **零冲突架构**：使用独立图层 `A7C_RECFRAME_MASK_V1`（触控穿透），挂钩 `libMWF.so + 0x043b18`，不触碰 `ShutterSound.mod` 独占的 `libObj.so + 0x013d0264`。

## 免重编微调（可选）

在 SD 卡根目录创建 `RECFRAME.CFG`，写入单行键值（冷重启生效）：

```text
thick=6 alpha=255 tint=0 demo=0
```

- `thick`：`2`–`24`（线宽像素）
- `alpha`：`0`–`255`（不透明度）
- `tint`：`0`–`180`（顶部红条透明度，`0` 为关闭）
- `demo`：`0` 仅录制显示 / `1` 常亮预览

## 回滚方式

删除 `SD:/mods/RecFrame.mod` 并冷重启即可。

---

## 相关文档

- [源码](../../src/rec_frame.c) · [构建脚本](../../src/build_rec_frame.py)
