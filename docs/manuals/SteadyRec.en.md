# `SteadyRec.mod` (Auto SteadyShot Off During Recording)

[中文](SteadyRec.md) | **English**

- **Final Version**: **v1.2** (`3,428 B`, `flags=0x08` auto-on on `MENU`)
- **Status**: `SYS_NANOSLEEP` completely removed (replaced with atomic `in_hook` + `sched_yield` quiet wait); switched to `GetObjIf(8)` and trimmed to 2 GOT slots (`libMWF+0x043b18`, `libObj+0x013d09d8`); zero logging by default. Pending cold-reboot re-verification.
- **Source**: [`src/steady_rec.c`](../../src/steady_rec.c)
- **Build Script**: [`src/build_steady_rec.py`](../../src/build_steady_rec.py)

## Behavior

| Scenario | Action |
| :--- | :--- |
| Recording starts (SteadyShot was **ON**) | Automatically sends movie + still/menu sync **OFF** commands |
| Recording starts (SteadyShot was already **OFF**) | Leaves it off without intervention |
| Recording stops (or menu/playback/USB/shutter) | Restores **ON** only if it was turned off by this plugin |
| Manual toggle during recording | Monitors `key=0x95d4` in real time and updates user preference |

## v1.2 Fixes & `Backup.bin` Warning

- Removed `SYS_NANOSLEEP` to eliminate CPU 2/3 freeze risk when disabling the plugin.
- Uses `libObj.so + 0x0034d60c` (`GetObjIf(8)`) to obtain `obj_if_8`, freeing the `libObj+0x013cf434` GOT slot.
- **⚠️ `Backup.bin` write notice**: Disassembly of `libObj.so` confirmed that `0x3100:0x7560` writes the SteadyShot state to `/setting/Backup.bin` inside the `ModelMovieRec` callback (`0x64d9a0 → 0x661374 → 0x661314 → Bkup_Write@0x109d68`). If power is lost mid-recording, SteadyShot remains OFF and must be re-enabled manually in the stock menu after reboot.

## Troubleshooting & Rollback

- Default builds emit zero logs (`-DDEBUG_LOG` enables an 8 KiB capped log at `/tmp_bt/mods/steady_rec.log`).
- Delete `SD:/mods/SteadyRec.mod` and cold reboot to revert.

---

## Related Documentation

- [Source](../../src/steady_rec.c) · [Build Script](../../src/build_steady_rec.py)
