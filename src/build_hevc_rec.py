#!/usr/bin/env python3
"""Compile HevcRec.mod v0.23 (SMOD v2 + SMNU 4-mode Hybrid H.265 8-bit 4:2:0 + 1080p60p/50p + Cine422 coexistence) for ILCE-7C FW 2.00."""

import hashlib
import pathlib
import re
import struct
import subprocess
import sys

PROJ = pathlib.Path("/home/ian/IT/project/a7c-fw2.00")
SRC = PROJ / "custom" / "src" / "hevc_rec.c"
LD_SCRIPT = PROJ / "422clone" / "src" / "mlv2" / "mod_v2.ld"
PACK_SMOD = PROJ / "422clone" / "src" / "mlv2" / "pack_smod.py"
VERIFY_ABI = PROJ / "collab-private-pr" / "tools" / "verify_elf_abi.py"
SCRATCH = pathlib.Path("/tmp/hevc-rec-build")
OUT_DIR = PROJ / "custom" / "hevc-rec-stage"

SCRATCH.mkdir(parents=True, exist_ok=True)
OUT_DIR.mkdir(parents=True, exist_ok=True)


def main():
    o_path = SCRATCH / "hevc_rec.o"
    elf_path = SCRATCH / "hevc_rec.elf"
    out_mod = OUT_DIR / "HevcRec.mod"

    cmd = [
        "clang", "--target=thumbv7a-linux-gnueabi", "-mcpu=cortex-a5", "-mthumb", "-mfloat-abi=soft",
        "-Os", "-fPIC", "-fvisibility=hidden", "-fomit-frame-pointer", "-ffreestanding",
        "-fno-builtin", "-nostdlib", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
        "-fno-jump-tables", "-Wall", "-Wextra", "-Werror",
        "-c", str(SRC), "-o", str(o_path),
    ]
    subprocess.check_call(cmd)

    rel_out = subprocess.check_output(["llvm-objdump", "-r", str(o_path)]).decode()
    for bad in ("R_ARM_GOT", "R_ARM_ABS32", "R_ARM_TARGET1", "R_ARM_PLT32", "R_ARM_JUMP_SLOT", "R_ARM_GLOB_DAT"):
        assert bad not in rel_out, f"Forbidden relocation {bad}!\n{rel_out}"

    if VERIFY_ABI.exists():
        subprocess.check_call([sys.executable, str(VERIFY_ABI), "--mode", "reloc", str(o_path)])

    subprocess.check_call([
        "ld.lld", "--build-id=none", "-e", "hevc_rec_life",
        "-T", str(LD_SCRIPT), "-o", str(elf_path), str(o_path),
    ])

    if VERIFY_ABI.exists():
        subprocess.check_call([sys.executable, str(VERIFY_ABI), "--mode", "exec", str(elf_path)])

    syms_out = subprocess.check_output(["llvm-objdump", "-t", str(elf_path)]).decode()
    assert "*UND*" not in syms_out, f"Undefined symbols!\n{syms_out}"
    dis_out = subprocess.check_output(["llvm-objdump", "-d", str(elf_path)]).decode()
    for bad in ("<memcpy>", "<memset>", "<__aeabi_"):
        assert bad not in dis_out, f"Unexpected libc/soft-float helper {bad}!"
    vfp = re.findall(r"\t(v[a-z0-9.]+)\b", dis_out)
    assert not vfp, f"VFP/NEON instructions found: {sorted(set(vfp))}"
    segs = subprocess.check_output(["llvm-readelf", "-l", str(elf_path)]).decode()
    assert "RWE" not in segs and "RWX" not in segs, f"RWX segment found!\n{segs}"

    src_text = SRC.read_text()
    def src_const(name):
        m = re.search(rf"#define\s+{name}\s+0x([0-9a-fA-F]+)u\b", src_text)
        assert m, f"Missing source constant {name}"
        return int(m.group(1), 16)

    off_mpr_assert = src_const("GOT_MPR_ASSERT_OFF")
    assert off_mpr_assert == 0x00C48FE4, f"GOT_MPR_ASSERT_OFF mismatch: {off_mpr_assert:#x}"
    assert 0x00C4817C <= off_mpr_assert and off_mpr_assert + 4 <= 0x15403C0,         f"{off_mpr_assert:#x} outside libmpr.so RW [0xc4817c, 0x15403c0)"
    off_play_movie = src_const("OFF_OBJ_GOT_PLAY_MOVIE")
    assert off_play_movie == 0x013D154C, f"OFF_OBJ_GOT_PLAY_MOVIE mismatch: {off_play_movie:#x}"
    assert 0x01360000 <= off_play_movie and off_play_movie + 4 <= 0x01400000,         f"{off_play_movie:#x} outside libObj.so RW [0x1360000, 0x1400000)"
    off_setrecq = src_const("GOT_OBJ_SETRECQ_OFF")
    assert off_setrecq == 0x013D0B4C, f"GOT_OBJ_SETRECQ_OFF mismatch: {off_setrecq:#x}"
    assert 0x01360000 <= off_setrecq and off_setrecq + 4 <= 0x01400000,         f"{off_setrecq:#x} outside libObj.so RW [0x1360000, 0x1400000)"

    pack_cmd = [
        sys.executable, str(PACK_SMOD),
        "--elf", str(elf_path),
        "--name", "H265 Video v0.23",
        "--on", "hevc_rec_life",
        "--off", "hevc_rec_life",
        "--bss", "8192",
        "--submenu-item", "Mode:2:Dry-Run (Log)|Mux-Only HEVC|Hybrid HEVC|Hybrid+PreRec",
        "--submenu-item", "4K Bitrate:0:Auto Save|40M MaxSave|45M Balanced|60M High|75M HQ|100M Master",
        "--submenu-item", "OSD Banner:0:Off|On",
        "--submenu-item", "Target:0:4K+1080p60/50|4K Only|1080p60/50 Only",
        "--submenu-item", "1080p Rate:0:50M Stock|25M|35M|75M|100M",
        "--submenu-bss-off", "0",
        "--submenu-cfg", "hevc_rec_cfg",
        "--out", str(out_mod),
    ]
    pack_json = subprocess.check_output(pack_cmd).decode()
    print(pack_json.strip())

    mod_bytes = out_mod.read_bytes()
    magic, ver, flags = struct.unpack_from("<III", mod_bytes, 0)
    assert magic == 0x444F4D53 and ver == 2 and flags == 0x20, f"Bad header: {magic:#x} {ver} {flags:#x}"
    assert b"/tmp/" not in mod_bytes and b"Backup.bin" not in mod_bytes
    assert b"/tmp_bt/mods/hevc_rec.log" in mod_bytes
    sha = hashlib.sha256(mod_bytes).hexdigest()
    print(f"BUILT {out_mod} ({len(mod_bytes)} B, flags=0x{flags:02x}, sha256={sha})")


if __name__ == "__main__":
    main()
