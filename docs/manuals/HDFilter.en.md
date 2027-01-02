# `HDFilter.mod` (`HDF 高光柔光`) User Manual

[中文](HDFilter.md) | **English**

- **Target Camera**: Sony ILCE-7C (α7C) FW 2.00 (`4× Cortex-A5 r0p1`, no NEON)
- **Current Version**: v4.5+ (`52,820 B`, SHA-256 `1d191aaaf2873d485c8dda9de00ab4b21c4b2facf63aff56d4b7ff6e8645ffdd`)
- **Artifact Location**: [`release-2026-12-28/mods/custom/HDFilter.mod`](../../release-2026-12-28/mods/custom/HDFilter.mod)
- **Related Docs**: [Source](../../src/hdfilter/src/hdf_mod.c) · [Build Script](../../src/hdfilter/build.sh)

---

## 1. Overview

Automatically applies a **Black Pro-Mist-style highlight diffusion** filter to captured JPEGs directly in-camera — no post-processing required. Uses **4-core RST-striped parallel JPEG encoding** to greatly reduce processing time.

## 2. Activation & Submenu (`SMNU`)

- **Default State**: Off (enable manually via `MENU → Mods → HDF 高光柔光`).
- **Submenu Options**:

| Option | Default | Choices |
| :--- | :--- | :--- |
| **Strength** | `2 Medium` (`2 中`) | `1 Low` / `2 Medium` / `3 Strong` |
| **Quality** | **`Q99 Max`** (`Q99 极清`) | `Q92 Standard` / `Q95 High` / `Q97 Super` / `Q99 Max` |

## 3. Performance (Measured on 24MP `6000×4000` 4:2:2 JPEG)

- **`Q99 Max` (default)**: ~**`13.86 s/shot`** (~`10.62 MB` output, zero errors under strict `djpeg` verification).
- **`Q92 Standard`**: ~**`11.2–11.4 s/shot`** (41% faster than `v4.5`, 60% faster than `v4.3`).

## 4. Usage Notes

- Processes **JPEG** writes only (hooks `MprIf::WriteStill`); RAW files are untouched.
- Switch to `Q92 Standard` when you want faster card writes during casual shooting; keep default `Q99 Max` for maximum image quality.
- Pure RAM: zero firmware writes, zero `Backup.bin` writes.

## 5. Rollback

Delete `SD:/mods/HDFilter.mod` and cold reboot to restore stock behavior.
