# `RecFrame.mod` (Solid Red Recording Tally Border)

[中文](RecFrame.md) | **English**

- **Final Version**: **v4.2** (`9,328 B`, `flags=0x08`, headless auto-start)
- **Source**: [`src/rec_frame.c`](../../src/rec_frame.c)
- **Build Script**: [`src/build_rec_frame.py`](../../src/build_rec_frame.py)

## Key Features

- **Appearance**: Sony 4th-gen-style solid red border (`#E51A1A`, 100% opaque, `6 px` thick, seamlessly closed corners).
- **Visibility**: Shown while recording; automatically hidden on stop, inside `MENU`, or during playback. Adapts automatically to LCD / EVF resolution.
- **Zero-conflict design**: Uses an independent overlay layer `A7C_RECFRAME_MASK_V1` (touch pass-through) and hooks `libMWF.so + 0x043b18`, leaving `ShutterSound.mod`'s exclusive `libObj.so + 0x013d0264` untouched.

## Optional Configuration (No Rebuild Required)

Create `RECFRAME.CFG` at the root of the SD card with a single line of key-value pairs (takes effect after cold reboot):

```text
thick=6 alpha=255 tint=0 demo=0
```

- `thick`: `2`–`24` (border width in pixels)
- `alpha`: `0`–`255` (opacity)
- `tint`: `0`–`180` (top red bar opacity; `0` disables)
- `demo`: `0` recording only / `1` always-on preview

## Rollback

Delete `SD:/mods/RecFrame.mod` and cold reboot.

---

## Related Documentation

- [Source](../../src/rec_frame.c) · [Build Script](../../src/build_rec_frame.py)
