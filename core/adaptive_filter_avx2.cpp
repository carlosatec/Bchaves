/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Kernels AVX2 para o AdaptiveCuckooFilter.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#include <cstdint>
#include <cstddef>

namespace bchaves::core {

/**
 * @brief Busca AVX2: Compara fingerprint contra 8 slots (2 buckets) simultaneamente.
 */
__attribute__((target("avx2")))
bool lookup_avx2(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2) {
    (void)mask;
    __m128i target = _mm_set1_epi16(static_cast<short>(fp));
    __m128i b1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1 * 4]));
    __m128i b2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2 * 4]));
    __m128i combined = _mm_unpacklo_epi64(b1, b2);
    __m128i cmp = _mm_cmpeq_epi16(combined, target);
    return _mm_movemask_epi8(cmp) != 0;
}

/**
 * @brief Busca em lote otimizada para AVX2: processa 2 itens (4 buckets / 16 slots uint16_t) por __m256i.
 */
__attribute__((target("avx2")))
void batch_lookup_avx2(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count) {
    constexpr size_t kPrefetchDist = 8;

    for (size_t i = 0; i < count && i < kPrefetchDist; ++i) {
        _mm_prefetch(reinterpret_cast<const char*>(&buckets[i1s[i] * 4]), _MM_HINT_T0);
        _mm_prefetch(reinterpret_cast<const char*>(&buckets[i2s[i] * 4]), _MM_HINT_T0);
    }

    size_t i = 0;
    for (; i + 1 < count; i += 2) {
        if (i + kPrefetchDist < count) {
            _mm_prefetch(reinterpret_cast<const char*>(&buckets[i1s[i + kPrefetchDist] * 4]), _MM_HINT_T0);
            _mm_prefetch(reinterpret_cast<const char*>(&buckets[i2s[i + kPrefetchDist] * 4]), _MM_HINT_T0);
        }
        if (i + 1 + kPrefetchDist < count) {
            _mm_prefetch(reinterpret_cast<const char*>(&buckets[i1s[i + 1 + kPrefetchDist] * 4]), _MM_HINT_T0);
            _mm_prefetch(reinterpret_cast<const char*>(&buckets[i2s[i + 1 + kPrefetchDist] * 4]), _MM_HINT_T0);
        }

        const __m128i b0_1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i] * 4]));
        const __m128i b0_2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i] * 4]));
        const __m128i b1_1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i + 1] * 4]));
        const __m128i b1_2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i + 1] * 4]));

        const __m128i lane0 = _mm_unpacklo_epi64(b0_1, b0_2);
        const __m128i lane1 = _mm_unpacklo_epi64(b1_1, b1_2);
        const __m256i data256 = _mm256_inserti128_si256(_mm256_castsi128_si256(lane0), lane1, 1);

        const __m128i t0 = _mm_set1_epi16(static_cast<short>(fps[i]));
        const __m128i t1 = _mm_set1_epi16(static_cast<short>(fps[i + 1]));
        const __m256i targets256 = _mm256_inserti128_si256(_mm256_castsi128_si256(t0), t1, 1);

        const __m256i cmp = _mm256_cmpeq_epi16(data256, targets256);
        const uint32_t m = static_cast<uint32_t>(_mm256_movemask_epi8(cmp));
        results[i] = (m & 0xFFFFu) != 0;
        results[i + 1] = (m >> 16) != 0;
    }

    for (; i < count; ++i) {
        results[i] = lookup_avx2(buckets, mask, fps[i], i1s[i], i2s[i]);
    }
}

} // namespace bchaves::core
#endif
