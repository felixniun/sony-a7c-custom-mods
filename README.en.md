# Sony α7C (ILCE-7C FW 2.00) Custom `SMOD v2` Plugins

[中文](README.md) | **English**

[![Target](https://img.shields.io/badge/Camera-Sony%20%CE%B17C%20(ILCE--7C)-black)](#)
[![Firmware](https://img.shields.io/badge/Firmware-Ver.%202.00%20Only-blue)](#)
[![License](https://img.shields.io/badge/License-PolyForm%20Noncommercial%201.0.0-lightgrey)](LICENSE)
[![Mode](https://img.shields.io/badge/Mode-Pure%20RAM%20SMOD%20v2-orange)](#)

Personal collection of custom `SMOD v2` plugins for the **Sony α7C (`ILCE-7C`, Firmware Ver. 2.00)**, built on top of [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) (`v1.0` SD-Boot).

> **🤖 AI Agent One-Line Setup**
>
> Pull the latest `main` branch from https://github.com/felixniun/sony-a7c-custom-mods, read the latest `DEPLOY_FOR_AGENT.md` and `MANIFEST.sha256`, list all available plugins for me to select first, then verify SHA-256 checksums and the 16-plugin limit before safely deploying to my Sony α7C (FW 2.00) SD card.

---

## 1. Features

### Active Custom Plugins

| Plugin | Menu Name | Version | Size | Trigger / Activation | Summary | Detailed Manual |
| :--- | :--- | :---: | :---: | :--- | :--- | :---: |
| **`HevcRec.mod`** | `H265 Video v0.23` | v0.23 | 18.5 KB | Off by default (enable in `MENU → Mods`) | Pure 8-bit 4:2:0 H.265/HEVC (`hvc1`) recording for 4K (60M/100M) and 1080p 60p/50p. The camera has no H.265 hardware decoder — HEVC clips only show thumbnails in-camera | [HevcRec.en.md](docs/manuals/HevcRec.en.md) |
| **`HDFilter.mod`** | `HDF 高光柔光` | latest | 51.6 KB | Off by default (enable in `MENU → Mods`) | Applies a Black Pro-Mist-style highlight diffusion filter to captured JPEGs on-camera using 4-core parallel encoding. Submenu for strength (1/2/3) and quality (`Q92`/`Q95`/`Q97`/`Q99`) | [HDFilter.en.md](docs/manuals/HDFilter.en.md) |
| **`VideoPP.mod`** | `视频自动PP` | v2.0 | 7.0 KB | Auto-on on `MENU` (`AUTO_ON` + submenu) | Merges the former `VideoPPSlot` into a single module. Selects target PP (`PP10`/`PP9`/`PP8`) and automatically pauses `LookPicker` LUT during video/recording | [VideoPP.en.md](docs/manuals/VideoPP.en.md) |
| **`VModeFHD30OS.mod`** | `1080p 30帧 5K超采` | v12.2 | 2.2 KB | Auto-on on `MENU` (`AUTO_ON` + toggle) | Enables oversampling strictly for NTSC 30p / PAL 25p (FF 5K/6K, APS-C 4K oversampling). Removes branches that froze 60p/50p; works on both NTSC and PAL | [FHD30OS.en.md](docs/manuals/FHD30OS.en.md) |
| **`FHD422.mod`** | `1080p 10b 422` | v1.1 | 3.4 KB | Auto-on on `MENU` (`AUTO_ON` + submenu) | Adds 1080p 50M `High 4:2:2` 10-bit (~96 Mbps) with `Raw UYVY` / `Z90 DPCM` and `GOP` submenu options. NTSC/PAL compatible, includes `OpenGate32` mutual-exclusion check | [FHD422.en.md](docs/manuals/FHD422.en.md) |
| **`SteadyRec.mod`** | `录影自动关防抖` | v1.2 | 3.4 KB | Auto-on on `MENU` (`AUTO_ON` + toggle) | Automatically disables SteadyShot when recording starts and restores it when stopped. Removed `SYS_NANOSLEEP` and trimmed to 2 GOT slots. See `Backup.bin` warning below | [SteadyRec.en.md](docs/manuals/SteadyRec.en.md) |
| **`RecFrame.mod`** | *(no menu)* | v4.2 | 9.3 KB | Auto-start (headless) | Draws a solid red recording tally border (`6 px` default, configurable via `SD:/RECFRAME.CFG`) | [RecFrame.en.md](docs/manuals/RecFrame.en.md) |

### Sample Results & Visual Comparison

#### `FHD OS v12`: Stock 1080p vs. Oversampled 1080p vs. Native 4K

Same-position equal-scale crop comparison (left: stock 1080p; center: `FHD OS v12` oversampled 1080p; right: native 4K reference):

![Stock 1080p vs FHD OS v12 oversampled 1080p vs native 4K](assets/fhd-os-compare.jpg)

#### `FHD422` 10-bit 4:2:2 Sample Clip Properties

![FHD422 sample clip properties in DaVinci Resolve: 1920x1080 29.97fps H.264 High 4:2:2 L5.1 Linear PCM](assets/fhd422-sample.jpg)

### Upstream `AUTO_ON` Note

This repository does **not** redistribute closed-source upstream prebuilt binaries. To enable `AUTO_ON` on upstream `SMOD v2` plugins (such as `MenuTouchFull.mod` or `SoftSkinMenu.mod`) that you downloaded yourself, run the local helper script [`tools/enable_mod_auto_on.py`](tools/enable_mod_auto_on.py) to flip the `flags` field (`0x04 -> 0x0c`), as described in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

---

## 2. Installation

### Prerequisites
1. Camera must be **Sony ILCE-7C running Firmware Ver. 2.00** (`/version.txt == 39119_05.2021111501`).
2. **`v1.0` SD-Boot** from [waisiwei17/sony-a7c-open-plugin](https://github.com/waisiwei17/sony-a7c-open-plugin) must already be installed.

### Copy Plugins to SD Card
Place the desired `.mod` files into `mods/` at the root of the SD card (`core.bin` supports a maximum of **16 plugins total**, including upstream plugins):

```text
SD:/
├── mods/
│   ├── HevcRec.mod
│   ├── HDFilter.mod
│   ├── VideoPP.mod         # includes former VideoPPSlot functionality
│   ├── VModeFHD30OS.mod
│   ├── FHD422.mod
│   ├── SteadyRec.mod
│   ├── RecFrame.mod
│   └── ...                 # other upstream v1.0 core plugins
├── PPREC.CFG               # Optional: VideoPP default profile
└── RECFRAME.CFG            # Optional: RecFrame border style
```

> Reference release artifacts and checksums are located in [`release-2026-12-28/`](release-2026-12-28/) ([`MANIFEST.sha256`](release-2026-12-28/MANIFEST.sha256) and [`RELEASE_NOTES_2026-12-28.md`](release-2026-12-28/RELEASE_NOTES_2026-12-28.md)). Always verify SHA-256 before deploying.

### First Boot on Camera
1. Remove the battery for ~30 seconds for a full cold boot.
2. Set the mode dial to a **still photo mode (P / A / S / M)** and power on.
3. Press `MENU` and navigate to page 7 (**`Mods`**) to inspect the plugins and trigger `AUTO_ON` initialization.

---

## 3. Usage & Verification

### Still-Mode Activation Guard
`VModeFHD30OS.mod` and `FHD422.mod` hot-patch video pipeline instructions/tables in RTOS (`av-cam.bin`). Both include a `MODE_PA` still-mode safety guard:
- **Recommended workflow**: Cold boot in still mode → press `MENU` once to activate → switch freely between still and movie modes. The patches stay resident in RAM until the next cold reboot.
- To disable either plugin cleanly from the menu, switch back to still mode first.

### How to Confirm Plugins Are Active
- **`MENU → Mods`**: Verify each plugin shows `ON` (opt-in plugins like `HevcRec.mod` and `HDFilter.mod` start `OFF`).
- **Behavior checks**:
  - `VideoPP.mod`: Switch to Movie mode and verify the target Picture Profile (default `PP10`) is applied; return to Still mode to confirm restoration.
  - `RecFrame.mod`: A solid red border appears around the screen while recording.
  - `HDFilter.mod`: After capturing a JPEG, processing completes in ~11–14 s and the soft highlight bloom is visible in playback.
  - `HevcRec.mod` / `FHD422.mod` / `VModeFHD30OS.mod`: Inspect recorded clips' codec, chroma subsampling, bit depth, and field of view as described in each manual.

### Optional Config Files (SD Card Root)
- **`SD:/PPREC.CFG`** (`VideoPP.mod`; updated automatically when changing target PP; delete to reset to `PP10`):
  ```text
  pp=10 enable=1
  ```
  Supports `pp=10` / `pp=9` / `pp=8` and `enable=1` / `enable=0`.
- **`SD:/RECFRAME.CFG`** (`RecFrame.mod`):
  ```text
  thick=6 alpha=255 tint=0 demo=0
  ```

---

## 4. Risk Warning & Recovery

> **⚠️ In-memory patching carries risk. Read carefully before use.**

1. **ILCE-7C FW 2.00 only**: Do **not** run any `.mod` from this repository on FW 2.03 or any other Sony camera model.
2. **`SteadyRec.mod` writes `/setting/Backup.bin`**: Other custom plugins do not flash firmware/eMMC or write `Backup.bin`. Disassembly of `libObj.so` confirmed that `SteadyRec.mod` triggers a write to `/setting/Backup.bin` via `ModelMovieRec` (`0x3100:0x7560`). **If power is lost mid-recording, SteadyShot may remain `OFF` and must be re-enabled manually in the stock menu.**
3. **In-camera HEVC playback limitation**: The Sony α7C lacks an H.265 hardware decoder. HEVC clips recorded with `HevcRec.mod` display thumbnails only in-camera; transfer them to a phone or computer for playback.
4. **How to recover**:
   - **Skip all plugins temporarily**: Create an empty file named `A7C_OFF` at the root of the SD card and cold reboot (remove battery).
   - **Remove one plugin**: Delete `SD:/mods/<plugin>.mod` and cold reboot.
   - **Full revert**: Remove the modded SD card or restore stock card contents, then cold reboot.

---

## 5. Credits & References

- [`waisiwei17/sony-a7c-open-plugin`](https://github.com/waisiwei17/sony-a7c-open-plugin) — SD-Boot loader (`core.bin` / `a7c_bootd.elf`) and the `SMOD v2` plugin ecosystem.
- [`jbera123/sony-a7c-jerry`](https://github.com/jbera123/sony-a7c-jerry) (Jerry / `@jbera123`) — α7C FW 2.00 `10-bit 4:2:2`, `zvc_fl4.ko`, and `OpenGate32.mod` research and reference implementation.
- [`PCIEARIA/A6400-Extra-Menu`](https://github.com/PCIEARIA/A6400-Extra-Menu) — Referenced for the 14-byte auto-link chroma guard design in `FHD422.mod`.
- [`ivica00/bionz-x-research`](https://github.com/ivica00/bionz-x-research) — Basis for `pack_smod.py` and `mod_v2.ld` (MIT).
- [`AlphaPrism-dev/emulators`](https://github.com/AlphaPrism-dev/emulators) — `qemu-a7c` offline emulation environment.

See [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and [`NOTICE`](NOTICE) for full attribution details.

---

## 6. License

Original plugin source, binaries, and documentation in this repository are licensed under the **[PolyForm Noncommercial License 1.0.0](LICENSE)** (see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)):

- Permitted for personal learning, research, photography, and noncommercial community sharing.
- **Commercial use is strictly prohibited** (no paid installation, paid tutorials/redistribution, marketplace sales, or stripped-attribution repackaging).
- **Redistribution of prebuilt `.mod` binaries from this repository without written permission is prohibited** (please direct users to this repository's official Releases).
- Redistributions and derivatives must preserve the repository link, `LICENSE`, `NOTICE`, and `THIRD_PARTY_NOTICES.md`.

Sony, α7C, ILCE-7C, and BIONZ X are registered trademarks of Sony Corporation. This is an independent, unofficial community project not affiliated with Sony.

---

## Contact

- 🌏: `iankage`
