# `HevcRec.mod` (`H265 Video v0.23`) User Manual

[中文](HevcRec.md) | **English**

- **Target Camera**: Sony ILCE-7C (α7C) FW 2.00 (`/version.txt == 39119_05.2021111501`)
- **Current Version**: **v0.23** (standalone pure **8-bit 4:2:0 Main `hvc1`** release)
- **Size & Checksum**: `18,956 B` / `flags=0x20` (off by default, 5-item `SMNU` submenu) / SHA-256 `9f7b37d4d683b53c215a51a9b392b4527ecde67b1b21139dedb096e8cac8180a`
- **Related Docs**: [Source](../../src/hevc_rec.c)

---

## 1. Overview

Switches Sony α7C **4K (60M/100M)** and **1080p 60p/50p** recording to **H.265 / HEVC (`hvc1`, 8-bit 4:2:0 Main)** with multiple space-saving bitrate tiers. Retains the `v0.22` playback-crash fix (no `PlayMovie` / `MprIfCallback` hooks).

## 2. Submenu Options (`MENU → Mods → H265 Video v0.23 >`)

| Option | Default | Choices |
| :--- | :--- | :--- |
| `Mode` | `Hybrid HEVC` | `Dry-Run (Log)` / `Mux-Only HEVC` / `Hybrid HEVC` / `Hybrid+PreRec` |
| `4K Bitrate` | `Auto Save` | `Auto Save` / `40M MaxSave` / `45M Balanced` / `60M High` / `75M HQ` / `100M Master` |
| `OSD Banner` | `Off` | `Off` / `On` (off by default; creates no UI widget) |
| `Target` | `4K+1080p60/50` | `4K+1080p60/50` / `4K Only` / `1080p60/50 Only` |
| `1080p Rate` | `50M Stock` | `50M Stock` / `25M` / `35M` / `75M` / `100M` |

- `Auto Save` mapping: 60M menu → `45M`; 100M menu → `60M`.
- 1080p 30p/25p/24p/120p/interlaced and `25M` modes automatically fall back to stock H.264.

## 3. Notes & Known Limitations

- **No in-camera H.265 playback**: `av-cam.bin` has no HEVC decoder; only thumbnails display in-camera. Play back on a phone or computer.
- **Mutual exclusion**: Conflicts with `VModeFHD30OS.mod` (5K oversampling); do not enable both simultaneously.
- Pure RAM: zero firmware/eMMC writes, zero `Backup.bin`, zero `/tmp/`, zero RWX, zero VFP/NEON.

## 4. Build, Test & Rollback

```bash
python3 src/build_hevc_rec.py
python3 tests/test_hevc_rec_offline.py
python3 tests/test_hevc_rec_qemu.py
python3 tools/diagnostics/check_hevc_clip.py /path/to/Cxxxx.MP4
```

- **Rollback**: Delete `SD:/mods/HevcRec.mod` and cold reboot.
