# `VModeFHD30OS.mod` (FHD OS v12 Oversampled 1080p 30p)

[中文](FHD30OS.md) | **English**

- **Final Version**: **v12.2** (`2,212 B`, `flags=0x08` auto-on on `MENU`)
- **Menu Entry**: Page 7 `Mods` → `1080p 30帧 5K超采` (status `30帧5K ON` / `OFF`; switch back to still mode to toggle off or cold reboot to revert)
- **Source**: [`src/vmode_fhd30os.c`](../../src/vmode_fhd30os.c)
- **Build Script**: [`src/build_fhd30os.py`](../../src/build_fhd30os.py)

## Key Features

1. **Unlocks native 1080p oversampling pipeline** (pure RAM patch in `ModeControl.cpp` at `0x0393EF90`, **2 branches only**, strictly restricted to `[r3,#28]==2` for **NTSC 30p / PAL 25p**):
   - Full-frame 1080p 30p (NTSC) → `m26` **5K (`5012×2820`) oversampling** (1.2× crop)
   - Full-frame 1080p 25p (PAL) → same branch `m27` **6K (`6000×3376`) oversampling** *(PAL 25p not yet hardware-verified)*
   - APS-C 1080p 30p / 25p → `m24` **4K (`3840×2160`) oversampling**
   - Stock 4K, 1080p 60p/50p/120p, 1080p 24p (FF & APS-C), and still photo modes remain **100% untouched** (v12.2 removed `0x0393F182` which broke 60p/50p and `0x0393EF44` for 24p)
2. **Asymmetric `RCH/RCV` hardware scaling filter tuning** (in-place rewrite of `0x0393c12a..0x0393c177`, applies only to output width `≤ 2047` i.e. 1080p):
   - Luma: `Y_H = -34` / `Y_V = -7` (balances horizontal/vertical resolution)
   - Chroma: `C_H = C_V = 0` (keeps full chroma low-pass filtering, zero color noise / moiré)

## Hardware MTF Comparison (vs. 4K Downscaled to 1080p = 100%)

| Version | Parameters `(Y_H / Y_V / C)` | Horizontal MTF | Vertical MTF | Notes |
| :--- | :---: | :---: | :---: | :--- |
| `v7` | `0 / 0 / 0` | 68.4% | 88.9% | Soft and unbalanced |
| `v11` | `-20 / -20 / 0` | 86.0% | 125.2% | Slight vertical overshoot |
| **`v12` (Final)** | **`-34 / -7 / 0`** | **113.0%** | **99.9% ~ 106.7%** | Balanced H/V, no halos or color noise |

## Usage Notes

- **v12.2 strictly limits to 30p/25p (fixes 60p freeze)**: Disassembly of `av-cam.bin` confirmed `0x0393F182` sits in the `default` branch (`0x0393F11C`) of `switch([r3,#28])`, so **1080p 60p/50p** hit it and forced `m26` (29.97p sensor), freezing the camera. v12.2 removes `0x0393F182` and `0x0393EF44` (24p APS-C), keeping only `0x0393EF90` (`0x0393F00E` + `0x0393F056`, 41 halfwords / 2 pages, 41/41 verified against `av-cam.bin`).
- **v12.1 safety hardening**: Replaced the buggy `0x0428DFD8` check (NTSC/PAL byte) and blind MMIO read `0xFC0A7068` with the `MODE_PA (0x0428DD24)` 8-ID full-frame still-mode guard (NTSC+PAL compatible, zero MMIO, zero logging by default).
- **Recommended boot workflow**: Cold boot in **still mode (P/A/S/M)** → press `MENU` once to auto-activate → switch freely to movie mode (live view accurately reflects the 1.2× crop). Patches stay in RAM until cold reboot; switch back to still mode to toggle off manually.
- Delete `SD:/mods/VModeFHD30OS.mod` and cold reboot to restore stock behavior.

## Side-by-Side Comparison

Same-position equal-scale crop comparison (left: stock 1080p; center: `FHD OS v12` oversampled 1080p; right: native 4K reference):

![Stock 1080p vs FHD OS v12 oversampled 1080p vs native 4K](../../assets/fhd-os-compare.jpg)

---

## Related Documentation

- [Source](../../src/vmode_fhd30os.c) · [Build Script](../../src/build_fhd30os.py)
