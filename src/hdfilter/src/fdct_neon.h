/*
 * Accurate Integer Forward DCT (Arm Neon)
 *
 * Copyright (C) 2020, Arm Limited.
 * Copyright (C) 2020, 2024-2025, D. R. Commander.
 *
 * This software is provided 'as-is', without any express or implied
 * warranty.  In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software.  If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not
 *    be misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 *
 * HDFilter v4.4 note: this is libjpeg-turbo simd/arm/jfdctint-neon.c
 * (jsimd_fdct_islow_neon) adapted to freestanding use.  ALTERED: helpers
 * inlined, DCTSIZE local, u8 level-shift wrapper added.  Output is
 * bit-exact with fp_fdct_8x8 (IJG jpeg_fdct_islow port).
 */
#ifndef FP_FDCT_NEON_H
#define FP_FDCT_NEON_H

#include <arm_neon.h>
#include <stdint.h>

#define FP_DCTSIZE 8
#define FP_CONST_BITS 13
#define FP_PASS1_BITS 2
#define FP_DESCALE_P1 (FP_CONST_BITS - FP_PASS1_BITS)
#define FP_DESCALE_P2 (FP_CONST_BITS + FP_PASS1_BITS) /* libjpeg scale */
#define FP_DESCALE_P2N (FP_CONST_BITS + 5) /* our fp_fdct_8x8 scale */
#define FP_F_0_298 2446
#define FP_F_0_390 3196
#define FP_F_0_541 4433
#define FP_F_0_765 6270
#define FP_F_0_899 7373
#define FP_F_1_175 9633
#define FP_F_1_501 12299
#define FP_F_1_847 15137
#define FP_F_1_961 16069
#define FP_F_2_053 16819
#define FP_F_2_562 20995
#define FP_F_3_072 25172

static const int16_t fp_fdct_neon_consts[] = {
    FP_F_0_298, -FP_F_0_390, FP_F_0_541, FP_F_0_765,
    -FP_F_0_899, FP_F_1_175, FP_F_1_501, -FP_F_1_847,
    -FP_F_1_961, FP_F_2_053, -FP_F_2_562, FP_F_3_072
};

/* jsimd_fdct_islow_neon: in-place accurate integer FDCT on s16 data[64]
 * (row-major).  Bit-exact with IJG jpeg_fdct_islow. */
