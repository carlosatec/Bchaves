/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Secp256k1 elliptic curve arithmetic optimized for AVX512.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#if defined(__AVX512F__)

#include <immintrin.h>
#include <cstdint>
#include <cstddef>
#include "core/secp256k1_reduce.hpp"

namespace bchaves::core::secp256k1_avx512 {

typedef __m512i fe_avx512[4];

struct ProjectivePoint {
    fe_avx512 x;
    fe_avx512 y;
    fe_avx512 z;
};

inline void mul64x64_full(__m512i a, __m512i b, __m512i& r_lo, __m512i& r_hi) {
    __m512i mask32 = _mm512_set1_epi64(0xFFFFFFFFULL);
    __m512i a_lo = _mm512_and_si512(a, mask32);
    __m512i a_hi = _mm512_srli_epi64(a, 32);
    __m512i b_lo = _mm512_and_si512(b, mask32);
    __m512i b_hi = _mm512_srli_epi64(b, 32);

    __m512i ll = _mm512_mul_epu32(a_lo, b_lo);
    __m512i lh = _mm512_mul_epu32(a_lo, b_hi);
    __m512i hl = _mm512_mul_epu32(a_hi, b_lo);
    __m512i hh = _mm512_mul_epu32(a_hi, b_hi);

    __m512i mid = _mm512_add_epi64(lh, hl);
    __mmask8 mid_carry = _mm512_cmplt_epu64_mask(mid, lh);
    __m512i mid_lo = _mm512_slli_epi64(mid, 32);
    __m512i mid_hi = _mm512_mask_add_epi64(_mm512_srli_epi64(mid, 32), mid_carry, _mm512_srli_epi64(mid, 32), _mm512_set1_epi64(1ULL << 32));

    r_lo = _mm512_add_epi64(ll, mid_lo);
    __mmask8 carry_mask = _mm512_cmplt_epu64_mask(r_lo, ll);

    r_hi = _mm512_add_epi64(hh, mid_hi);
    r_hi = _mm512_mask_add_epi64(r_hi, carry_mask, r_hi, _mm512_set1_epi64(1));
}

inline __mmask8 add_avx512_carry(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    const __m512i one = _mm512_set1_epi64(1);
    const __m512i zero = _mm512_setzero_si512();
    __mmask8 carry = 0;
    for (int i = 0; i < 4; ++i) {
        __m512i s0 = _mm512_add_epi64(a[i], b[i]);
        __m512i sum = _mm512_mask_add_epi64(s0, carry, s0, one);

        __mmask8 c0 = _mm512_cmplt_epu64_mask(s0, a[i]);
        __mmask8 c1 = _mm512_cmpeq_epu64_mask(sum, zero) & carry;
        carry = c0 | c1;
        r[i] = sum;
    }
    return carry;
}

inline void add_avx512(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    (void)add_avx512_carry(r, a, b);
}

inline __mmask8 sub_avx512_borrow(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    const __m512i one = _mm512_set1_epi64(1);
    const __m512i zero = _mm512_setzero_si512();
    __mmask8 borrow = 0;
    for (int i = 0; i < 4; ++i) {
        __m512i d0 = _mm512_sub_epi64(a[i], b[i]);
        __m512i diff = _mm512_mask_sub_epi64(d0, borrow, d0, one);

        __mmask8 b0 = _mm512_cmplt_epu64_mask(a[i], b[i]);
        __mmask8 b1 = _mm512_cmpeq_epu64_mask(d0, zero) & borrow;
        borrow = b0 | b1;
        r[i] = diff;
    }
    return borrow;
}

inline void sub_avx512(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    (void)sub_avx512_borrow(r, a, b);
}

inline void reduce_canonical_avx512(fe_avx512& r) {
    const __m512i zero = _mm512_setzero_si512();
    fe_avx512 c_vec = { _mm512_set1_epi64(0x1000003D1ULL), zero, zero, zero };
    fe_avx512 rp;
    __mmask8 ge_p = add_avx512_carry(rp, r, c_vec);
    for (int i = 0; i < 4; ++i) {
        r[i] = _mm512_mask_mov_epi64(r[i], ge_p, rp[i]);
    }
}

inline void add_mod_avx512(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    const __m512i zero = _mm512_setzero_si512();
    __mmask8 c1 = add_avx512_carry(r, a, b);
    fe_avx512 c_vec = { _mm512_maskz_set1_epi64(c1, 0x1000003D1ULL), zero, zero, zero };
    add_avx512(r, r, c_vec);
    reduce_canonical_avx512(r);
}

inline void sub_mod_avx512(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    const __m512i zero = _mm512_setzero_si512();
    __mmask8 br = sub_avx512_borrow(r, a, b);
    fe_avx512 c_vec = { _mm512_maskz_set1_epi64(br, 0x1000003D1ULL), zero, zero, zero };
    sub_avx512(r, r, c_vec);
}

inline void mul_mod_avx512(fe_avx512& r, const fe_avx512& a, const fe_avx512& b) {
    const __m512i zero = _mm512_setzero_si512();
    const __m512i one = _mm512_set1_epi64(1);

    __m512i acc[8];
    for (int i = 0; i < 8; ++i) acc[i] = zero;

    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            __m512i lo, hi;
            mul64x64_full(a[i], b[j], lo, hi);

            __m512i old_acc = acc[i + j];
            acc[i + j] = _mm512_add_epi64(old_acc, lo);
            __mmask8 carry = _mm512_cmplt_epu64_mask(acc[i + j], old_acc);

            __m512i carry_val = _mm512_mask_add_epi64(hi, carry, hi, one);
            for (int k = i + j + 1; k < 8; ++k) {
                __m512i old_k = acc[k];
                acc[k] = _mm512_add_epi64(old_k, carry_val);
                __mmask8 ck = _mm512_cmplt_epu64_mask(acc[k], old_k);
                if (ck == 0) break;
                carry_val = _mm512_maskz_set1_epi64(ck, 1);
            }
        }
    }

    // Modular Reduction: 2^256 ≡ 2^32 + 977 (mod P)
    __m512i acc5[5] = { acc[0], acc[1], acc[2], acc[3], zero };
    const __m512i k_c = _mm512_set1_epi64(0x1000003D1ULL);

    for (int i = 0; i < 4; ++i) {
        __m512i p_lo, p_hi;
        mul64x64_full(acc[i + 4], k_c, p_lo, p_hi);

        __m512i old_i = acc5[i];
        acc5[i] = _mm512_add_epi64(old_i, p_lo);
        __mmask8 c0 = _mm512_cmplt_epu64_mask(acc5[i], old_i);

        __m512i carry_val = _mm512_mask_add_epi64(p_hi, c0, p_hi, one);
        for (int k = i + 1; k < 5; ++k) {
            __m512i old_k = acc5[k];
            acc5[k] = _mm512_add_epi64(old_k, carry_val);
            __mmask8 ck = _mm512_cmplt_epu64_mask(acc5[k], old_k);
            if (ck == 0) break;
            carry_val = _mm512_maskz_set1_epi64(ck, 1);
        }
    }

    __m512i f_lo, f_hi;
    mul64x64_full(acc5[4], k_c, f_lo, f_hi);
    fe_avx512 low4 = { acc5[0], acc5[1], acc5[2], acc5[3] };
    fe_avx512 fold4 = { f_lo, f_hi, zero, zero };
    __mmask8 c_fold = add_avx512_carry(r, low4, fold4);
    fe_avx512 ov_vec = { _mm512_maskz_set1_epi64(c_fold, 0x1000003D1ULL), zero, zero, zero };
    add_avx512(r, r, ov_vec);
    reduce_canonical_avx512(r);
}

