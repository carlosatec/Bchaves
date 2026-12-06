/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Secp256k1 elliptic curve arithmetic optimized for SSE4.1.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#if defined(__SSE4_1__)

#include <immintrin.h>
#include <cstdint>
#include <cstddef>
#include "core/secp256k1_reduce.hpp"

namespace bchaves::core::secp256k1_sse4 {

typedef __m128i fe_sse4[4];

struct ProjectivePoint {
    fe_sse4 x;
    fe_sse4 y;
    fe_sse4 z;
};

/**
 * Multiplicação 64x64 -> 128 bits usando SSE4.1 com propagação de carry.
 */
inline void mul64x64_full(__m128i a, __m128i b, __m128i& r_lo, __m128i& r_hi) {
    __m128i mask32 = _mm_set1_epi64x(0xFFFFFFFFULL);
    __m128i a_lo = _mm_and_si128(a, mask32);
    __m128i a_hi = _mm_srli_epi64(a, 32);
    __m128i b_lo = _mm_and_si128(b, mask32);
    __m128i b_hi = _mm_srli_epi64(b, 32);

    __m128i ll = _mm_mul_epu32(a_lo, b_lo);
    __m128i lh = _mm_mul_epu32(a_lo, b_hi);
    __m128i hl = _mm_mul_epu32(a_hi, b_lo);
    __m128i hh = _mm_mul_epu32(a_hi, b_hi);

    __m128i mid = _mm_add_epi64(lh, hl);
    // Carry out of lh + hl goes into bit 32 of r_hi
    __m128i sign_mask = _mm_set1_epi64x(0x8000000000000000ULL);
    __m128i mid_carry = _mm_cmpgt_epi64(_mm_xor_si128(lh, sign_mask), _mm_xor_si128(mid, sign_mask));
    __m128i mid_lo = _mm_slli_epi64(mid, 32);
    __m128i mid_hi = _mm_or_si128(_mm_srli_epi64(mid, 32), _mm_slli_epi64(_mm_and_si128(mid_carry, _mm_set1_epi64x(1)), 32));

    r_lo = _mm_add_epi64(ll, mid_lo);
    __m128i carry = _mm_cmpgt_epi64(_mm_xor_si128(ll, sign_mask), _mm_xor_si128(r_lo, sign_mask));

    r_hi = _mm_add_epi64(hh, mid_hi);
    r_hi = _mm_sub_epi64(r_hi, carry); // subtract -1 (adds 1)
}

/**
 * Adição 256-bit com propagação exata de carry (retorna máscara -1/0 por lane).
 */
inline __m128i add_sse4_carry(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    const __m128i sign_mask = _mm_set1_epi64x(0x8000000000000000ULL);
    const __m128i zero = _mm_setzero_si128();
    __m128i carry = zero;

    for (int i = 0; i < 4; ++i) {
        __m128i ai = a[i];
        __m128i s0 = _mm_add_epi64(ai, b[i]);
        __m128i sum = _mm_sub_epi64(s0, carry);

        __m128i c0 = _mm_cmpgt_epi64(_mm_xor_si128(ai, sign_mask), _mm_xor_si128(s0, sign_mask));
        __m128i c1 = _mm_and_si128(_mm_cmpeq_epi64(sum, zero), carry);
        carry = _mm_or_si128(c0, c1);
        r[i] = sum;
    }
    return carry;
}

inline void add_sse4(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    (void)add_sse4_carry(r, a, b);
}

/**
 * Subtração 256-bit com propagação exata de borrow (retorna máscara -1/0 por lane).
 */
inline __m128i sub_sse4_borrow(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    const __m128i sign_mask = _mm_set1_epi64x(0x8000000000000000ULL);
    const __m128i zero = _mm_setzero_si128();
    __m128i borrow = zero;

    for (int i = 0; i < 4; ++i) {
        __m128i ai = a[i];
        __m128i bi = b[i];
        __m128i d0 = _mm_sub_epi64(ai, bi);
        __m128i diff = _mm_add_epi64(d0, borrow);

        __m128i b0 = _mm_cmpgt_epi64(_mm_xor_si128(bi, sign_mask), _mm_xor_si128(ai, sign_mask));
        __m128i b1 = _mm_and_si128(_mm_cmpeq_epi64(d0, zero), borrow);
        borrow = _mm_or_si128(b0, b1);
        r[i] = diff;
    }
    return borrow;
}

inline void sub_sse4(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    (void)sub_sse4_borrow(r, a, b);
}

inline void reduce_canonical_sse4(fe_sse4& r) {
    const __m128i zero = _mm_setzero_si128();
    fe_sse4 c_vec = { _mm_set1_epi64x(0x1000003D1ULL), zero, zero, zero };
    fe_sse4 rp;
    __m128i ge_p = add_sse4_carry(rp, r, c_vec);
    for (int i = 0; i < 4; ++i) {
        r[i] = _mm_or_si128(_mm_and_si128(ge_p, rp[i]), _mm_andnot_si128(ge_p, r[i]));
    }
}

inline void add_mod_sse4(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    const __m128i zero = _mm_setzero_si128();
    __m128i c1 = add_sse4_carry(r, a, b);
    fe_sse4 c_vec = { _mm_and_si128(c1, _mm_set1_epi64x(0x1000003D1ULL)), zero, zero, zero };
    add_sse4(r, r, c_vec);
    reduce_canonical_sse4(r);
}

inline void sub_mod_sse4(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    const __m128i zero = _mm_setzero_si128();
    __m128i br = sub_sse4_borrow(r, a, b);
    fe_sse4 c_vec = { _mm_and_si128(br, _mm_set1_epi64x(0x1000003D1ULL)), zero, zero, zero };
    sub_sse4(r, r, c_vec);
}

inline void mul_mod_sse4(fe_sse4& r, const fe_sse4& a, const fe_sse4& b) {
    const __m128i sign_mask = _mm_set1_epi64x(0x8000000000000000ULL);
    const __m128i zero = _mm_setzero_si128();
    const __m128i one = _mm_set1_epi64x(1);

    __m128i acc[8];
    for (int i = 0; i < 8; ++i) acc[i] = zero;

    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            __m128i lo, hi;
            mul64x64_full(a[i], b[j], lo, hi);

            __m128i old_acc = acc[i + j];
            acc[i + j] = _mm_add_epi64(old_acc, lo);
            __m128i c = _mm_cmpgt_epi64(_mm_xor_si128(old_acc, sign_mask), _mm_xor_si128(acc[i + j], sign_mask));

            __m128i carry_val = _mm_sub_epi64(hi, c);
            for (int k = i + j + 1; k < 8; ++k) {
                __m128i old_k = acc[k];
                acc[k] = _mm_add_epi64(old_k, carry_val);
                __m128i ck = _mm_cmpgt_epi64(_mm_xor_si128(old_k, sign_mask), _mm_xor_si128(acc[k], sign_mask));
                if (_mm_movemask_epi8(ck) == 0) break;
                carry_val = _mm_and_si128(ck, one);
            }
        }
    }

    // Modular Reduction: 2^256 ≡ 2^32 + 977 (mod P)
    __m128i acc5[5] = { acc[0], acc[1], acc[2], acc[3], zero };
    const __m128i k_c = _mm_set1_epi64x(0x1000003D1ULL);

    for (int i = 0; i < 4; ++i) {
        __m128i p_lo, p_hi;
        mul64x64_full(acc[i + 4], k_c, p_lo, p_hi);

        __m128i old_i = acc5[i];
        acc5[i] = _mm_add_epi64(old_i, p_lo);
        __m128i c0 = _mm_cmpgt_epi64(_mm_xor_si128(old_i, sign_mask), _mm_xor_si128(acc5[i], sign_mask));

        __m128i carry_val = _mm_sub_epi64(p_hi, c0);
        for (int k = i + 1; k < 5; ++k) {
            __m128i old_k = acc5[k];
            acc5[k] = _mm_add_epi64(old_k, carry_val);
            __m128i ck = _mm_cmpgt_epi64(_mm_xor_si128(old_k, sign_mask), _mm_xor_si128(acc5[k], sign_mask));
            if (_mm_movemask_epi8(ck) == 0) break;
            carry_val = _mm_and_si128(ck, one);
        }
    }

    // Fold top limb acc5[4] (< 2^34) back into limbs 0..1
    __m128i f_lo, f_hi;
    mul64x64_full(acc5[4], k_c, f_lo, f_hi);
    fe_sse4 low4 = { acc5[0], acc5[1], acc5[2], acc5[3] };
    fe_sse4 fold4 = { f_lo, f_hi, zero, zero };
    __m128i c_fold = add_sse4_carry(r, low4, fold4);
    fe_sse4 ov_vec = { _mm_and_si128(c_fold, k_c), zero, zero, zero };
    add_sse4(r, r, ov_vec);
    reduce_canonical_sse4(r);
}