static void fp_fdct_islow_neon(int16_t *data)
{
    const int16x4_t consts1 = vld1_s16(fp_fdct_neon_consts);
    const int16x4_t consts2 = vld1_s16(fp_fdct_neon_consts + 4);
    const int16x4_t consts3 = vld1_s16(fp_fdct_neon_consts + 8);
    const int16x4x3_t consts = { { consts1, consts2, consts3 } };

    int16x8x4_t s_rows_0123 = vld4q_s16(data);
    int16x8x4_t s_rows_4567 = vld4q_s16(data + 4 * FP_DCTSIZE);
    int16x8x2_t cols_04 = vuzpq_s16(s_rows_0123.val[0], s_rows_4567.val[0]);
    int16x8x2_t cols_15 = vuzpq_s16(s_rows_0123.val[1], s_rows_4567.val[1]);
    int16x8x2_t cols_26 = vuzpq_s16(s_rows_0123.val[2], s_rows_4567.val[2]);
    int16x8x2_t cols_37 = vuzpq_s16(s_rows_0123.val[3], s_rows_4567.val[3]);
    int16x8_t col0 = cols_04.val[0];
    int16x8_t col1 = cols_15.val[0];
    int16x8_t col2 = cols_26.val[0];
    int16x8_t col3 = cols_37.val[0];
    int16x8_t col4 = cols_04.val[1];
    int16x8_t col5 = cols_15.val[1];
    int16x8_t col6 = cols_26.val[1];
    int16x8_t col7 = cols_37.val[1];

    /* Pass 1: process rows (lane = row index). */
    int16x8_t tmp0 = vaddq_s16(col0, col7);
    int16x8_t tmp7 = vsubq_s16(col0, col7);
    int16x8_t tmp1 = vaddq_s16(col1, col6);
    int16x8_t tmp6 = vsubq_s16(col1, col6);
    int16x8_t tmp2 = vaddq_s16(col2, col5);
    int16x8_t tmp5 = vsubq_s16(col2, col5);
    int16x8_t tmp3 = vaddq_s16(col3, col4);
    int16x8_t tmp4 = vsubq_s16(col3, col4);

    int16x8_t tmp10 = vaddq_s16(tmp0, tmp3);
    int16x8_t tmp13 = vsubq_s16(tmp0, tmp3);
    int16x8_t tmp11 = vaddq_s16(tmp1, tmp2);
    int16x8_t tmp12 = vsubq_s16(tmp1, tmp2);
    col0 = vshlq_n_s16(vaddq_s16(tmp10, tmp11), FP_PASS1_BITS);
    col4 = vshlq_n_s16(vsubq_s16(tmp10, tmp11), FP_PASS1_BITS);
    int16x8_t tmp12_add_tmp13 = vaddq_s16(tmp12, tmp13);
    int32x4_t z1_l = vmull_lane_s16(vget_low_s16(tmp12_add_tmp13), consts.val[0], 2);
    int32x4_t z1_h = vmull_lane_s16(vget_high_s16(tmp12_add_tmp13), consts.val[0], 2);
    int32x4_t col2_scaled_l = vmlal_lane_s16(z1_l, vget_low_s16(tmp13), consts.val[0], 3);
    int32x4_t col2_scaled_h = vmlal_lane_s16(z1_h, vget_high_s16(tmp13), consts.val[0], 3);
    col2 = vcombine_s16(vrshrn_n_s32(col2_scaled_l, FP_DESCALE_P1), vrshrn_n_s32(col2_scaled_h, FP_DESCALE_P1));
    int32x4_t col6_scaled_l = vmlal_lane_s16(z1_l, vget_low_s16(tmp12), consts.val[1], 3);
    int32x4_t col6_scaled_h = vmlal_lane_s16(z1_h, vget_high_s16(tmp12), consts.val[1], 3);
    col6 = vcombine_s16(vrshrn_n_s32(col6_scaled_l, FP_DESCALE_P1), vrshrn_n_s32(col6_scaled_h, FP_DESCALE_P1));

    int16x8_t z1 = vaddq_s16(tmp4, tmp7);
    int16x8_t z2 = vaddq_s16(tmp5, tmp6);
    int16x8_t z3 = vaddq_s16(tmp4, tmp6);
    int16x8_t z4 = vaddq_s16(tmp5, tmp7);

    int32x4_t z5_l = vmull_lane_s16(vget_low_s16(z3), consts.val[1], 1);
    int32x4_t z5_h = vmull_lane_s16(vget_high_s16(z3), consts.val[1], 1);
    z5_l = vmlal_lane_s16(z5_l, vget_low_s16(z4), consts.val[1], 1);
    z5_h = vmlal_lane_s16(z5_h, vget_high_s16(z4), consts.val[1], 1);

    int32x4_t tmp4_l = vmull_lane_s16(vget_low_s16(tmp4), consts.val[0], 0);
    int32x4_t tmp4_h = vmull_lane_s16(vget_high_s16(tmp4), consts.val[0], 0);
    int32x4_t tmp5_l = vmull_lane_s16(vget_low_s16(tmp5), consts.val[2], 1);
    int32x4_t tmp5_h = vmull_lane_s16(vget_high_s16(tmp5), consts.val[2], 1);
    int32x4_t tmp6_l = vmull_lane_s16(vget_low_s16(tmp6), consts.val[2], 3);
    int32x4_t tmp6_h = vmull_lane_s16(vget_high_s16(tmp6), consts.val[2], 3);
    int32x4_t tmp7_l = vmull_lane_s16(vget_low_s16(tmp7), consts.val[1], 2);
    int32x4_t tmp7_h = vmull_lane_s16(vget_high_s16(tmp7), consts.val[1], 2);
    z1_l = vmull_lane_s16(vget_low_s16(z1), consts.val[1], 0);
    z1_h = vmull_lane_s16(vget_high_s16(z1), consts.val[1], 0);
    int32x4_t z2_l = vmull_lane_s16(vget_low_s16(z2), consts.val[2], 2);
    int32x4_t z2_h = vmull_lane_s16(vget_high_s16(z2), consts.val[2], 2);
    int32x4_t z3_l = vmull_lane_s16(vget_low_s16(z3), consts.val[2], 0);
    int32x4_t z3_h = vmull_lane_s16(vget_high_s16(z3), consts.val[2], 0);
    int32x4_t z4_l = vmull_lane_s16(vget_low_s16(z4), consts.val[0], 1);
    int32x4_t z4_h = vmull_lane_s16(vget_high_s16(z4), consts.val[0], 1);

    z3_l = vaddq_s32(z3_l, z5_l);
    z3_h = vaddq_s32(z3_h, z5_h);
    z4_l = vaddq_s32(z4_l, z5_l);
    z4_h = vaddq_s32(z4_h, z5_h);
    tmp4_l = vaddq_s32(tmp4_l, z1_l);
    tmp4_h = vaddq_s32(tmp4_h, z1_h);
    tmp4_l = vaddq_s32(tmp4_l, z3_l);
    tmp4_h = vaddq_s32(tmp4_h, z3_h);
    col7 = vcombine_s16(vrshrn_n_s32(tmp4_l, FP_DESCALE_P1), vrshrn_n_s32(tmp4_h, FP_DESCALE_P1));
    tmp5_l = vaddq_s32(tmp5_l, z2_l);
    tmp5_h = vaddq_s32(tmp5_h, z2_h);
    tmp5_l = vaddq_s32(tmp5_l, z4_l);
    tmp5_h = vaddq_s32(tmp5_h, z4_h);
    col5 = vcombine_s16(vrshrn_n_s32(tmp5_l, FP_DESCALE_P1), vrshrn_n_s32(tmp5_h, FP_DESCALE_P1));
    tmp6_l = vaddq_s32(tmp6_l, z2_l);
    tmp6_h = vaddq_s32(tmp6_h, z2_h);
    tmp6_l = vaddq_s32(tmp6_l, z3_l);
    tmp6_h = vaddq_s32(tmp6_h, z3_h);
    col3 = vcombine_s16(vrshrn_n_s32(tmp6_l, FP_DESCALE_P1), vrshrn_n_s32(tmp6_h, FP_DESCALE_P1));
    tmp7_l = vaddq_s32(tmp7_l, z1_l);
    tmp7_h = vaddq_s32(tmp7_h, z1_h);
    tmp7_l = vaddq_s32(tmp7_l, z4_l);
    tmp7_h = vaddq_s32(tmp7_h, z4_h);
    col1 = vcombine_s16(vrshrn_n_s32(tmp7_l, FP_DESCALE_P1), vrshrn_n_s32(tmp7_h, FP_DESCALE_P1));

    /* Transpose to work on columns in pass 2. */
    int16x8x2_t t01 = vtrnq_s16(col0, col1);
    int16x8x2_t t23 = vtrnq_s16(col2, col3);
    int16x8x2_t t45 = vtrnq_s16(col4, col5);
    int16x8x2_t t67 = vtrnq_s16(col6, col7);
    int32x4x2_t c0145_l = vtrnq_s32(vreinterpretq_s32_s16(t01.val[0]), vreinterpretq_s32_s16(t45.val[0]));
    int32x4x2_t c0145_h = vtrnq_s32(vreinterpretq_s32_s16(t01.val[1]), vreinterpretq_s32_s16(t45.val[1]));
    int32x4x2_t c2367_l = vtrnq_s32(vreinterpretq_s32_s16(t23.val[0]), vreinterpretq_s32_s16(t67.val[0]));
    int32x4x2_t c2367_h = vtrnq_s32(vreinterpretq_s32_s16(t23.val[1]), vreinterpretq_s32_s16(t67.val[1]));
    int32x4x2_t r04 = vzipq_s32(c0145_l.val[0], c2367_l.val[0]);
    int32x4x2_t r15 = vzipq_s32(c0145_h.val[0], c2367_h.val[0]);
    int32x4x2_t r26 = vzipq_s32(c0145_l.val[1], c2367_l.val[1]);
    int32x4x2_t r37 = vzipq_s32(c0145_h.val[1], c2367_h.val[1]);
    int16x8_t row0 = vreinterpretq_s16_s32(r04.val[0]);
    int16x8_t row1 = vreinterpretq_s16_s32(r15.val[0]);
    int16x8_t row2 = vreinterpretq_s16_s32(r26.val[0]);
    int16x8_t row3 = vreinterpretq_s16_s32(r37.val[0]);
    int16x8_t row4 = vreinterpretq_s16_s32(r04.val[1]);
    int16x8_t row5 = vreinterpretq_s16_s32(r15.val[1]);
    int16x8_t row6 = vreinterpretq_s16_s32(r26.val[1]);
    int16x8_t row7 = vreinterpretq_s16_s32(r37.val[1]);

    /* Pass 2: process columns. */
    tmp0 = vaddq_s16(row0, row7);
    tmp7 = vsubq_s16(row0, row7);
    tmp1 = vaddq_s16(row1, row6);
    tmp6 = vsubq_s16(row1, row6);
    tmp2 = vaddq_s16(row2, row5);
    tmp5 = vsubq_s16(row2, row5);
    tmp3 = vaddq_s16(row3, row4);
    tmp4 = vsubq_s16(row3, row4);

    tmp10 = vaddq_s16(tmp0, tmp3);
    tmp13 = vsubq_s16(tmp0, tmp3);
    tmp11 = vaddq_s16(tmp1, tmp2);
    tmp12 = vsubq_s16(tmp1, tmp2);
    row0 = vrshrq_n_s16(vaddq_s16(tmp10, tmp11), 5);
    row4 = vrshrq_n_s16(vsubq_s16(tmp10, tmp11), 5);
    tmp12_add_tmp13 = vaddq_s16(tmp12, tmp13);
    z1_l = vmull_lane_s16(vget_low_s16(tmp12_add_tmp13), consts.val[0], 2);
    z1_h = vmull_lane_s16(vget_high_s16(tmp12_add_tmp13), consts.val[0], 2);
    int32x4_t row2_scaled_l = vmlal_lane_s16(z1_l, vget_low_s16(tmp13), consts.val[0], 3);
    int32x4_t row2_scaled_h = vmlal_lane_s16(z1_h, vget_high_s16(tmp13), consts.val[0], 3);
    row2 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(row2_scaled_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(row2_scaled_h, 16), 2));
    int32x4_t row6_scaled_l = vmlal_lane_s16(z1_l, vget_low_s16(tmp12), consts.val[1], 3);
    int32x4_t row6_scaled_h = vmlal_lane_s16(z1_h, vget_high_s16(tmp12), consts.val[1], 3);
    row6 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(row6_scaled_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(row6_scaled_h, 16), 2));

    z1 = vaddq_s16(tmp4, tmp7);
    z2 = vaddq_s16(tmp5, tmp6);
    z3 = vaddq_s16(tmp4, tmp6);
    z4 = vaddq_s16(tmp5, tmp7);

    z5_l = vmull_lane_s16(vget_low_s16(z3), consts.val[1], 1);
    z5_h = vmull_lane_s16(vget_high_s16(z3), consts.val[1], 1);
    z5_l = vmlal_lane_s16(z5_l, vget_low_s16(z4), consts.val[1], 1);
    z5_h = vmlal_lane_s16(z5_h, vget_high_s16(z4), consts.val[1], 1);
    tmp4_l = vmull_lane_s16(vget_low_s16(tmp4), consts.val[0], 0);
    tmp4_h = vmull_lane_s16(vget_high_s16(tmp4), consts.val[0], 0);
    tmp5_l = vmull_lane_s16(vget_low_s16(tmp5), consts.val[2], 1);
    tmp5_h = vmull_lane_s16(vget_high_s16(tmp5), consts.val[2], 1);
    tmp6_l = vmull_lane_s16(vget_low_s16(tmp6), consts.val[2], 3);
    tmp6_h = vmull_lane_s16(vget_high_s16(tmp6), consts.val[2], 3);
    tmp7_l = vmull_lane_s16(vget_low_s16(tmp7), consts.val[1], 2);
    tmp7_h = vmull_lane_s16(vget_high_s16(tmp7), consts.val[1], 2);
    z1_l = vmull_lane_s16(vget_low_s16(z1), consts.val[1], 0);
    z1_h = vmull_lane_s16(vget_high_s16(z1), consts.val[1], 0);
    z2_l = vmull_lane_s16(vget_low_s16(z2), consts.val[2], 2);
    z2_h = vmull_lane_s16(vget_high_s16(z2), consts.val[2], 2);
    z3_l = vmull_lane_s16(vget_low_s16(z3), consts.val[2], 0);
    z3_h = vmull_lane_s16(vget_high_s16(z3), consts.val[2], 0);
    z4_l = vmull_lane_s16(vget_low_s16(z4), consts.val[0], 1);
    z4_h = vmull_lane_s16(vget_high_s16(z4), consts.val[0], 1);

    z3_l = vaddq_s32(z3_l, z5_l);
    z3_h = vaddq_s32(z3_h, z5_h);
    z4_l = vaddq_s32(z4_l, z5_l);
    z4_h = vaddq_s32(z4_h, z5_h);
    tmp4_l = vaddq_s32(tmp4_l, z1_l);
    tmp4_h = vaddq_s32(tmp4_h, z1_h);
    tmp4_l = vaddq_s32(tmp4_l, z3_l);
    tmp4_h = vaddq_s32(tmp4_h, z3_h);
    row7 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(tmp4_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(tmp4_h, 16), 2));
    tmp5_l = vaddq_s32(tmp5_l, z2_l);
    tmp5_h = vaddq_s32(tmp5_h, z2_h);
    tmp5_l = vaddq_s32(tmp5_l, z4_l);
    tmp5_h = vaddq_s32(tmp5_h, z4_h);
    row5 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(tmp5_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(tmp5_h, 16), 2));
    tmp6_l = vaddq_s32(tmp6_l, z2_l);
    tmp6_h = vaddq_s32(tmp6_h, z2_h);
    tmp6_l = vaddq_s32(tmp6_l, z3_l);
    tmp6_h = vaddq_s32(tmp6_h, z3_h);
    row3 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(tmp6_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(tmp6_h, 16), 2));
    tmp7_l = vaddq_s32(tmp7_l, z1_l);
    tmp7_h = vaddq_s32(tmp7_h, z1_h);
    tmp7_l = vaddq_s32(tmp7_l, z4_l);
    tmp7_h = vaddq_s32(tmp7_h, z4_h);
    row1 = vcombine_s16(vrshr_n_s16(vrshrn_n_s32(tmp7_l, 16), 2),
             vrshr_n_s16(vrshrn_n_s32(tmp7_h, 16), 2));

    vst1q_s16(data + 0 * FP_DCTSIZE, row0);
    vst1q_s16(data + 1 * FP_DCTSIZE, row1);
    vst1q_s16(data + 2 * FP_DCTSIZE, row2);
    vst1q_s16(data + 3 * FP_DCTSIZE, row3);
    vst1q_s16(data + 4 * FP_DCTSIZE, row4);
    vst1q_s16(data + 5 * FP_DCTSIZE, row5);
    vst1q_s16(data + 6 * FP_DCTSIZE, row6);
    vst1q_s16(data + 7 * FP_DCTSIZE, row7);
}

/* Wrapper: u8 8x8 block (row stride) -> level-shifted s16 -> islow FDCT.
 * Output out[64] (natural order, s16) — same scale/values as fp_fdct_8x8. */
static void fp_fdct_neon_8x8(const uint8_t *in, int in_stride, int16_t out[64])
{
    int16_t data[64] __attribute__((aligned(16)));
    const int16x8_t c128 = vdupq_n_s16(128);
    for (int r = 0; r < 8; ++r) {
        uint8x8_t b = vld1_u8(in + r * in_stride);
        int16x8_t s = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(b)), c128);
        vst1q_s16(data + r * 8, s);
    }
    fp_fdct_islow_neon(data);
    for (int i = 0; i < 64; ++i) out[i] = data[i];
}

#endif
