/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Secp256k1 elliptic curve arithmetic optimized for AVX2.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#if defined(__AVX2__)

#include <immintrin.h>
#include <cstdint>
#include <cstddef>
#include "core/secp256k1_reduce.hpp"

namespace bchaves::core::secp256k1_avx2 {

typedef __m256i fe_avx2[4];

struct ProjectivePoint {
    fe_avx2 x;
    fe_avx2 y;
    fe_avx2 z;
};

/**
 * Multiplicação 64x64 -> 128 bits usando AVX2 com propagação de carry.
 */
inline void mul64x64_full(__m256i a, __m256i b, __m256i& r_lo, __m256i& r_hi) {
    __m256i mask32 = _mm256_set1_epi64x(0xFFFFFFFFULL);
    __m256i a_lo = _mm256_and_si256(a, mask32);
    __m256i a_hi = _mm256_srli_epi64(a, 32);
    __m256i b_lo = _mm256_and_si256(b, mask32);
    __m256i b_hi = _mm256_srli_epi64(b, 32);

    __m256i ll = _mm256_mul_epu32(a_lo, b_lo);
    __m256i lh = _mm256_mul_epu32(a_lo, b_hi);
    __m256i hl = _mm256_mul_epu32(a_hi, b_lo);
    __m256i hh = _mm256_mul_epu32(a_hi, b_hi);

    __m256i mid = _mm256_add_epi64(lh, hl);
    __m256i sign_mask = _mm256_set1_epi64x(0x8000000000000000ULL);
    __m256i mid_carry = _mm256_cmpgt_epi64(_mm256_xor_si256(lh, sign_mask), _mm256_xor_si256(mid, sign_mask));
    __m256i mid_lo = _mm256_slli_epi64(mid, 32);
    __m256i mid_hi = _mm256_or_si256(_mm256_srli_epi64(mid, 32), _mm256_slli_epi64(_mm256_and_si256(mid_carry, _mm256_set1_epi64x(1)), 32));

    r_lo = _mm256_add_epi64(ll, mid_lo);
    __m256i carry = _mm256_cmpgt_epi64(_mm256_xor_si256(ll, sign_mask), _mm256_xor_si256(r_lo, sign_mask));

    r_hi = _mm256_add_epi64(hh, mid_hi);
    r_hi = _mm256_sub_epi64(r_hi, carry);
}

inline __m256i add_avx2_carry(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    const __m256i sign_mask = _mm256_set1_epi64x(0x8000000000000000ULL);
    const __m256i zero = _mm256_setzero_si256();
    __m256i carry = zero;
    for (int i = 0; i < 4; ++i) {
        __m256i ai = a[i];
        __m256i s0 = _mm256_add_epi64(ai, b[i]);
        __m256i sum = _mm256_sub_epi64(s0, carry);

        __m256i c0 = _mm256_cmpgt_epi64(_mm256_xor_si256(ai, sign_mask), _mm256_xor_si256(s0, sign_mask));
        __m256i c1 = _mm256_and_si256(_mm256_cmpeq_epi64(sum, zero), carry);
        carry = _mm256_or_si256(c0, c1);
        r[i] = sum;
    }
    return carry;
}

inline void add_avx2(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    (void)add_avx2_carry(r, a, b);
}

inline __m256i sub_avx2_borrow(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    const __m256i sign_mask = _mm256_set1_epi64x(0x8000000000000000ULL);
    const __m256i zero = _mm256_setzero_si256();
    __m256i borrow = zero;
    for (int i = 0; i < 4; ++i) {
        __m256i ai = a[i];
        __m256i bi = b[i];
        __m256i d0 = _mm256_sub_epi64(ai, bi);
        __m256i diff = _mm256_add_epi64(d0, borrow);

        __m256i b0 = _mm256_cmpgt_epi64(_mm256_xor_si256(bi, sign_mask), _mm256_xor_si256(ai, sign_mask));
        __m256i b1 = _mm256_and_si256(_mm256_cmpeq_epi64(d0, zero), borrow);
        borrow = _mm256_or_si256(b0, b1);
        r[i] = diff;
    }
    return borrow;
}

inline void sub_avx2(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    (void)sub_avx2_borrow(r, a, b);
}

inline void reduce_canonical_avx2(fe_avx2& r) {
    const __m256i zero = _mm256_setzero_si256();
    fe_avx2 c_vec = { _mm256_set1_epi64x(0x1000003D1ULL), zero, zero, zero };
    fe_avx2 rp;
    __m256i ge_p = add_avx2_carry(rp, r, c_vec);
    for (int i = 0; i < 4; ++i) {
        r[i] = _mm256_or_si256(_mm256_and_si256(ge_p, rp[i]), _mm256_andnot_si256(ge_p, r[i]));
    }
}

inline void add_mod_avx2(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    const __m256i zero = _mm256_setzero_si256();
    __m256i c1 = add_avx2_carry(r, a, b);
    fe_avx2 c_vec = { _mm256_and_si256(c1, _mm256_set1_epi64x(0x1000003D1ULL)), zero, zero, zero };
    add_avx2(r, r, c_vec);
    reduce_canonical_avx2(r);
}

inline void sub_mod_avx2(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    const __m256i zero = _mm256_setzero_si256();
    __m256i br = sub_avx2_borrow(r, a, b);
    fe_avx2 c_vec = { _mm256_and_si256(br, _mm256_set1_epi64x(0x1000003D1ULL)), zero, zero, zero };
    sub_avx2(r, r, c_vec);
}

inline void mul_mod_avx2(fe_avx2& r, const fe_avx2& a, const fe_avx2& b) {
    const __m256i sign_mask = _mm256_set1_epi64x(0x8000000000000000ULL);
    const __m256i zero = _mm256_setzero_si256();
    const __m256i one = _mm256_set1_epi64x(1);

    __m256i acc[8];
    for (int i = 0; i < 8; ++i) acc[i] = zero;

    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            __m256i lo, hi;
            mul64x64_full(a[i], b[j], lo, hi);

            __m256i old_acc = acc[i + j];
            acc[i + j] = _mm256_add_epi64(old_acc, lo);
            __m256i c = _mm256_cmpgt_epi64(_mm256_xor_si256(old_acc, sign_mask), _mm256_xor_si256(acc[i + j], sign_mask));

            __m256i carry_val = _mm256_sub_epi64(hi, c);
            for (int k = i + j + 1; k < 8; ++k) {
                __m256i old_k = acc[k];
                acc[k] = _mm256_add_epi64(old_k, carry_val);
                __m256i ck = _mm256_cmpgt_epi64(_mm256_xor_si256(old_k, sign_mask), _mm256_xor_si256(acc[k], sign_mask));
                if (_mm256_testz_si256(ck, ck)) break;
                carry_val = _mm256_and_si256(ck, one);
            }
        }
    }

    // Modular Reduction: 2^256 ≡ 2^32 + 977 (mod P)
    __m256i acc5[5] = { acc[0], acc[1], acc[2], acc[3], zero };
    const __m256i k_c = _mm256_set1_epi64x(0x1000003D1ULL);

    for (int i = 0; i < 4; ++i) {
        __m256i p_lo, p_hi;
        mul64x64_full(acc[i + 4], k_c, p_lo, p_hi);

        __m256i old_i = acc5[i];
        acc5[i] = _mm256_add_epi64(old_i, p_lo);
        __m256i c0 = _mm256_cmpgt_epi64(_mm256_xor_si256(old_i, sign_mask), _mm256_xor_si256(acc5[i], sign_mask));

        __m256i carry_val = _mm256_sub_epi64(p_hi, c0);
        for (int k = i + 1; k < 5; ++k) {
            __m256i old_k = acc5[k];
            acc5[k] = _mm256_add_epi64(old_k, carry_val);
            __m256i ck = _mm256_cmpgt_epi64(_mm256_xor_si256(old_k, sign_mask), _mm256_xor_si256(acc5[k], sign_mask));
            if (_mm256_testz_si256(ck, ck)) break;
            carry_val = _mm256_and_si256(ck, one);
        }
    }

    __m256i f_lo, f_hi;
    mul64x64_full(acc5[4], k_c, f_lo, f_hi);
    fe_avx2 low4 = { acc5[0], acc5[1], acc5[2], acc5[3] };
    fe_avx2 fold4 = { f_lo, f_hi, zero, zero };
    __m256i c_fold = add_avx2_carry(r, low4, fold4);
    fe_avx2 ov_vec = { _mm256_and_si256(c_fold, k_c), zero, zero, zero };
    add_avx2(r, r, ov_vec);
    reduce_canonical_avx2(r);
}

