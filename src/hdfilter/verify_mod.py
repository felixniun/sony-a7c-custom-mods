#!/usr/bin/env python3
"""Structural check of HDFilter.mod against the mlv2 SMOD v2 loader contract.

Mirrors /home/user/Doubao/chats/38461891813404418/a7c_work/prism-research/tools/native_camera/mlv2
header / hook / RLC1 parsing and cross-checks the hook prologue against the real FW 2.00 libmpr.so.
"""
from __future__ import annotations

import hashlib
import struct
import sys
from pathlib import Path

LIBMPR = Path(
    "/home/user/Doubao/chats/38461891813404418/a7c_work/fw200_official/unpacked/"
    "firmware.tar_unpacked/0700_part_image/dev/nflasha15_unpacked/lib/libmpr.so"
)
HOOK_VADDR = 0x008C1420
HOOK_TARGET = 0x07E37420
REF_LO = 0x07576000
RESUME = REF_LO + 0x008C142C + 1


def fnv1a_32(data: bytes) -> int:
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def main() -> int:
    mod = Path(sys.argv[1] if len(sys.argv) > 1 else "build/HDFilter.mod").read_bytes()
    ok = True

    def check(label: str, cond: bool, extra: str = "") -> None:
        nonlocal ok
        ok = ok and cond
        print(f"[{'ok ' if cond else 'FAIL'}] {label}{(' -> ' + extra) if extra else ''}")

    magic, version, flags, name, code_size, code_fnv, bss_size, on_off, off_off, hook_count = (
        struct.unpack_from("<III32s6I", mod, 0)
    )
    check("magic SMOD", magic == 0x444F4D53, hex(magic))
    check("version 2", version == 2, str(version))
    check("flags RELOC|SUBMENU (0x24)", flags == (4 | 32), hex(flags))
    nm = name.split(b"\x00", 1)[0].decode("utf-8")
    check("name utf-8", nm == "HDF 高光扩散", nm)
    check("code_size 4-aligned", code_size % 4 == 0, str(code_size))

    hdr = 68
    hooks_end = hdr + 40 * hook_count
    code = mod[hooks_end : hooks_end + code_size]
    check("code fnv1a32", fnv1a_32(code) == code_fnv, hex(code_fnv))
    check("bss_size", bss_size == 4096, str(bss_size))
    check("on entry Thumb + inside code", on_off & 1 and on_off < code_size, hex(on_off))
    check("off entry Thumb + inside code", off_off & 1 and off_off < code_size, hex(off_off))
    check("one hook", hook_count == 1, str(hook_count))

    target, patch_size, fixup, orig, tmpl = struct.unpack_from("<IBB2x16s16s", mod, hdr)
    orig_b = orig[:patch_size]
    tmpl_b = tmpl[:patch_size]
    check("hook target", target == HOOK_TARGET, hex(target))
    check("patch size 12", patch_size == 12, str(patch_size))
    check("fixup offset 8", fixup == 8, str(fixup))
    check("template is ldr.w pc,[pc,#4]+nop+nop+word",
          tmpl_b[:8] == bytes.fromhex("dff804f000bf00bf"), tmpl_b[:8].hex())
    entry = struct.unpack_from("<I", tmpl_b, fixup)[0]
    check("entry offset Thumb", entry & 1 == 1 and entry < code_size, hex(entry))

    # cross-check the saved prologue against the real FW 2.00 library
    if LIBMPR.exists():
        lib = LIBMPR.read_bytes()
        real = lib[HOOK_VADDR : HOOK_VADDR + 12]
        check("orig bytes == libmpr.so@0x8c1420", real == orig_b, real.hex())
        check("resume literal == ref+0x8c142d", RESUME == 0x07E3742D, hex(RESUME))
    else:
        print("[warn] libmpr.so not found, skipped prologue cross-check")

    # RLC1 trailer
    rlc = mod[hooks_end + code_size :]
    rlc_magic, nlib, nrel = struct.unpack_from("<IHH", rlc, 0)
    check("RLC1 magic", rlc_magic == 0x31434C52, hex(rlc_magic))
    check("one library", nlib == 1, str(nlib))
    check("one reloc word", nrel == 1, str(nrel))
    lo, hi, libname = struct.unpack_from("<II24s", rlc, 8)
    check("lib name", libname.split(b"\x00", 1)[0] == b"libmpr.so", libname.decode(errors="replace"))
    check("ref range covers hook + resume", lo <= HOOK_TARGET < hi and lo <= RESUME < hi,
          f"{hex(lo)}-{hex(hi)}")
    word = struct.unpack_from("<I", rlc, 8 + 32)[0]
    off, libidx = word & 0x00FFFFFF, word >> 24
    check("reloc word -> libmpr", libidx == 0, str(libidx))
    val = struct.unpack_from("<I", code, off)[0]
    check("relocated literal is the resume address", val == RESUME, hex(val))
    check("RLC fnv", struct.unpack_from("<I", rlc, 8 + 32 + 4 * nrel)[0] == fnv1a_32(rlc[: 8 + 32 + 4 * nrel]))
    rlc_len = 8 + 32 + 4 * nrel + 4
    smnu = rlc[rlc_len:]
    check("SMNU trailer present", len(smnu) >= 12 and struct.unpack_from("<I", smnu, 0)[0] == 0x554E4D53,
          str(len(smnu)))
    if len(smnu) >= 12:
        magic_s, ic, boff, rsv, cfg_off = struct.unpack_from("<IBBHI", smnu, 0)
        check("SMNU 2 items", ic == 2, str(ic))
        check("SMNU bss offset 200 (ui_strength/ui_quality)", boff == 200, str(boff))
        check("SMNU cfg callback Thumb + inside code", (cfg_off & 1) == 1 and cfg_off < code_size, hex(cfg_off))
        item_off = 12
        if len(smnu) >= item_off + ic * 136 + 4:
            oc, dv, lbl = struct.unpack_from("<BB2x24s", smnu, item_off)
            opts = [smnu[item_off + 28 + i * 18 : item_off + 28 + (i + 1) * 18].split(b"\x00", 1)[0].decode("utf-8")
                    for i in range(oc)]
            check("SMNU item strength 3 opts default 2", (oc, dv, lbl.split(b"\x00", 1)[0].decode("utf-8"), opts) ==
                  (3, 1, "强度", ["1 弱", "2 中", "3 强"]), f"{oc} {dv} {lbl!r} {opts}")
            item_off2 = item_off + 136
            oc2, dv2, lbl2 = struct.unpack_from("<BB2x24s", smnu, item_off2)
            opts2 = [smnu[item_off2 + 28 + i * 18 : item_off2 + 28 + (i + 1) * 18].split(b"\x00", 1)[0].decode("utf-8")
                     for i in range(oc2)]
            check("SMNU item quality 4 opts default Q99", (oc2, dv2, lbl2.split(b"\x00", 1)[0].decode("utf-8"), opts2) ==
                  (4, 3, "画质", ["Q92 标准", "Q95 高清", "Q97 超清", "Q99 极清"]), f"{oc2} {dv2} {lbl2!r} {opts2}")
            sm_len = 12 + ic * 136
            check("SMNU fnv", struct.unpack_from("<I", smnu, sm_len)[0] == fnv1a_32(smnu[:sm_len]))
        check("SMNU is final trailer", len(smnu) == 12 + ic * 136 + 4, str(len(smnu)))

    print("sha256", hashlib.sha256(mod).hexdigest(), "size", len(mod))
    print("RESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
