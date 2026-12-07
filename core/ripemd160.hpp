/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Implementação do algoritmo de hash RIPEMD-160.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <cstring>
#include "system/hardware.hpp"

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace bchaves::core {

inline std::uint32_t ripemd_rotl(std::uint32_t value, std::uint32_t shift) {
    return (value << shift) | (value >> (32u - shift));
}

inline std::uint32_t ripemd_f(std::size_t round, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    if (round <= 15u) return x ^ y ^ z;
    if (round <= 31u) return (x & y) | (~x & z);
    if (round <= 47u) return (x | ~y) ^ z;
    if (round <= 63u) return (x & z) | (y & ~z);
    return x ^ (y | ~z);
}

inline std::uint32_t ripemd_k(std::size_t round) {
    if (round <= 15u) return 0x00000000u;
    if (round <= 31u) return 0x5a827999u;
    if (round <= 47u) return 0x6ed9eba1u;
    if (round <= 63u) return 0x8f1bbcdcu;
    return 0xa953fd4eu;
}

inline std::uint32_t ripemd_kp(std::size_t round) {
    if (round <= 15u) return 0x50a28be6u;
    if (round <= 31u) return 0x5c4dd124u;
    if (round <= 47u) return 0x6d703ef3u;
    if (round <= 63u) return 0x7a6d76e9u;
    return 0x00000000u;
}

inline std::array<std::uint8_t, 20> ripemd160(const std::uint8_t* input, std::size_t length) {
    static constexpr std::uint32_t r[80] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        7, 4, 13, 1, 10, 6, 15, 3, 12, 0, 9, 5, 2, 14, 11, 8,
        3, 10, 14, 4, 9, 15, 8, 1, 2, 7, 0, 6, 13, 11, 5, 12,
        1, 9, 11, 10, 0, 8, 12, 4, 13, 3, 7, 15, 14, 5, 6, 2,
        4, 0, 5, 9, 7, 12, 2, 10, 14, 1, 3, 8, 11, 6, 15, 13
    };
    static constexpr std::uint32_t rp[80] = {
        5, 14, 7, 0, 9, 2, 11, 4, 13, 6, 15, 8, 1, 10, 3, 12,
        6, 11, 3, 7, 0, 13, 5, 10, 14, 15, 8, 12, 4, 9, 1, 2,
        15, 5, 1, 3, 7, 14, 6, 9, 11, 8, 12, 2, 10, 0, 4, 13,
        8, 6, 4, 1, 3, 11, 15, 0, 5, 12, 2, 13, 9, 7, 10, 14,
        12, 15, 10, 4, 1, 5, 8, 7, 6, 2, 13, 14, 0, 3, 9, 11
    };
    static constexpr std::uint32_t s[80] = {
        11, 14, 15, 12, 5, 8, 7, 9, 11, 13, 14, 15, 6, 7, 9, 8,
        7, 6, 8, 13, 11, 9, 7, 15, 7, 12, 15, 9, 11, 7, 13, 12,
        11, 13, 6, 7, 14, 9, 13, 15, 14, 8, 13, 6, 5, 12, 7, 5,
        11, 12, 14, 15, 14, 15, 9, 8, 9, 14, 5, 6, 8, 6, 5, 12,
        9, 15, 5, 11, 6, 8, 13, 12, 5, 12, 13, 14, 11, 8, 5, 6
    };
    static constexpr std::uint32_t sp[80] = {
        8, 9, 9, 11, 13, 15, 15, 5, 7, 7, 8, 11, 14, 14, 12, 6,
        9, 13, 15, 7, 12, 8, 9, 11, 7, 7, 12, 7, 6, 15, 13, 11,
        9, 7, 15, 11, 8, 6, 6, 14, 12, 13, 5, 14, 13, 13, 7, 5,
        15, 5, 8, 11, 14, 14, 6, 14, 6, 9, 12, 9, 12, 5, 15, 8,
        8, 5, 12, 9, 12, 5, 14, 6, 8, 13, 6, 5, 15, 13, 11, 11
    };

    std::uint32_t h0 = 0x67452301u, h1 = 0xefcdab89u, h2 = 0x98badcfeu, h3 = 0x10325476u, h4 = 0xc3d2e1f0u;

    auto compress_block = [&](const std::uint8_t* block) {
        std::uint32_t x[16]{};
        for (std::size_t i = 0; i < 16; ++i) {
            x[i] = static_cast<std::uint32_t>(block[i * 4]) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 8u) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 16u) |
                   (static_cast<std::uint32_t>(block[i * 4 + 3]) << 24u);
        }

        std::uint32_t al = h0, bl = h1, cl = h2, dl = h3, el = h4;
        std::uint32_t ar = h0, br = h1, cr = h2, dr = h3, er = h4;

        for (std::size_t j = 0; j < 80; ++j) {
            std::uint32_t tl = ripemd_rotl(al + ripemd_f(j, bl, cl, dl) + x[r[j]] + ripemd_k(j), s[j]) + el;
            al = el; el = dl; dl = ripemd_rotl(cl, 10u); cl = bl; bl = tl;
            std::uint32_t tr = ripemd_rotl(ar + ripemd_f(79u - j, br, cr, dr) + x[rp[j]] + ripemd_kp(j), sp[j]) + er;
            ar = er; er = dr; dr = ripemd_rotl(cr, 10u); cr = br; br = tr;
        }

        const std::uint32_t t = h1 + cl + dr;
        h1 = h2 + dl + er;
        h2 = h3 + el + ar;
        h3 = h4 + al + br;
        h4 = h0 + bl + cr;
        h0 = t;
    };

    std::size_t offset = 0;
    while (offset + 64u <= length) {
        compress_block(input + offset);
        offset += 64u;
    }

    std::uint8_t buffer[64]{};
    const std::size_t rem = length - offset;
    if (rem > 0u) {
        std::memcpy(buffer, input + offset, rem);
    }
    buffer[rem] = 0x80u;
    if (rem >= 56u) {
        compress_block(buffer);
        std::memset(buffer, 0, sizeof(buffer));
    }
    const std::uint64_t bit_len = static_cast<std::uint64_t>(length) * 8u;
    for (int i = 0; i < 8; ++i) {
        buffer[56 + i] = static_cast<std::uint8_t>((bit_len >> (i * 8u)) & 0xffu);
    }
    compress_block(buffer);

    std::array<std::uint8_t, 20> out{};
    const std::uint32_t state[5] = {h0, h1, h2, h3, h4};
    for (int i = 0; i < 5; ++i) {
        out[i * 4] = state[i] & 0xffu; out[i * 4 + 1] = (state[i] >> 8) & 0xffu;
        out[i * 4 + 2] = (state[i] >> 16) & 0xffu; out[i * 4 + 3] = (state[i] >> 24) & 0xffu;
    }
    return out;
}