inline void square_mod_avx512(fe_avx512& r, const fe_avx512& a) {
    mul_mod_avx512(r, a, a);
}

inline ProjectivePoint point_add_avx512(ProjectivePoint p1, ProjectivePoint p2) {
    ProjectivePoint res;
    fe_avx512 z1_2, z2_2, u1, u2, s1, s2, h, r_val, h2, h3, u1h2;

    square_mod_avx512(z1_2, p1.z);
    square_mod_avx512(z2_2, p2.z);
    mul_mod_avx512(u1, p1.x, z2_2);
    mul_mod_avx512(u2, p2.x, z1_2);

    fe_avx512 z1_3, z2_3;
    mul_mod_avx512(z1_3, z1_2, p1.z);
    mul_mod_avx512(z2_3, z2_2, p2.z);
    mul_mod_avx512(s1, p1.y, z2_3);
    mul_mod_avx512(s2, p2.y, z1_3);

    sub_mod_avx512(h, u2, u1);
    sub_mod_avx512(r_val, s2, s1);

    fe_avx512 z1z2;
    mul_mod_avx512(z1z2, p1.z, p2.z);
    mul_mod_avx512(res.z, z1z2, h);

    square_mod_avx512(h2, h);
    mul_mod_avx512(h3, h2, h);
    mul_mod_avx512(u1h2, u1, h2);

    fe_avx512 r2, u1h2_2;
    square_mod_avx512(r2, r_val);
    add_mod_avx512(u1h2_2, u1h2, u1h2);

    sub_mod_avx512(res.x, r2, h3);
    sub_mod_avx512(res.x, res.x, u1h2_2);

    fe_avx512 u1h2_x3, r_u1h2_x3, s1h3;
    sub_mod_avx512(u1h2_x3, u1h2, res.x);
    mul_mod_avx512(r_u1h2_x3, r_val, u1h2_x3);
    mul_mod_avx512(s1h3, s1, h3);
    sub_mod_avx512(res.y, r_u1h2_x3, s1h3);

    return res;
}

}  // namespace bchaves::core::secp256k1_avx512

#endif  // defined(__AVX512F__)
