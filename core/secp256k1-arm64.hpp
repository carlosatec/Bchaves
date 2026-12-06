/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Secp256k1 elliptic curve arithmetic optimized for ARM64 NEON.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#if defined(__aarch64__) && defined(__ARM_NEON)

#include <arm_neon.h>
#include <cstdint>
#include <cstddef>

namespace bchaves::core::secp256k1_arm64 {

/**
 * @brief Elemento de campo representado em 4 registros uint64x2_t (cada registro guarda 2 lanes).
 * Isso permite processar 2 field elements em paralelo.
 */
typedef uint64x2_t fe_arm64[4];

struct ProjectivePoint {
    fe_arm64 x;
    fe_arm64 y;
    fe_arm64 z;
};

/**
 * @brief Multiplicação 64x64 -> 128-bit usando NEON.
 */
inline void mul64x64_full(uint64x2_t a, uint64x2_t b, uint64x2_t& r_lo, uint64x2_t& r_hi) {
    uint32x2_t a32 = vmovn_u64(a);
    uint32x2_t b32 = vmovn_u64(b);
    uint32x2_t a32h = vshrn_n_u64(a, 32);
    uint32x2_t b32h = vshrn_n_u64(b, 32);

    uint64x2_t ll = vmull_u32(a32, b32);
    uint64x2_t lh = vmull_u32(a32, b32h);
    uint64x2_t hl = vmull_u32(a32h, b32);
    uint64x2_t hh = vmull_u32(a32h, b32h);

    uint64x2_t mid = vaddq_u64(lh, hl);
    uint64x2_t mid_carry = vcltq_u64(mid, lh); // all-1s if lh + hl overflowed
    uint64x2_t mid_lo = vshlq_n_u64(mid, 32);
    uint64x2_t mid_hi = vorrq_u64(vshrq_n_u64(mid, 32), vshlq_n_u64(vandq_u64(mid_carry, vdupq_n_u64(1)), 32));

    r_lo = vaddq_u64(ll, mid_lo);
    uint64x2_t carry = vcltq_u64(r_lo, ll);
    r_hi = vaddq_u64(hh, mid_hi);
    r_hi = vsubq_u64(r_hi, carry); // subtract all-1s (-1) adds 1
}

/**
 * @brief Adição 256-bit com propagação exata de carry (retorna máscara all-1s/0 por lane).
 */
inline uint64x2_t add_arm64_carry(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    const uint64x2_t zero = vdupq_n_u64(0);
    uint64x2_t carry = zero;
    for (int i = 0; i < 4; ++i) {
        uint64x2_t s0 = vaddq_u64(a[i], b[i]);
        uint64x2_t sum = vsubq_u64(s0, carry);
        uint64x2_t c0 = vcltq_u64(s0, a[i]);
        uint64x2_t c1 = vandq_u64(vceqq_u64(sum, zero), carry);
        carry = vorrq_u64(c0, c1);
        r[i] = sum;
    }
    return carry;
}

inline void add_arm64(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    (void)add_arm64_carry(r, a, b);
}

/**
 * @brief Subtração 256-bit com propagação exata de borrow (retorna máscara all-1s/0 por lane).
 */
inline uint64x2_t sub_arm64_borrow(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    const uint64x2_t zero = vdupq_n_u64(0);
    uint64x2_t borrow = zero;
    for (int i = 0; i < 4; ++i) {
        uint64x2_t d0 = vsubq_u64(a[i], b[i]);
        uint64x2_t diff = vaddq_u64(d0, borrow);
        uint64x2_t b0 = vcltq_u64(a[i], b[i]);
        uint64x2_t b1 = vandq_u64(vceqq_u64(d0, zero), borrow);
        borrow = vorrq_u64(b0, b1);
        r[i] = diff;
    }
    return borrow;
}

inline void sub_arm64(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    (void)sub_arm64_borrow(r, a, b);
}

inline void reduce_canonical_arm64(fe_arm64& r) {
    const uint64x2_t zero = vdupq_n_u64(0);
    fe_arm64 c_vec = { vdupq_n_u64(0x1000003D1ULL), zero, zero, zero };
    fe_arm64 rp;
    uint64x2_t ge_p = add_arm64_carry(rp, r, c_vec);
    for (int i = 0; i < 4; ++i) {
        r[i] = vbslq_u64(ge_p, rp[i], r[i]);
    }
}

inline void add_mod_arm64(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    const uint64x2_t zero = vdupq_n_u64(0);
    uint64x2_t c1 = add_arm64_carry(r, a, b);
    fe_arm64 c_vec = { vandq_u64(c1, vdupq_n_u64(0x1000003D1ULL)), zero, zero, zero };
    add_arm64(r, r, c_vec);
    reduce_canonical_arm64(r);
}

inline void sub_mod_arm64(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    const uint64x2_t zero = vdupq_n_u64(0);
    uint64x2_t br = sub_arm64_borrow(r, a, b);
    fe_arm64 c_vec = { vandq_u64(br, vdupq_n_u64(0x1000003D1ULL)), zero, zero, zero };
    sub_arm64(r, r, c_vec);
}

/**
 * @brief Multiplicação modular Secp256k1 otimizada para NEON.
 */
inline void mul_mod_arm64(fe_arm64& r, const fe_arm64& a, const fe_arm64& b) {
    const uint64x2_t zero = vdupq_n_u64(0);
    const uint64x2_t one = vdupq_n_u64(1);
    uint64x2_t acc[8] = { zero, zero, zero, zero, zero, zero, zero, zero };

    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            uint64x2_t lo, hi;
            mul64x64_full(a[i], b[j], lo, hi);

            uint64x2_t old_acc = acc[i + j];
            acc[i + j] = vaddq_u64(old_acc, lo);
            uint64x2_t c = vcltq_u64(acc[i + j], old_acc);

            uint64x2_t carry_val = vsubq_u64(hi, c);
            for (int k = i + j + 1; k < 8; ++k) {
                uint64x2_t old_k = acc[k];
                acc[k] = vaddq_u64(old_k, carry_val);
                uint64x2_t ck = vcltq_u64(acc[k], old_k);
                if (vmaxvq_u32(vreinterpretq_u32_u64(ck)) == 0) break;
                carry_val = vandq_u64(ck, one);
            }
        }
    }

    // Fast reduction: 2^256 ≡ 2^32 + 977 (mod P)
    uint64x2_t acc5[5] = { acc[0], acc[1], acc[2], acc[3], zero };
    const uint64x2_t k_c = vdupq_n_u64(0x1000003D1ULL);

    for (int i = 0; i < 4; ++i) {
        uint64x2_t p_lo, p_hi;
        mul64x64_full(acc[i + 4], k_c, p_lo, p_hi);

        uint64x2_t old_i = acc5[i];
        acc5[i] = vaddq_u64(old_i, p_lo);
        uint64x2_t c0 = vcltq_u64(acc5[i], old_i);

        uint64x2_t carry_val = vsubq_u64(p_hi, c0);
        for (int k = i + 1; k < 5; ++k) {
            uint64x2_t old_k = acc5[k];
            acc5[k] = vaddq_u64(old_k, carry_val);
            uint64x2_t ck = vcltq_u64(acc5[k], old_k);
            if (vmaxvq_u32(vreinterpretq_u32_u64(ck)) == 0) break;
            carry_val = vandq_u64(ck, one);
        }
    }

    uint64x2_t f_lo, f_hi;
    mul64x64_full(acc5[4], k_c, f_lo, f_hi);
    fe_arm64 low4 = { acc5[0], acc5[1], acc5[2], acc5[3] };
    fe_arm64 fold4 = { f_lo, f_hi, zero, zero };
    uint64x2_t c_fold = add_arm64_carry(r, low4, fold4);
    fe_arm64 ov_vec = { vandq_u64(c_fold, k_c), zero, zero, zero };
    add_arm64(r, r, ov_vec);
    reduce_canonical_arm64(r);
}

