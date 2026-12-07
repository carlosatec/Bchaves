/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Implementação de SHA-256 (Scalar e AVX2/Batch).
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include <vector>
#include <cstring>
#include <mutex>
#include "core/hash.hpp"
#include "system/hardware.hpp"

#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#include <asm/hwcap.h>
#elif defined(__aarch64__) && defined(__APPLE__)
#include <sys/sysctl.h>
#endif

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif

namespace bchaves::core {

#if defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO)
void transform_arm_sha2(std::uint32_t* state, const std::uint8_t* data);
#endif

namespace {
// Constants for SHA-256
static constexpr std::size_t kBlockSize = 64u;
static constexpr std::size_t kHashSize = 32u;

// SHA-256 Initial Hash Values (from FIPS 180-4)
static constexpr std::uint32_t kInitialHash[8] = {
    0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
};

#if defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO)
bool g_use_arm_sha2 = false;
#endif
std::once_flag g_dispatch_once;

void init_dispatch() {
    std::call_once(g_dispatch_once, []() {
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO) && defined(__linux__)
#ifdef HWCAP_SHA2
        g_use_arm_sha2 = (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0;
#else
        g_use_arm_sha2 = false;
#endif
#elif defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO) && defined(__APPLE__)
        int has_sha256 = 0;
        size_t sz = sizeof(has_sha256);
        g_use_arm_sha2 = (sysctlbyname("hw.optional.arm.FEAT_SHA256", &has_sha256, &sz, nullptr, 0) == 0 && has_sha256 != 0);
#elif defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO)
        g_use_arm_sha2 = false;
#endif
    });
}

#if defined(__x86_64__) || defined(__i386__)
inline std::int32_t hash_load_u32(const std::uint8_t* ptr) {
    std::int32_t v;
    std::memcpy(&v, ptr, sizeof(v));
    return v;
}

__attribute__((noinline, target("ssse3")))
void hash4_ssse3(const std::uint8_t* const data[4], std::size_t length, std::uint8_t* const out[4],
                 const std::array<std::uint32_t, 64>& kTable) {
    const __m128i bswap_mask = _mm_set_epi8(
        12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3
    );

    __m128i W[64];
    const __m128i zero = _mm_setzero_si128();

    #define LOAD_W4(i) _mm_set_epi32( \
        hash_load_u32(data[3] + (i)*4), hash_load_u32(data[2] + (i)*4), \
        hash_load_u32(data[1] + (i)*4), hash_load_u32(data[0] + (i)*4))

    #define SHR4(x, n) _mm_srli_epi32(x, n)
    #define ROTR4(x, n) _mm_or_si128(_mm_srli_epi32(x, n), _mm_slli_epi32(x, 32 - n))
    #define XOR4(a, b) _mm_xor_si128(a, b)
    #define AND4(a, b) _mm_and_si128(a, b)
    #define ANDNOT4(a, b) _mm_andnot_si128(a, b)
    #define OR4(a, b) _mm_or_si128(a, b)
    #define ADD4(a, b) _mm_add_epi32(a, b)
    #define SIG0_4(x) XOR4(ROTR4(x, 7), XOR4(ROTR4(x, 18), SHR4(x, 3)))
    #define SIG1_4(x) XOR4(ROTR4(x, 17), XOR4(ROTR4(x, 19), SHR4(x, 10)))
    #define EP0_4(x) XOR4(ROTR4(x, 2), XOR4(ROTR4(x, 13), ROTR4(x, 22)))
    #define EP1_4(x) XOR4(ROTR4(x, 6), XOR4(ROTR4(x, 11), ROTR4(x, 25)))
    #define CH4(e, f, g) XOR4(AND4(e, f), ANDNOT4(e, g))
    #define MAJ4(a, b, c) OR4(AND4(a, OR4(b, c)), AND4(b, c))

    auto expand_schedule4 = [&]() {
        for (int i = 16; i < 64; ++i) {
            W[i] = ADD4(ADD4(SIG1_4(W[i - 2]), W[i - 7]), ADD4(SIG0_4(W[i - 15]), W[i - 16]));
        }
    };