inline void square_mod_sse4(fe_sse4& r, const fe_sse4& a) {
    mul_mod_sse4(r, a, a);
}

inline ProjectivePoint point_add_sse4(ProjectivePoint p1, ProjectivePoint p2) {
    ProjectivePoint res;
    fe_sse4 z1_2, z2_2, u1, u2, s1, s2, h, r_val, h2, h3, u1h2;

    square_mod_sse4(z1_2, p1.z);
    square_mod_sse4(z2_2, p2.z);
    mul_mod_sse4(u1, p1.x, z2_2);
    mul_mod_sse4(u2, p2.x, z1_2);

    fe_sse4 z1_3, z2_3;
    mul_mod_sse4(z1_3, z1_2, p1.z);
    mul_mod_sse4(z2_3, z2_2, p2.z);
    mul_mod_sse4(s1, p1.y, z2_3);
    mul_mod_sse4(s2, p2.y, z1_3);

    sub_mod_sse4(h, u2, u1);
    sub_mod_sse4(r_val, s2, s1);

    fe_sse4 z1z2;
    mul_mod_sse4(z1z2, p1.z, p2.z);
    mul_mod_sse4(res.z, z1z2, h);

    square_mod_sse4(h2, h);
    mul_mod_sse4(h3, h2, h);
    mul_mod_sse4(u1h2, u1, h2);

    fe_sse4 r2, u1h2_2;
    square_mod_sse4(r2, r_val);
    add_mod_sse4(u1h2_2, u1h2, u1h2);

    sub_mod_sse4(res.x, r2, h3);
    sub_mod_sse4(res.x, res.x, u1h2_2);

    fe_sse4 u1h2_x3, r_u1h2_x3, s1h3;
    sub_mod_sse4(u1h2_x3, u1h2, res.x);
    mul_mod_sse4(r_u1h2_x3, r_val, u1h2_x3);
    mul_mod_sse4(s1h3, s1, h3);
    sub_mod_sse4(res.y, r_u1h2_x3, s1h3);

    return res;
}

}  // namespace bchaves::core::secp256k1_sse4

#endif  // defined(__SSE4_1__)
