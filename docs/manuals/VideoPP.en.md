# `VideoPP.mod` v2.0 (Unified `SMNU` Auto Picture Profile / LUT Switcher)

[中文](VideoPP.md) | **English**

- **Final Version**: `VideoPP.mod` **v2.0** (`7,152 B`, `flags=0x28` **`SMNU + AUTO_ON`** on `MENU`; merges former `VideoPPSlot.mod` — **do not install `VideoPPSlot.mod`**)
- **Menu Entry**: Page 7 `Mods` → `视频自动PP >` (submenu contains only `目标PP: PP10|PP9|PP8`; `LookPicker` LUT is always paused automatically in movie mode / while recording and restored on exit)
- **Source**: [`src/video_pp.c`](../../src/video_pp.c)
- **v2.0 Safety Hardening**: Removed `SYS_NANOSLEEP` (replaced with atomic `in_hook` + `sched_yield`), removed runtime RWX trampoline page and `video_pp.shm`, removed obsolete `look_picker.log` polling, zero logging by default, zero `Backup.bin` writes.

## Key Features

1. **Movie mode (`Movie`)**: Switching the dial to Movie (including cold booting in Movie mode) automatically enables the target PP (default `PP10 HLG`) and cleanly bypasses the `LookPicker` LUT via `zvc_fl4.ko` magic FD `0x7e58`. Leaving Movie mode restores `PP Off + original LUT On`.
2. **Still / `S&Q` / `MR` quick-record button**: No interference while idle; temporarily sets `PP On + LUT Off` during recording and restores automatically on stop.
3. **Hot-switchable target PP**: Open `MENU → Mods → 视频自动PP >` and select **`PP10` / `PP9` / `PP8`**. Changing it while in Movie mode applies asynchronously in the background without blocking the UI thread.
4. **Native icon sync & zero flash writes**: Reads your camera's actual configured `PP10/9/8` parameters and syncs native LCD/EVF `PP10/9/8` icons and Gamma Display Assist with **zero flash / zero `Backup.bin` writes**.
5. **Smart restore**: If you had manually enabled a PP beforehand, exiting/stopping will not force it off; opening `LookPicker` inside Movie mode automatically allows live filter preview.

## Rollback

Delete `SD:/mods/VideoPP.mod` and cold reboot (also remove any leftover `VideoPPSlot.mod` to free a plugin slot).

---

## Related Documentation

- [Source](../../src/video_pp.c) · [Build Script](../../src/build_video_pp.py)