    auto run_block4 = [&](__m128i state[8]) {
        __m128i A = state[0]; __m128i B = state[1]; __m128i C = state[2]; __m128i D = state[3];
        __m128i E = state[4]; __m128i F = state[5]; __m128i G = state[6]; __m128i H = state[7];
        const __m128i initA = A; const __m128i initB = B; const __m128i initC = C; const __m128i initD = D;
        const __m128i initE = E; const __m128i initF = F; const __m128i initG = G; const __m128i initH = H;

        for (int i = 0; i < 64; ++i) {
            __m128i T1 = ADD4(ADD4(ADD4(H, EP1_4(E)), CH4(E, F, G)), ADD4(_mm_set1_epi32(kTable[i]), W[i]));
            __m128i T2 = ADD4(EP0_4(A), MAJ4(A, B, C));
            H = G; G = F; F = E; E = ADD4(D, T1);
            D = C; C = B; B = A; A = ADD4(T1, T2);
        }
        state[0] = ADD4(A, initA); state[1] = ADD4(B, initB); state[2] = ADD4(C, initC); state[3] = ADD4(D, initD);
        state[4] = ADD4(E, initE); state[5] = ADD4(F, initF); state[6] = ADD4(G, initG); state[7] = ADD4(H, initH);
    };

    __m128i state[8] = {
        _mm_set1_epi32(kInitialHash[0]), _mm_set1_epi32(kInitialHash[1]),
        _mm_set1_epi32(kInitialHash[2]), _mm_set1_epi32(kInitialHash[3]),
        _mm_set1_epi32(kInitialHash[4]), _mm_set1_epi32(kInitialHash[5]),
        _mm_set1_epi32(kInitialHash[6]), _mm_set1_epi32(kInitialHash[7])
    };

    static constexpr std::uint32_t kSingleBlockBits = 264u;
    static constexpr std::uint32_t kDoubleBlockBits = 520u;

    if (length == 33) {
        for (int i = 0; i < 8; ++i) W[i] = _mm_shuffle_epi8(LOAD_W4(i), bswap_mask);
        W[8] = _mm_set_epi32(((uint32_t)data[3][32]<<24)|0x800000, ((uint32_t)data[2][32]<<24)|0x800000,
                             ((uint32_t)data[1][32]<<24)|0x800000, ((uint32_t)data[0][32]<<24)|0x800000);
        for (int i = 9; i < 15; ++i) W[i] = zero;
        W[15] = _mm_set1_epi32(kSingleBlockBits);
        expand_schedule4(); run_block4(state);
    } else {
        for (int i = 0; i < 16; ++i) W[i] = _mm_shuffle_epi8(LOAD_W4(i), bswap_mask);
        expand_schedule4(); run_block4(state);
        W[0] = _mm_set_epi32(((uint32_t)data[3][64]<<24)|0x800000, ((uint32_t)data[2][64]<<24)|0x800000,
                             ((uint32_t)data[1][64]<<24)|0x800000, ((uint32_t)data[0][64]<<24)|0x800000);
        for (int i = 1; i < 15; ++i) W[i] = zero;
        W[15] = _mm_set1_epi32(kDoubleBlockBits);
        expand_schedule4(); run_block4(state);
    }

    #define STORE_H4(i, reg) do { \
        __m128i swapped = _mm_shuffle_epi8(reg, bswap_mask); \
        uint32_t arr[4]; _mm_storeu_si128((__m128i*)arr, swapped); \
        std::memcpy(out[0] + (i)*4, &arr[0], 4); \
        std::memcpy(out[1] + (i)*4, &arr[1], 4); \
        std::memcpy(out[2] + (i)*4, &arr[2], 4); \
        std::memcpy(out[3] + (i)*4, &arr[3], 4); \
    } while(0)
    STORE_H4(0, state[0]); STORE_H4(1, state[1]); STORE_H4(2, state[2]); STORE_H4(3, state[3]);
    STORE_H4(4, state[4]); STORE_H4(5, state[5]); STORE_H4(6, state[6]); STORE_H4(7, state[7]);

    #undef LOAD_W4
    #undef STORE_H4
    #undef SHR4
    #undef ROTR4
    #undef XOR4
    #undef AND4
    #undef ANDNOT4
    #undef OR4
    #undef ADD4
    #undef SIG0_4
    #undef SIG1_4
    #undef EP0_4
    #undef EP1_4
    #undef CH4
    #undef MAJ4
}