inline std::array<std::uint8_t, 20> ripemd160(const std::vector<std::uint8_t>& input) {
    return ripemd160(input.data(), input.size());
}

#if defined(__aarch64__) || (defined(__arm__) && defined(__ARM_NEON))
extern void ripemd160_batch4_neon(const std::uint8_t* const data[4], std::size_t length, std::uint8_t* const out[4]);
#endif

inline void ripemd160_batch4(const std::uint8_t* const data[4], std::size_t length, std::uint8_t* const out[4]) {
    if (!data || !out) return;
    bool all_valid = true;
    for (int i = 0; i < 4; ++i) {
        if (!data[i] || !out[i]) { all_valid = false; break; }
    }
#if defined(__x86_64__) || defined(__i386__)
    if (all_valid && length == 32) {
        static constexpr std::uint32_t r[80] = {
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
            7, 4, 13, 1, 10, 6, 15, 3, 12, 0, 9, 5, 2, 14, 11, 8,
            3, 10, 14, 4, 9, 15, 8, 1, 2, 7, 0, 6, 13, 11, 5, 12,
            1, 9, 11, 10, 0, 8, 12, 4, 13, 3, 7, 15, 14, 5, 6, 2,
            4, 0, 5, 9, 7, 12, 2, 10, 14, 1, 3, 8, 11, 6, 15, 13
        };
        static constexpr std::uint32_t rp[80] = {
            5, 14, 7, 0, 9, 2, 11, 4, 13, 6, 15, 8, 1, 10, 3, 12,
            6, 11, 3, 7, 0, 13, 5, 10, 14, 15, 8, 12, 4, 9, 1, 2,
            15, 5, 1, 3, 7, 14, 6, 9, 11, 8, 12, 2, 10, 0, 4, 13,
            8, 6, 4, 1, 3, 11, 15, 0, 5, 12, 2, 13, 9, 7, 10, 14,
            12, 15, 10, 4, 1, 5, 8, 7, 6, 2, 13, 14, 0, 3, 9, 11
        };
        static constexpr std::uint32_t s[80] = {
            11, 14, 15, 12, 5, 8, 7, 9, 11, 13, 14, 15, 6, 7, 9, 8,
            7, 6, 8, 13, 11, 9, 7, 15, 7, 12, 15, 9, 11, 7, 13, 12,
            11, 13, 6, 7, 14, 9, 13, 15, 14, 8, 13, 6, 5, 12, 7, 5,
            11, 12, 14, 15, 14, 15, 9, 8, 9, 14, 5, 6, 8, 6, 5, 12,
            9, 15, 5, 11, 6, 8, 13, 12, 5, 12, 13, 14, 11, 8, 5, 6
        };
        static constexpr std::uint32_t sp[80] = {
            8, 9, 9, 11, 13, 15, 15, 5, 7, 7, 8, 11, 14, 14, 12, 6,
            9, 13, 15, 7, 12, 8, 9, 11, 7, 7, 12, 7, 6, 15, 13, 11,
            9, 7, 15, 11, 8, 6, 6, 14, 12, 13, 5, 14, 13, 13, 7, 5,
            15, 5, 8, 11, 14, 14, 6, 14, 6, 9, 12, 9, 12, 5, 15, 8,
            8, 5, 12, 9, 12, 5, 14, 6, 8, 13, 6, 5, 15, 13, 11, 11
        };

        alignas(16) std::uint32_t X[16][4];
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 8; ++j) std::memcpy(&X[j][i], data[i] + j * 4, sizeof(std::uint32_t));
            X[8][i] = 0x80u;
            for (int j = 9; j < 14; ++j) X[j][i] = 0;
            X[14][i] = 256; X[15][i] = 0;
        }
        __m128i h0 = _mm_set1_epi32(0x67452301u), h1 = _mm_set1_epi32(0xefcdab89u), h2 = _mm_set1_epi32(0x98badcfeu), h3 = _mm_set1_epi32(0x10325476u), h4 = _mm_set1_epi32(0xc3d2e1f0u);
        __m128i al = h0, bl = h1, cl = h2, dl = h3, el = h4;
        __m128i ar = h0, br = h1, cr = h2, dr = h3, er = h4;

        #define ADD_S _mm_add_epi32
        #define XOR_S _mm_xor_si128
        #define AND_S _mm_and_si128
        #define OR_S _mm_or_si128
        #define ANDNOT_S _mm_andnot_si128
        #define ROTL_S(x, n) OR_S(_mm_slli_epi32(x, n), _mm_srli_epi32(x, 32 - n))
        #define ROTL10_S(x) OR_S(_mm_slli_epi32(x, 10), _mm_srli_epi32(x, 22))

        for (std::size_t j = 0; j < 80; ++j) {
            __m128i fj, fjp, kj, kjp;
            if (j <= 15) { fj = XOR_S(bl, XOR_S(cl, dl)); kj = _mm_setzero_si128(); kjp = _mm_set1_epi32(0x50a28be6u); fjp = XOR_S(br, OR_S(cr, XOR_S(dr, _mm_set1_epi32(0xFFFFFFFFu)))); }
            else if (j <= 31) { fj = OR_S(AND_S(bl, cl), ANDNOT_S(bl, dl)); kj = _mm_set1_epi32(0x5a827999u); kjp = _mm_set1_epi32(0x5c4dd124u); fjp = OR_S(AND_S(br, dr), ANDNOT_S(dr, cr)); }
            else if (j <= 47) { fj = XOR_S(OR_S(bl, XOR_S(cl, _mm_set1_epi32(0xFFFFFFFFu))), dl); kj = _mm_set1_epi32(0x6ed9eba1u); kjp = _mm_set1_epi32(0x6d703ef3u); fjp = XOR_S(OR_S(br, XOR_S(cr, _mm_set1_epi32(0xFFFFFFFFu))), dr); }
            else if (j <= 63) { fj = OR_S(AND_S(bl, dl), AND_S(cl, XOR_S(dl, _mm_set1_epi32(0xFFFFFFFFu)))); kj = _mm_set1_epi32(0x8f1bbcdcu); kjp = _mm_set1_epi32(0x7a6d76e9u); fjp = OR_S(AND_S(br, cr), ANDNOT_S(br, dr)); }
            else { fj = XOR_S(bl, OR_S(cl, XOR_S(dl, _mm_set1_epi32(0xFFFFFFFFu)))); kj = _mm_set1_epi32(0xa953fd4eu); kjp = _mm_setzero_si128(); fjp = XOR_S(br, XOR_S(cr, dr)); }

            __m128i xj = _mm_load_si128((__m128i*)X[r[j]]);
            __m128i xjp = _mm_load_si128((__m128i*)X[rp[j]]);

            __m128i tl = ADD_S(al, ADD_S(fj, ADD_S(xj, kj)));
            tl = ADD_S(ROTL_S(tl, s[j]), el);
            al = el; el = dl; dl = ROTL10_S(cl); cl = bl; bl = tl;

            __m128i tr = ADD_S(ar, ADD_S(fjp, ADD_S(xjp, kjp)));
            tr = ADD_S(ROTL_S(tr, sp[j]), er);
            ar = er; er = dr; dr = ROTL10_S(cr); cr = br; br = tr;
        }
        __m128i t = ADD_S(h1, ADD_S(cl, dr)); h1 = ADD_S(h2, ADD_S(dl, er)); h2 = ADD_S(h3, ADD_S(el, ar)); h3 = ADD_S(h4, ADD_S(al, br)); h4 = ADD_S(h0, ADD_S(bl, cr)); h0 = t;
        uint32_t a0[4], a1[4], a2[4], a3[4], a4[4];
        _mm_storeu_si128((__m128i*)a0, h0); _mm_storeu_si128((__m128i*)a1, h1); _mm_storeu_si128((__m128i*)a2, h2); _mm_storeu_si128((__m128i*)a3, h3); _mm_storeu_si128((__m128i*)a4, h4);
        for (int i = 0; i < 4; ++i) {
            std::memcpy(out[i], &a0[i], 4);
            std::memcpy(out[i] + 4, &a1[i], 4);
            std::memcpy(out[i] + 8, &a2[i], 4);
            std::memcpy(out[i] + 12, &a3[i], 4);
            std::memcpy(out[i] + 16, &a4[i], 4);
        }
        #undef ADD_S
        #undef XOR_S
        #undef AND_S
        #undef OR_S
        #undef ANDNOT_S
        #undef ROTL_S
        #undef ROTL10_S
        return;
    }
