#!/usr/bin/env python3
"""Compile rec_frame.c into standalone SMOD v2 RecFrame.mod (flags=0x08 headless auto-start)."""

import hashlib
import pathlib
import struct
import subprocess
import tempfile

SRC_DIR = pathlib.Path(__file__).resolve().parent
OUT_DIR = SRC_DIR.parent / "build"


def fnv1a_32(data: bytes) -> int:
    h = 0x811C9DC5
    for x in data:
        h ^= x
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    c_path = SRC_DIR / "rec_frame.c"

    with tempfile.TemporaryDirectory(prefix="rec-frame-build-") as td:
        scratch = pathlib.Path(td)
        o_path = scratch / "rec_frame.o"
        ld_path = scratch / "rec_frame.ld"
        elf_path = scratch / "rec_frame.elf"

        ld_path.write_text("""
ENTRY(on_off)
SECTIONS {
  . = 0x0;
  .text : ALIGN(4) { *(.text.entry) *(.text*) }
  .rodata : ALIGN(4) { *(.rodata*) }
  . = ALIGN(4);
  _code_end = .;
  .data : ALIGN(4) { *(.data*) }
  .bss (NOLOAD) : ALIGN(4) { *(.bss*) *(COMMON) }
  . = ALIGN(16);
  _bss_end = .;
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) *(.got*) *(.plt*) }
}
""")

        subprocess.check_call([
            "clang", "--target=thumbv7a-linux-gnueabi", "-mcpu=cortex-a5", "-mthumb", "-mfloat-abi=soft",
            "-Os", "-fPIC", "-fvisibility=hidden", "-fomit-frame-pointer", "-ffreestanding", "-nostdlib",
            "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-jump-tables",
            "-Wall", "-Wextra", "-Werror", "-c", str(c_path), "-o", str(o_path),
        ])

        subprocess.check_call(["ld.lld", "-T", str(ld_path), "-o", str(elf_path), str(o_path)])

        syms_out = subprocess.check_output(["llvm-objdump", "-t", str(elf_path)]).decode()
        syms = {}
        for line in syms_out.splitlines():
            if "*UND*" in line:
                raise RuntimeError(f"Undefined symbol found: {line}")
            parts = line.split()
            if len(parts) >= 4:
                try:
                    addr = int(parts[0], 16)
                except ValueError:
                    continue
                syms[parts[-1]] = addr

        sec_out = subprocess.check_output(["llvm-objdump", "-h", str(elf_path)]).decode()
        for line in sec_out.splitlines():
            parts = line.split()
            if len(parts) >= 3 and parts[1] == ".data":
                data_sz = int(parts[2], 16)
                assert data_sz == 0, f"Unexpected non-empty .data section: {data_sz:#x}"

        elf = elf_path.read_bytes()
        e_phoff, = struct.unpack_from("<I", elf, 28)
        e_phentsize, e_phnum = struct.unpack_from("<HH", elf, 42)
        code_end = syms["_code_end"]
        bss_end = syms["_bss_end"]
        bss_size = bss_end - code_end

        code = bytearray(code_end)
        for i in range(e_phnum):
            p_type, p_offset, p_vaddr, _p_paddr, p_filesz, _p_memsz = struct.unpack_from(
                "<IIIIII", elf, e_phoff + i * e_phentsize
            )
            if p_type == 1 and p_filesz > 0:
                assert p_vaddr + p_filesz <= code_end
                code[p_vaddr : p_vaddr + p_filesz] = elf[p_offset : p_offset + p_filesz]

        while len(code) % 4 != 0:
            code += b"\x00"
        code_bytes = bytes(code)
        assert len(code_bytes) + bss_size <= 0x100000

        on_off = syms["on_off"] | 1
        assert (on_off & 1) == 1
        assert (syms["rf_add_param_hook"] & 1) == 0
        name = b"RecFrame".ljust(32, b"\x00")
        fnv = fnv1a_32(code_bytes)
        flags = 0x08  # AUTO_ON=1, ACTION=0, RLC1=0 (headless auto-start at boot)

        hdr = struct.pack(
            "<III32sIIIIII",
            0x444F4D53, 2, flags, name, len(code_bytes), fnv, bss_size, on_off, on_off, 0,
        )
        mod_bytes = hdr + code_bytes

    out_path = OUT_DIR / "RecFrame.mod"
    out_path.write_bytes(mod_bytes)
    sha = hashlib.sha256(mod_bytes).hexdigest()
    print(f"BUILT {out_path} ({len(mod_bytes)} B, code={len(code_bytes):#x}, bss={bss_size:#x}, on_fn={on_off:#x}, off_fn={on_off:#x}, fnv={fnv:#010x}, sha256={sha})")


if __name__ == "__main__":
    main()