__attribute__((noinline, target("avx2")))
void hash8_avx2(const std::uint8_t* const data[8], std::size_t length, std::uint8_t* const out[8],
                const std::array<std::uint32_t, 64>& kTable) {
    const __m256i bswap_mask = _mm256_set_epi8(
        12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3,
        12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3
    );

    __m256i W[16];
    const __m256i zero = _mm256_setzero_si256();

    #define LOAD_W(i) _mm256_set_epi32( \
        hash_load_u32(data[7] + (i)*4), hash_load_u32(data[6] + (i)*4), \
        hash_load_u32(data[5] + (i)*4), hash_load_u32(data[4] + (i)*4), \
        hash_load_u32(data[3] + (i)*4), hash_load_u32(data[2] + (i)*4), \
        hash_load_u32(data[1] + (i)*4), hash_load_u32(data[0] + (i)*4))

    #define SHR(x, n) _mm256_srli_epi32(x, n)
    #define ROTR(x, n) _mm256_or_si256(_mm256_srli_epi32(x, n), _mm256_slli_epi32(x, 32 - n))
    #define XOR(a, b) _mm256_xor_si256(a, b)
    #define AND(a, b) _mm256_and_si256(a, b)
    #define ANDNOT(a, b) _mm256_andnot_si256(a, b)
    #define OR(a, b) _mm256_or_si256(a, b)
    #define ADD(a, b) _mm256_add_epi32(a, b)
    #define SIG0(x) XOR(ROTR(x, 7), XOR(ROTR(x, 18), SHR(x, 3)))
    #define SIG1(x) XOR(ROTR(x, 17), XOR(ROTR(x, 19), SHR(x, 10)))
    #define EP0(x) XOR(ROTR(x, 2), XOR(ROTR(x, 13), ROTR(x, 22)))
    #define EP1(x) XOR(ROTR(x, 6), XOR(ROTR(x, 11), ROTR(x, 25)))
    #define CH(e, f, g) XOR(AND(e, f), ANDNOT(e, g))
    #define MAJ(a, b, c) OR(AND(a, OR(b, c)), AND(b, c))

    #define RUN_BLOCK8() do { \
        __m256i A = state[0], B = state[1], C = state[2], D = state[3]; \
        __m256i E = state[4], F = state[5], G = state[6], H = state[7]; \
        const __m256i initA = A, initB = B, initC = C, initD = D; \
        const __m256i initE = E, initF = F, initG = G, initH = H; \
        for (int i = 0; i < 16; ++i) { \
            __m256i T1 = ADD(ADD(ADD(H, EP1(E)), CH(E, F, G)), ADD(_mm256_set1_epi32(kTable[i]), W[i])); \
            __m256i T2 = ADD(EP0(A), MAJ(A, B, C)); \
            H = G; G = F; F = E; E = ADD(D, T1); \
            D = C; C = B; B = A; A = ADD(T1, T2); \
        } \
        for (int i = 16; i < 64; ++i) { \
            __m256i w_next = ADD(ADD(SIG1(W[(i - 2) & 15]), W[(i - 7) & 15]), \
                                 ADD(SIG0(W[(i - 15) & 15]), W[i & 15])); \
            W[i & 15] = w_next; \
            __m256i T1 = ADD(ADD(ADD(H, EP1(E)), CH(E, F, G)), ADD(_mm256_set1_epi32(kTable[i]), w_next)); \
            __m256i T2 = ADD(EP0(A), MAJ(A, B, C)); \
            H = G; G = F; F = E; E = ADD(D, T1); \
            D = C; C = B; B = A; A = ADD(T1, T2); \
        } \
        state[0] = ADD(A, initA); state[1] = ADD(B, initB); state[2] = ADD(C, initC); state[3] = ADD(D, initD); \
        state[4] = ADD(E, initE); state[5] = ADD(F, initF); state[6] = ADD(G, initG); state[7] = ADD(H, initH); \
    } while (0)

    __m256i state[8] = {
        _mm256_set1_epi32(kInitialHash[0]), _mm256_set1_epi32(kInitialHash[1]),
        _mm256_set1_epi32(kInitialHash[2]), _mm256_set1_epi32(kInitialHash[3]),
        _mm256_set1_epi32(kInitialHash[4]), _mm256_set1_epi32(kInitialHash[5]),
        _mm256_set1_epi32(kInitialHash[6]), _mm256_set1_epi32(kInitialHash[7]),
    };

    static constexpr std::uint32_t kSingleBlockBits = 264u;
    static constexpr std::uint32_t kDoubleBlockBits = 520u;

    if (length == 33) {
        for (int i = 0; i < 8; ++i) W[i] = _mm256_shuffle_epi8(LOAD_W(i), bswap_mask);
        W[8] = _mm256_set_epi32(
            ((std::uint32_t)data[7][32] << 24) | 0x00800000u, ((std::uint32_t)data[6][32] << 24) | 0x00800000u,
            ((std::uint32_t)data[5][32] << 24) | 0x00800000u, ((std::uint32_t)data[4][32] << 24) | 0x00800000u,
            ((std::uint32_t)data[3][32] << 24) | 0x00800000u, ((std::uint32_t)data[2][32] << 24) | 0x00800000u,
            ((std::uint32_t)data[1][32] << 24) | 0x00800000u, ((std::uint32_t)data[0][32] << 24) | 0x00800000u
        );
        for (int i = 9; i < 15; ++i) W[i] = zero;
        W[15] = _mm256_set1_epi32(kSingleBlockBits);
        RUN_BLOCK8();
    } else {
        for (int i = 0; i < 16; ++i) W[i] = _mm256_shuffle_epi8(LOAD_W(i), bswap_mask);
        RUN_BLOCK8();

        W[0] = _mm256_set_epi32(
            ((std::uint32_t)data[7][64] << 24) | 0x00800000u, ((std::uint32_t)data[6][64] << 24) | 0x00800000u,
            ((std::uint32_t)data[5][64] << 24) | 0x00800000u, ((std::uint32_t)data[4][64] << 24) | 0x00800000u,
            ((std::uint32_t)data[3][64] << 24) | 0x00800000u, ((std::uint32_t)data[2][64] << 24) | 0x00800000u,
            ((std::uint32_t)data[1][64] << 24) | 0x00800000u, ((std::uint32_t)data[0][64] << 24) | 0x00800000u
        );
        for (int i = 1; i < 15; ++i) W[i] = zero;
        W[15] = _mm256_set1_epi32(kDoubleBlockBits);
        RUN_BLOCK8();
    }

    #define STORE_H(i, reg) do { \
        __m256i swapped = _mm256_shuffle_epi8(reg, bswap_mask); \
        std::uint32_t arr[8]; \
        _mm256_storeu_si256((__m256i*)arr, swapped); \
        for (int lane = 0; lane < 8; ++lane) { \
            std::memcpy(out[lane] + (i)*4, &arr[lane], 4); \
        } \
    } while(0)

    STORE_H(0, state[0]); STORE_H(1, state[1]); STORE_H(2, state[2]); STORE_H(3, state[3]);
    STORE_H(4, state[4]); STORE_H(5, state[5]); STORE_H(6, state[6]); STORE_H(7, state[7]);

    #undef RUN_BLOCK8
    #undef LOAD_W
    #undef STORE_H
    #undef SHR
    #undef ROTR
    #undef XOR
    #undef AND
    #undef ANDNOT
    #undef OR
    #undef ADD
    #undef SIG0
    #undef SIG1
    #undef EP0
    #undef EP1
    #undef CH
    #undef MAJ
}
#endif

} // namespace

