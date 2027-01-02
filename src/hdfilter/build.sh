#!/bin/bash
# Rebuild HDFilter.mod for Sony ILCE-7C FW 2.00 (Thumb-2, SMOD v2).
set -e
cd "$(dirname "$0")"
mkdir -p build

if [ -x /opt/python3.12/bin/python3 ] && /opt/python3.12/bin/python3 -c "import ziglang" 2>/dev/null; then
    CC="/opt/python3.12/bin/python3 -m ziglang cc -target thumb-linux-gnueabi -mcpu=cortex_a5"
    LD="/opt/python3.12/bin/python3 -m ziglang ld.lld"
    PY="/opt/python3.12/bin/python3"
else
    CC="clang --target=thumbv7a-linux-gnueabi -mcpu=cortex-a5 -mthumb"
    LD="ld.lld"
    PY="python3"
fi

$CC -mfloat-abi=softfp -mfpu=vfpv3-d16 \
    -fPIC -O2 -fomit-frame-pointer -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -ffreestanding -fno-builtin -fno-stack-protector -fvisibility=hidden \
    -c -o build/hdf_mod.o src/hdf_mod.c
$CC -fPIC -c -o build/hdf_trampoline.o src/hdf_trampoline.S
$LD -T mod_v2.ld -o build/HDFilter.elf build/hdf_mod.o build/hdf_trampoline.o
$PY pack_smod.py \
    --elf build/HDFilter.elf \
    --name "HDF 高光扩散" \
    --on hdf_on --off hdf_off --bss 4096 \
    --hook 0x07E37420:b0b582b000af044608467960:hdf_hook_write_still \
    --submenu-item "强度:1:1 弱|2 中|3 强" \
    --submenu-item "画质:3:Q92 标准|Q95 高清|Q97 超清|Q99 极清" \
    --submenu-bss-off 200 --submenu-cfg hdf_cfg \
    --reloc-layout reference_layout_fw200.txt \
    --out build/HDFilter.mod
cp build/HDFilter.mod ../HDFilter.mod
sha256sum ../HDFilter.mod