inline void square_mod_avx2(fe_avx2& r, const fe_avx2& a) {
    mul_mod_avx2(r, a, a);
}

inline ProjectivePoint point_add_avx2(ProjectivePoint p1, ProjectivePoint p2) {
    ProjectivePoint res;
    fe_avx2 z1_2, z2_2, u1, u2, s1, s2, h, r_val, h2, h3, u1h2;

    square_mod_avx2(z1_2, p1.z);
    square_mod_avx2(z2_2, p2.z);
    mul_mod_avx2(u1, p1.x, z2_2);
    mul_mod_avx2(u2, p2.x, z1_2);

    fe_avx2 z1_3, z2_3;
    mul_mod_avx2(z1_3, z1_2, p1.z);
    mul_mod_avx2(z2_3, z2_2, p2.z);
    mul_mod_avx2(s1, p1.y, z2_3);
    mul_mod_avx2(s2, p2.y, z1_3);

    sub_mod_avx2(h, u2, u1);
    sub_mod_avx2(r_val, s2, s1);

    fe_avx2 z1z2;
    mul_mod_avx2(z1z2, p1.z, p2.z);
    mul_mod_avx2(res.z, z1z2, h);

    square_mod_avx2(h2, h);
    mul_mod_avx2(h3, h2, h);
    mul_mod_avx2(u1h2, u1, h2);

    fe_avx2 r2, u1h2_2;
    square_mod_avx2(r2, r_val);
    add_mod_avx2(u1h2_2, u1h2, u1h2);

    sub_mod_avx2(res.x, r2, h3);
    sub_mod_avx2(res.x, res.x, u1h2_2);

    fe_avx2 u1h2_x3, r_u1h2_x3, s1h3;
    sub_mod_avx2(u1h2_x3, u1h2, res.x);
    mul_mod_avx2(r_u1h2_x3, r_val, u1h2_x3);
    mul_mod_avx2(s1h3, s1, h3);
    sub_mod_avx2(res.y, r_u1h2_x3, s1h3);

    return res;
}

}  // namespace bchaves::core::secp256k1_avx2

#endif  // defined(__AVX2__)
