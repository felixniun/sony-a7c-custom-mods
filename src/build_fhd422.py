#!/usr/bin/env python3
"""Compile FHD422.mod (SMOD v2 + SMNU submenu, AUTO_ON, default Raw UYVY) for Sony ILCE-7C FW 2.00."""

import hashlib
import pathlib
import struct
import subprocess
import sys
import tempfile

SRC_DIR = pathlib.Path(__file__).resolve().parent
SRC = SRC_DIR / "fhd422.c"
LD_SCRIPT = SRC_DIR / "smod" / "mod_v2.ld"
PACK_SMOD = SRC_DIR / "smod" / "pack_smod.py"
OUT_DIR = SRC_DIR.parent / "build"


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out_mod = OUT_DIR / "FHD422.mod"

    with tempfile.TemporaryDirectory(prefix="fhd422-build-") as td:
        scratch = pathlib.Path(td)
        o_path = scratch / "fhd422.o"
        elf_path = scratch / "fhd422.elf"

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

        subprocess.check_call(["ld.lld", "--build-id=none", "-T", str(LD_SCRIPT), "-o", str(elf_path), str(o_path)])

        syms_out = subprocess.check_output(["llvm-objdump", "-t", str(elf_path)]).decode()
        assert "*UND*" not in syms_out, f"Undefined symbols!\n{syms_out}"
        dis_out = subprocess.check_output(["llvm-objdump", "-d", str(elf_path)]).decode()
        for bad in ("<memcpy>", "<memset>", "<__aeabi_"):
            assert bad not in dis_out, f"Unexpected runtime helper {bad}!"

        pack_cmd = [
            sys.executable, str(PACK_SMOD),
            "--elf", str(elf_path),
            "--name", "FHD 10b 4:2:2",
            "--on", "fhd422_life",
            "--off", "fhd422_life",
            "--auto-on",
            "--bss", "64",
            "--submenu-item", "Path:0:Raw UYVY|Z90 DPCM",
            "--submenu-item", "GOP:0:Stock|Short no-B|Short",
            "--submenu-bss-off", "0",
            "--submenu-cfg", "fhd422_cfg",
            "--out", str(out_mod),
        ]
        pack_json = subprocess.check_output(pack_cmd).decode()
        print(pack_json.strip())

    mod_bytes = out_mod.read_bytes()
    magic, ver, flags = struct.unpack_from("<III", mod_bytes, 0)
    assert magic == 0x444F4D53 and ver == 2 and flags == 0x28, f"Bad header: {magic:#x} {ver} {flags}"
    sha = hashlib.sha256(mod_bytes).hexdigest()
    print(f"BUILT {out_mod} ({len(mod_bytes)} B, flags=0x{flags:02x}, sha256={sha})")


if __name__ == "__main__":
    main()