#endif
#if defined(__aarch64__) || (defined(__arm__) && defined(__ARM_NEON))
    if (all_valid && length == 32) {
        ripemd160_batch4_neon(data, length, out);
        return;
    }
#endif
    for(int i = 0; i < 4; ++i) if(data[i] && out[i]) { auto h = ripemd160(data[i], length); std::memcpy(out[i], h.data(), 20); }
}

#if defined(__x86_64__) || defined(__i386__)
namespace detail {
inline std::int32_t ripemd_load_u32(const std::uint8_t* ptr) {
    std::int32_t v;
    std::memcpy(&v, ptr, sizeof(v));
    return v;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline, target("avx2")))
#endif
inline void ripemd160_batch8_avx2(const std::uint8_t* const data[8], std::uint8_t* const out[8]) {
    __m256i XV[16];
    for (int j = 0; j < 8; ++j) {
        XV[j] = _mm256_set_epi32(
            ripemd_load_u32(data[7] + j * 4), ripemd_load_u32(data[6] + j * 4),
            ripemd_load_u32(data[5] + j * 4), ripemd_load_u32(data[4] + j * 4),
            ripemd_load_u32(data[3] + j * 4), ripemd_load_u32(data[2] + j * 4),
            ripemd_load_u32(data[1] + j * 4), ripemd_load_u32(data[0] + j * 4)
        );
    }
        XV[8] = _mm256_set1_epi32(static_cast<std::int32_t>(0x00000080u));
        XV[14] = _mm256_set1_epi32(256);

        const __m256i all_ones = _mm256_set1_epi32(-1);
        const __m256i k1 = _mm256_set1_epi32(0x5a827999);
        const __m256i k2 = _mm256_set1_epi32(0x6ed9eba1);
        const __m256i k3 = _mm256_set1_epi32(static_cast<std::int32_t>(0x8f1bbcdcu));
        const __m256i k4 = _mm256_set1_epi32(static_cast<std::int32_t>(0xa953fd4eu));
        const __m256i kp0 = _mm256_set1_epi32(0x50a28be6);
        const __m256i kp1 = _mm256_set1_epi32(0x5c4dd124);
        const __m256i kp2 = _mm256_set1_epi32(0x6d703ef3);
        const __m256i kp3 = _mm256_set1_epi32(0x7a6d76e9);

        #define ADD _mm256_add_epi32
        #define XOR _mm256_xor_si256
        #define AND _mm256_and_si256
        #define OR _mm256_or_si256
        #define ANDNOT _mm256_andnot_si256

        #define ROTL_C(x, n) OR(_mm256_slli_epi32((x), (n)), _mm256_srli_epi32((x), 32 - (n)))
        #define ROTL10(x) ROTL_C((x), 10)

        #define F0(x, y, z) XOR(x, XOR(y, z))
        #define F1(x, y, z) OR(AND(x, y), ANDNOT(x, z))
        #define F2(x, y, z) XOR(OR(x, XOR(y, all_ones)), z)
        #define F3(x, y, z) OR(AND(x, z), ANDNOT(z, y))
        #define F4(x, y, z) XOR(x, OR(y, XOR(z, all_ones)))

        #define RL_K(a, b, c, d, e, fn, xk_expr, sh) do { \
            __m256i t = ADD(a, ADD(fn(b, c, d), xk_expr)); \
            t = ADD(ROTL_C(t, sh), e); \
            a = e; e = d; d = ROTL10(c); c = b; b = t; \
        } while (0)
        #define RL_NK(a, b, c, d, e, fn, sh) do { \
            __m256i t = ADD(a, fn(b, c, d)); \
            t = ADD(ROTL_C(t, sh), e); \
            a = e; e = d; d = ROTL10(c); c = b; b = t; \
        } while (0)

        __m256i h0 = _mm256_set1_epi32(0x67452301);
        __m256i h1 = _mm256_set1_epi32(static_cast<std::int32_t>(0xefcdab89u));
        __m256i h2 = _mm256_set1_epi32(static_cast<std::int32_t>(0x98badcfeu));
        __m256i h3 = _mm256_set1_epi32(0x10325476);
        __m256i h4 = _mm256_set1_epi32(static_cast<std::int32_t>(0xc3d2e1f0u));

        __m256i al = h0, bl = h1, cl = h2, dl = h3, el = h4;
        __m256i ar = h0, br = h1, cr = h2, dr = h3, er = h4;

        // Left Round 0 (0..15): F0, K=0
        RL_K(al, bl, cl, dl, el, F0, XV[0], 11);
        RL_K(al, bl, cl, dl, el, F0, XV[1], 14);
        RL_K(al, bl, cl, dl, el, F0, XV[2], 15);
        RL_K(al, bl, cl, dl, el, F0, XV[3], 12);
        RL_K(al, bl, cl, dl, el, F0, XV[4], 5);
        RL_K(al, bl, cl, dl, el, F0, XV[5], 8);
        RL_K(al, bl, cl, dl, el, F0, XV[6], 7);
        RL_K(al, bl, cl, dl, el, F0, XV[7], 9);
        RL_K(al, bl, cl, dl, el, F0, XV[8], 11);
        RL_NK(al, bl, cl, dl, el, F0, 13);
        RL_NK(al, bl, cl, dl, el, F0, 14);
        RL_NK(al, bl, cl, dl, el, F0, 15);
        RL_NK(al, bl, cl, dl, el, F0, 6);
        RL_NK(al, bl, cl, dl, el, F0, 7);
        RL_K(al, bl, cl, dl, el, F0, XV[14], 9);
        RL_NK(al, bl, cl, dl, el, F0, 8);

        // Left Round 1 (16..31): F1, K=k1
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[7], k1), 7);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[4], k1), 6);
        RL_K(al, bl, cl, dl, el, F1, k1, 8);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[1], k1), 13);
        RL_K(al, bl, cl, dl, el, F1, k1, 11);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[6], k1), 9);
        RL_K(al, bl, cl, dl, el, F1, k1, 7);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[3], k1), 15);
        RL_K(al, bl, cl, dl, el, F1, k1, 7);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[0], k1), 12);
        RL_K(al, bl, cl, dl, el, F1, k1, 15);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[5], k1), 9);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[2], k1), 11);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[14], k1), 7);
        RL_K(al, bl, cl, dl, el, F1, k1, 13);
        RL_K(al, bl, cl, dl, el, F1, ADD(XV[8], k1), 12);

        // Left Round 2 (32..47): F2, K=k2
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[3], k2), 11);
        RL_K(al, bl, cl, dl, el, F2, k2, 13);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[14], k2), 6);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[4], k2), 7);
        RL_K(al, bl, cl, dl, el, F2, k2, 14);
        RL_K(al, bl, cl, dl, el, F2, k2, 9);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[8], k2), 13);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[1], k2), 15);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[2], k2), 14);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[7], k2), 8);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[0], k2), 13);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[6], k2), 6);
        RL_K(al, bl, cl, dl, el, F2, k2, 5);
        RL_K(al, bl, cl, dl, el, F2, k2, 12);
        RL_K(al, bl, cl, dl, el, F2, ADD(XV[5], k2), 7);
        RL_K(al, bl, cl, dl, el, F2, k2, 5);

        // Left Round 3 (48..63): F3, K=k3
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[1], k3), 11);
        RL_K(al, bl, cl, dl, el, F3, k3, 12);
        RL_K(al, bl, cl, dl, el, F3, k3, 14);
        RL_K(al, bl, cl, dl, el, F3, k3, 15);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[0], k3), 14);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[8], k3), 15);
        RL_K(al, bl, cl, dl, el, F3, k3, 9);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[4], k3), 8);
        RL_K(al, bl, cl, dl, el, F3, k3, 9);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[3], k3), 14);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[7], k3), 5);
        RL_K(al, bl, cl, dl, el, F3, k3, 6);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[14], k3), 8);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[5], k3), 6);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[6], k3), 5);
        RL_K(al, bl, cl, dl, el, F3, ADD(XV[2], k3), 12);

        // Left Round 4 (64..79): F4, K=k4
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[4], k4), 9);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[0], k4), 15);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[5], k4), 5);
        RL_K(al, bl, cl, dl, el, F4, k4, 11);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[7], k4), 6);
        RL_K(al, bl, cl, dl, el, F4, k4, 8);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[2], k4), 13);
        RL_K(al, bl, cl, dl, el, F4, k4, 12);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[14], k4), 5);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[1], k4), 12);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[3], k4), 13);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[8], k4), 14);
        RL_K(al, bl, cl, dl, el, F4, k4, 11);
        RL_K(al, bl, cl, dl, el, F4, ADD(XV[6], k4), 8);
        RL_K(al, bl, cl, dl, el, F4, k4, 5);
        RL_K(al, bl, cl, dl, el, F4, k4, 6);

        // Right Round 0 (0..15): F4, K=kp0
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[5], kp0), 8);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[14], kp0), 9);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[7], kp0), 9);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[0], kp0), 11);
        RL_K(ar, br, cr, dr, er, F4, kp0, 13);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[2], kp0), 15);
        RL_K(ar, br, cr, dr, er, F4, kp0, 15);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[4], kp0), 5);
        RL_K(ar, br, cr, dr, er, F4, kp0, 7);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[6], kp0), 7);
        RL_K(ar, br, cr, dr, er, F4, kp0, 8);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[8], kp0), 11);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[1], kp0), 14);
        RL_K(ar, br, cr, dr, er, F4, kp0, 14);
        RL_K(ar, br, cr, dr, er, F4, ADD(XV[3], kp0), 12);
        RL_K(ar, br, cr, dr, er, F4, kp0, 6);

        // Right Round 1 (16..31): F3, K=kp1
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[6], kp1), 9);
        RL_K(ar, br, cr, dr, er, F3, kp1, 13);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[3], kp1), 15);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[7], kp1), 7);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[0], kp1), 12);
        RL_K(ar, br, cr, dr, er, F3, kp1, 8);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[5], kp1), 9);
        RL_K(ar, br, cr, dr, er, F3, kp1, 11);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[14], kp1), 7);
        RL_K(ar, br, cr, dr, er, F3, kp1, 7);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[8], kp1), 12);
        RL_K(ar, br, cr, dr, er, F3, kp1, 7);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[4], kp1), 6);
        RL_K(ar, br, cr, dr, er, F3, kp1, 15);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[1], kp1), 13);
        RL_K(ar, br, cr, dr, er, F3, ADD(XV[2], kp1), 11);

        // Right Round 2 (32..47): F2, K=kp2
        RL_K(ar, br, cr, dr, er, F2, kp2, 9);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[5], kp2), 7);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[1], kp2), 15);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[3], kp2), 11);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[7], kp2), 8);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[14], kp2), 6);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[6], kp2), 6);
        RL_K(ar, br, cr, dr, er, F2, kp2, 14);
        RL_K(ar, br, cr, dr, er, F2, kp2, 12);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[8], kp2), 13);
        RL_K(ar, br, cr, dr, er, F2, kp2, 5);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[2], kp2), 14);
        RL_K(ar, br, cr, dr, er, F2, kp2, 13);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[0], kp2), 13);
        RL_K(ar, br, cr, dr, er, F2, ADD(XV[4], kp2), 7);
        RL_K(ar, br, cr, dr, er, F2, kp2, 5);

        // Right Round 3 (48..63): F1, K=kp3
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[8], kp3), 15);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[6], kp3), 5);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[4], kp3), 8);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[1], kp3), 11);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[3], kp3), 14);
        RL_K(ar, br, cr, dr, er, F1, kp3, 14);
        RL_K(ar, br, cr, dr, er, F1, kp3, 6);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[0], kp3), 14);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[5], kp3), 6);
        RL_K(ar, br, cr, dr, er, F1, kp3, 9);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[2], kp3), 12);
        RL_K(ar, br, cr, dr, er, F1, kp3, 9);
        RL_K(ar, br, cr, dr, er, F1, kp3, 12);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[7], kp3), 5);
        RL_K(ar, br, cr, dr, er, F1, kp3, 15);
        RL_K(ar, br, cr, dr, er, F1, ADD(XV[14], kp3), 8);

        // Right Round 4 (64..79): F0, K=0
        RL_NK(ar, br, cr, dr, er, F0, 8);
        RL_NK(ar, br, cr, dr, er, F0, 5);
        RL_NK(ar, br, cr, dr, er, F0, 12);
        RL_K(ar, br, cr, dr, er, F0, XV[4], 9);
        RL_K(ar, br, cr, dr, er, F0, XV[1], 12);
        RL_K(ar, br, cr, dr, er, F0, XV[5], 5);
        RL_K(ar, br, cr, dr, er, F0, XV[8], 14);
        RL_K(ar, br, cr, dr, er, F0, XV[7], 6);
        RL_K(ar, br, cr, dr, er, F0, XV[6], 8);
        RL_K(ar, br, cr, dr, er, F0, XV[2], 13);
        RL_NK(ar, br, cr, dr, er, F0, 6);
        RL_K(ar, br, cr, dr, er, F0, XV[14], 5);
        RL_K(ar, br, cr, dr, er, F0, XV[0], 15);
        RL_K(ar, br, cr, dr, er, F0, XV[3], 13);
        RL_NK(ar, br, cr, dr, er, F0, 11);
        RL_NK(ar, br, cr, dr, er, F0, 11);

        __m256i t = ADD(h1, ADD(cl, dr));
        h1 = ADD(h2, ADD(dl, er));
        h2 = ADD(h3, ADD(el, ar));
        h3 = ADD(h4, ADD(al, br));
        h4 = ADD(h0, ADD(bl, cr));
        h0 = t;

        std::uint32_t a0[8], a1[8], a2[8], a3[8], a4[8];
        _mm256_storeu_si256((__m256i*)a0, h0);
        _mm256_storeu_si256((__m256i*)a1, h1);
        _mm256_storeu_si256((__m256i*)a2, h2);
        _mm256_storeu_si256((__m256i*)a3, h3);
        _mm256_storeu_si256((__m256i*)a4, h4);

        for (int lane = 0; lane < 8; ++lane) {
            std::memcpy(out[lane], &a0[lane], 4);
            std::memcpy(out[lane] + 4, &a1[lane], 4);
            std::memcpy(out[lane] + 8, &a2[lane], 4);
            std::memcpy(out[lane] + 12, &a3[lane], 4);
            std::memcpy(out[lane] + 16, &a4[lane], 4);
        }
        #undef RL_K
        #undef RL_NK
        #undef ADD
        #undef XOR
        #undef AND
        #undef OR
        #undef ANDNOT
        #undef ROTL_C
        #undef ROTL10
        #undef F0
        #undef F1
        #undef F2
        #undef F3
        #undef F4
}
} // namespace detail
#endif

inline void ripemd160_batch8(const std::uint8_t* const data[8], std::size_t length, std::uint8_t* const out[8]) {
    if (!data || !out) return;
    bool all_valid = true;
    for (int i = 0; i < 8; ++i) {
        if (!data[i] || !out[i]) { all_valid = false; break; }
    }
#if defined(__x86_64__) || defined(__i386__)
    static const bool has_avx2 = (bchaves::system::detect_hardware().features & bchaves::system::cpu_avx2) != 0;
    if (all_valid && has_avx2 && length == 32) {
        detail::ripemd160_batch8_avx2(data, out);
        return;
    }
#endif
    // Fallback
    for(int i = 0; i < 8; ++i) {
        if (data[i] && out[i]) {
            auto h = ripemd160(data[i], length);
            std::memcpy(out[i], h.data(), 20);
        }
    }
}

}  // namespace bchaves::core