inline void square_mod_arm64(fe_arm64& r, const fe_arm64& a) {
    mul_mod_arm64(r, a, a);
}

inline ProjectivePoint point_add_arm64(const ProjectivePoint& p1, const ProjectivePoint& p2) {
    ProjectivePoint res;
    fe_arm64 z1_2, z2_2, u1, u2, s1, s2, h, r_val, h2, h3, u1h2;

    square_mod_arm64(z1_2, p1.z);
    square_mod_arm64(z2_2, p2.z);
    mul_mod_arm64(u1, p1.x, z2_2);
    mul_mod_arm64(u2, p2.x, z1_2);

    fe_arm64 z1_3, z2_3;
    mul_mod_arm64(z1_3, z1_2, p1.z);
    mul_mod_arm64(z2_3, z2_2, p2.z);
    mul_mod_arm64(s1, p1.y, z2_3);
    mul_mod_arm64(s2, p2.y, z1_3);

    sub_mod_arm64(h, u2, u1);
    sub_mod_arm64(r_val, s2, s1);

    fe_arm64 z1z2;
    mul_mod_arm64(z1z2, p1.z, p2.z);
    mul_mod_arm64(res.z, z1z2, h);

    square_mod_arm64(h2, h);
    mul_mod_arm64(h3, h2, h);
    mul_mod_arm64(u1h2, u1, h2);

    fe_arm64 r2, u1h2_2;
    square_mod_arm64(r2, r_val);
    add_mod_arm64(u1h2_2, u1h2, u1h2);

    sub_mod_arm64(res.x, r2, h3);
    sub_mod_arm64(res.x, res.x, u1h2_2);

    fe_arm64 u1h2_x3, r_u1h2_x3, s1h3;
    sub_mod_arm64(u1h2_x3, u1h2, res.x);
    mul_mod_arm64(r_u1h2_x3, r_val, u1h2_x3);
    mul_mod_arm64(s1h3, s1, h3);
    sub_mod_arm64(res.y, r_u1h2_x3, s1h3);

    return res;
}

}  // namespace bchaves::core::secp256k1_arm64

#endif  // defined(__aarch64__) && defined(__ARM_NEON)