bool Sha256::supports_shani() {
    return false;
}

bool Sha256::supports_avx2() {
    auto info = bchaves::system::detect_hardware();
    return (info.features & bchaves::system::cpu_avx2) != 0;
}

std::uint32_t Sha256::rotate_right(std::uint32_t value, std::uint32_t bits) {
    return (value >> bits) | (value << (32u - bits));
}

void Sha256::update(const std::uint8_t* data, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i) {
        buffer_[data_length_++] = data[i];
        if (data_length_ == kBlockSize) {
            transform();
            bit_length_ += 512;
            data_length_ = 0;
        }
    }
}

void Sha256::update(const ByteVector& data) {
    update(data.data(), data.size());
}

std::array<std::uint8_t, 32> Sha256::finalize() {
    std::size_t i = data_length_;
    constexpr std::size_t kPaddingStart = 56;
    if (data_length_ < kPaddingStart) {
        buffer_[i++] = 0x80;
        while (i < kPaddingStart) {
            buffer_[i++] = 0x00;
        }
    } else {
        buffer_[i++] = 0x80;
        while (i < kBlockSize) {
            buffer_[i++] = 0x00;
        }
        transform();
        buffer_.fill(0);
    }

    bit_length_ += static_cast<std::uint64_t>(data_length_) * 8u;
    // Write bit length in big-endian format at the end of the block
    for (int b = 0; b < 8; ++b) {
        buffer_[kBlockSize - 1 - b] = static_cast<std::uint8_t>(bit_length_ >> (b * 8u));
    }
    transform();

    std::array<std::uint8_t, kHashSize> hash{};
    for (int w = 0; w < 8; ++w) {
        std::uint32_t s = state_[w];
        hash[static_cast<std::size_t>(w) * 4 + 0] = static_cast<std::uint8_t>((s >> 24u) & 0xffu);
        hash[static_cast<std::size_t>(w) * 4 + 1] = static_cast<std::uint8_t>((s >> 16u) & 0xffu);
        hash[static_cast<std::size_t>(w) * 4 + 2] = static_cast<std::uint8_t>((s >> 8u) & 0xffu);
        hash[static_cast<std::size_t>(w) * 4 + 3] = static_cast<std::uint8_t>(s & 0xffu);
    }
    return hash;
}

