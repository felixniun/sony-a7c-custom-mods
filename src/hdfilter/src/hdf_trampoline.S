/*
 * Thumb-2 trampoline replaying the 12-byte prologue of MprIf::WriteStill (FW 2.00)
 * before jumping to the original function body + 12.
 *
 * Hooked instruction bytes at libmpr.so vaddr 0x008C1420:
 *   +00: b0 b5   push {r4, r5, r7, lr}
 *   +02: 82 b0   sub sp, #8
 *   +04: 00 af   add r7, sp, #0
 *   +06: 04 46   mov r4, r0
 *   +08: 08 46   mov r0, r1
 *   +10: 79 60   str r1, [r7, #4]
 */
    .syntax unified
    .thumb
    .section .text
    .balign 4
    .globl hdf_orig_write_still
    .hidden hdf_orig_write_still
    .thumb_func
hdf_orig_write_still:
    .short 0xb5b0, 0xb082, 0xaf00, 0x4604, 0x4608, 0x6079
    ldr.w pc, [pc, #0]
    /* libmpr.so ref base 0x07576000 + vaddr 0x008C142C + 1 (Thumb) */
    .word 0x07E3742D
    /* Never executed: only closes the '$d' mapping region so pack_smod sees a 4-byte
     * literal pool instead of a >256-byte data blob. */
    .balign 4
    bx lr
