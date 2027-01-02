# `HevcRec.mod`（`H265 Video v0.23`）使用手册

- **适用机型**：Sony ILCE-7C (α7C) FW 2.00（`/version.txt == 39119_05.2021111501`）
- **当前版本**：**v0.23**（纯 **8-bit 4:2:0 Main `hvc1`** 独立发布版，暂存 `build/hevc-rec-stage/HevcRec.mod`）
- **文件大小 / 校验**：`18,956 B` / `flags=0x20`（默认关闭，`SMNU` 5 项子菜单）/ SHA-256 `9f7b37d4d683b53c215a51a9b392b4527ecde67b1b21139dedb096e8cac8180a`
- **对应文档**：[源码](../../src/hevc_rec.c)

---

## 一、功能简介

将 Sony α7C 的 **4K（60M/100M）** 与 **1080p 60p/50p** 视频录制切换为 **H.265 / HEVC（`hvc1`，8-bit 4:2:0 Main）**，支持多档省码率选择；保留 `v0.22` 回放防死机修复（无 `PlayMovie` / `MprIfCallback` hook）。

## 二、菜单项说明（`MENU → Mods → H265 Video v0.23 >`）

| 菜单项 | 默认值 | 选项 |
| :--- | :--- | :--- |
| `Mode` | `Hybrid HEVC` | `Dry-Run (Log)` / `Mux-Only HEVC` / `Hybrid HEVC` / `Hybrid+PreRec` |
| `4K Bitrate` | `Auto Save` | `Auto Save` / `40M MaxSave` / `45M Balanced` / `60M High` / `75M HQ` / `100M Master` |
| `OSD Banner` | `Off` | `Off` / `On`（默认关闭，不创建 UI 控件） |
| `Target` | `4K+1080p60/50` | `4K+1080p60/50` / `4K Only` / `1080p60/50 Only` |
| `1080p Rate` | `50M Stock` | `50M Stock` / `25M` / `35M` / `75M` / `100M` |

- `Auto Save` 映射：60M 菜单 → `45M`；100M 菜单 → `60M`。
- 1080p 30p/25p/24p/120p/隔行及 `25M` 档位自动回退原厂 H.264。

## 三、注意事项与已知限制

- **机内无法回放 H.265**：`av-cam.bin` 无 HEVC 硬解，机内仅可查看视频缩略图；完整回放请在手机/电脑上进行。
- **互斥提示**：与 `VModeFHD30OS.mod`（5K 超采）互斥，请勿并发开启。
- 纯 RAM 运行：零刷写/eMMC 写、零 `Backup.bin`、零 `/tmp/`、零 RWX、零 VFP/NEON。

## 四、构建、测试与回滚

```bash
python3 src/build_hevc_rec.py
python3 tests/test_hevc_rec_offline.py
python3 tests/test_hevc_rec_qemu.py
python3 tools/diagnostics/check_hevc_clip.py /path/to/Cxxxx.MP4
```

- 回滚：删除 `SD:/mods/HevcRec.mod` 并冷重启即可恢复原厂。