void Sha256::transform() {
    init_dispatch();
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO)
    if (g_use_arm_sha2) {
        transform_arm_sha2(state_.data(), buffer_.data());
        return;
    }
#endif
    transform_portable();
}

void Sha256::transform_portable() {
    std::uint32_t m[64]{};
    for (std::size_t i = 0, j = 0; i < 16; ++i, j += 4) {
        m[i] = (static_cast<std::uint32_t>(buffer_[j]) << 24u) |
               (static_cast<std::uint32_t>(buffer_[j + 1]) << 16u) |
               (static_cast<std::uint32_t>(buffer_[j + 2]) << 8u) |
               static_cast<std::uint32_t>(buffer_[j + 3]);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotate_right(m[i - 15], 7u) ^ rotate_right(m[i - 15], 18u) ^ (m[i - 15] >> 3u);
        const std::uint32_t s1 = rotate_right(m[i - 2], 17u) ^ rotate_right(m[i - 2], 19u) ^ (m[i - 2] >> 10u);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = rotate_right(e, 6u) ^ rotate_right(e, 11u) ^ rotate_right(e, 25u);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t temp1 = h + s1 + ch + kTable_[i] + m[i];
        const std::uint32_t s0 = rotate_right(a, 2u) ^ rotate_right(a, 13u) ^ rotate_right(a, 22u);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::hash4(const std::uint8_t* const data[4], std::size_t length, std::uint8_t* const out[4]) {
    if (!data || !out) {
        return;
    }
    bool all_valid = true;
    for (int i = 0; i < 4; ++i) {
        if ((data[i] && !out[i]) || (!data[i] && out[i])) {
            return;  // Mismatched null pointers
        }
        if (!data[i] || !out[i]) all_valid = false;
    }

#if defined(__x86_64__) || defined(__i386__)
    static const bool has_ssse3 = (bchaves::system::detect_hardware().features & bchaves::system::cpu_ssse3) != 0;
    if (all_valid && has_ssse3 && (length == 33 || length == 65)) {
        hash4_ssse3(data, length, out, kTable_);
        return;
    }
#endif
    for (int i = 0; i < 4; ++i) {
        if (data[i] && out[i]) {
            auto h = sha256(data[i], length);
            std::memcpy(out[i], h.data(), 32);
        }
    }
}

void Sha256::hash8(const std::uint8_t* const data[8], std::size_t length, std::uint8_t* const out[8]) {
    if (!data || !out) {
        return;
    }
    bool all_valid = true;
    for (int i = 0; i < 8; ++i) {
        if ((data[i] && !out[i]) || (!data[i] && out[i])) {
            return;  // Mismatched null pointers
        }
        if (!data[i] || !out[i]) all_valid = false;
    }

#if defined(__x86_64__) || defined(__i386__)
    static const bool has_avx2 = supports_avx2();
    if (all_valid && has_avx2 && (length == 33 || length == 65)) {
        hash8_avx2(data, length, out, kTable_);
        return;
    }
#endif
    for (int i = 0; i < 8; ++i) {
        if (data[i] && out[i]) {
            auto h = sha256(data[i], length);
            std::memcpy(out[i], h.data(), 32);
        }
    }
}

} // namespace bchaves::core
