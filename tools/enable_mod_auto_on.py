#!/usr/bin/env python3
"""Toggle the SMOD v2 AUTO_ON flag (bit 0x08) on a user's local .mod file.

This script modifies only the single flags field at header offset 0x08 without
touching code bytes, relocations, or the FNV-1a code checksum. It exists so users
can enable boot auto-start locally on upstream .mod files they downloaded
themselves, without redistributing upstream precompiled binaries.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import tempfile
from pathlib import Path

SMOD_MAGIC = 0x444F4D53  # b"SMOD"
SMOD_VERSION = 2
SMOD_HEADER_MIN_SIZE = 68

FLAG_RLC1 = 0x04
FLAG_AUTO_ON = 0x08
FLAG_ACTION = 0x10
FLAG_SUBMENU = 0x20


def format_flags(flags: int) -> str:
    names = []
    if flags & FLAG_RLC1:
        names.append("RLC1")
    if flags & FLAG_AUTO_ON:
        names.append("AUTO_ON")
    if flags & FLAG_ACTION:
        names.append("ACTION")
    if flags & FLAG_SUBMENU:
        names.append("SUBMENU")
    extra = flags & ~(FLAG_RLC1 | FLAG_AUTO_ON | FLAG_ACTION | FLAG_SUBMENU)
    if extra:
        names.append(f"0x{extra:x}")
    return f"0x{flags:02x}" + (f" ({'|'.join(names)})" if names else "")


def sha256_hex(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def atomic_write(path: Path, data: bytes) -> None:
    fd, tmp_name = tempfile.mkstemp(prefix=f".{path.name}.", dir=str(path.parent))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp_name, path)
    except Exception:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def patch_mod(
    src: Path,
    dst: Path,
    enable: bool,
    force: bool,
    dry_run: bool,
) -> int:
    raw = bytearray(src.read_bytes())
    if len(raw) < SMOD_HEADER_MIN_SIZE:
        print(f"[ERROR] {src}: file too small ({len(raw)} B < {SMOD_HEADER_MIN_SIZE} B)", file=sys.stderr)
        return 1

    magic, ver, old_flags = struct.unpack_from("<III", raw, 0)
    if magic != SMOD_MAGIC or ver != SMOD_VERSION:
        print(
            f"[ERROR] {src}: not a valid SMOD v2 file (magic=0x{magic:08x}, version={ver})",
            file=sys.stderr,
        )
        return 1

    if enable and (old_flags & FLAG_ACTION) and not force:
        print(
            f"[ERROR] {src}: flags={format_flags(old_flags)} is an ACTION module; "
            "refusing to set AUTO_ON (use --force to override).",
            file=sys.stderr,
        )
        return 1

    new_flags = (old_flags | FLAG_AUTO_ON) if enable else (old_flags & ~FLAG_AUTO_ON)
    old_sha = sha256_hex(bytes(raw))
    action = "enable" if enable else "disable"

    if new_flags == old_flags:
        if dst != src and not dry_run:
            atomic_write(dst, bytes(raw))
        print(f"[SKIP] {src}: AUTO_ON already {action}d (flags={format_flags(old_flags)}, sha256={old_sha})")
        return 0

    struct.pack_into("<I", raw, 8, new_flags)
    new_sha = sha256_hex(bytes(raw))

    if dry_run:
        print(
            f"[DRY-RUN] {src} -> {dst}: flags {format_flags(old_flags)} -> {format_flags(new_flags)} "
            f"(sha256: {old_sha[:12]}... -> {new_sha[:12]}...)"
        )
        return 0

    atomic_write(dst, bytes(raw))
    print(f"[OK] {src} -> {dst}")
    print(f"     flags : {format_flags(old_flags)} -> {format_flags(new_flags)}")
    print(f"     sha256: {old_sha} -> {new_sha}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Enable or disable the SMOD v2 AUTO_ON flag (0x08) on local .mod files."
    )
    parser.add_argument("mods", nargs="+", type=Path, help="Path(s) to SMOD v2 .mod file(s).")
    parser.add_argument(
        "-o", "--output", type=Path, default=None,
        help="Output path (only valid when passing a single input file). Defaults to in-place.",
    )
    parser.add_argument(
        "--disable", action="store_true",
        help="Clear AUTO_ON instead of setting it.",
    )
    parser.add_argument(
        "--force", action="store_true",
        help="Allow setting AUTO_ON even if the ACTION flag (0x10) is set.",
    )
    parser.add_argument(
        "--dry-run", action="store_true",
        help="Show the planned flag change without writing any file.",
    )
    args = parser.parse_args()

    if args.output is not None and len(args.mods) != 1:
        parser.error("--output can only be used with a single input .mod file")

    rc = 0
    for src in args.mods:
        if not src.is_file():
            print(f"[ERROR] {src}: file not found", file=sys.stderr)
            rc = 1
            continue
        dst = args.output if args.output is not None else src
        rc |= patch_mod(src, dst, enable=not args.disable, force=args.force, dry_run=args.dry_run)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
