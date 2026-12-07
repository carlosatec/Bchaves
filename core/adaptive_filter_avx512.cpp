/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Kernels AVX-512 para o AdaptiveCuckooFilter.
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
 * @brief Busca AVX-512: Utiliza máscaras nativas para comparação ultra-rápida.
 */
__attribute__((target("avx512vl,avx512bw,avx512f")))
bool lookup_avx512(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2) {
    (void)mask;
    __m128i target = _mm_set1_epi16(static_cast<short>(fp));
    __m128i b1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1 * 4]));
    __m128i b2 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2 * 4]));
    __m128i combined = _mm_unpacklo_epi64(b1, b2);
    __mmask8 result = _mm_cmpeq_epi16_mask(combined, target);
    return result != 0;
}

/**
 * @brief Busca em lote otimizada para AVX-512: processa 4 itens (8 buckets / 32 slots uint16_t) por __m512i.
 */
__attribute__((target("avx512vl,avx512bw,avx512f")))
void batch_lookup_avx512(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count) {
    constexpr size_t kPrefetchDist = 8;

    for (size_t i = 0; i < count && i < kPrefetchDist; ++i) {
        _mm_prefetch(reinterpret_cast<const char*>(&buckets[i1s[i] * 4]), _MM_HINT_T0);
        _mm_prefetch(reinterpret_cast<const char*>(&buckets[i2s[i] * 4]), _MM_HINT_T0);
    }

    size_t i = 0;
    for (; i + 3 < count; i += 4) {
        for (size_t k = 0; k < 4; ++k) {
            if (i + k + kPrefetchDist < count) {
                _mm_prefetch(reinterpret_cast<const char*>(&buckets[i1s[i + k + kPrefetchDist] * 4]), _MM_HINT_T0);
                _mm_prefetch(reinterpret_cast<const char*>(&buckets[i2s[i + k + kPrefetchDist] * 4]), _MM_HINT_T0);
            }
        }

        const __m128i l0 = _mm_unpacklo_epi64(
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i + 0] * 4])),
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i + 0] * 4])));
        const __m128i l1 = _mm_unpacklo_epi64(
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i + 1] * 4])),
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i + 1] * 4])));
        const __m128i l2 = _mm_unpacklo_epi64(
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i + 2] * 4])),
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i + 2] * 4])));
        const __m128i l3 = _mm_unpacklo_epi64(
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i1s[i + 3] * 4])),
            _mm_loadl_epi64(reinterpret_cast<const __m128i*>(&buckets[i2s[i + 3] * 4])));

        __m512i data512 = _mm512_castsi128_si512(l0);
        data512 = _mm512_inserti32x4(data512, l1, 1);
        data512 = _mm512_inserti32x4(data512, l2, 2);
        data512 = _mm512_inserti32x4(data512, l3, 3);

        __m512i targets512 = _mm512_castsi128_si512(_mm_set1_epi16(static_cast<short>(fps[i + 0])));
        targets512 = _mm512_inserti32x4(targets512, _mm_set1_epi16(static_cast<short>(fps[i + 1])), 1);
        targets512 = _mm512_inserti32x4(targets512, _mm_set1_epi16(static_cast<short>(fps[i + 2])), 2);
        targets512 = _mm512_inserti32x4(targets512, _mm_set1_epi16(static_cast<short>(fps[i + 3])), 3);

        const __mmask32 m = _mm512_cmpeq_epi16_mask(data512, targets512);
        results[i + 0] = (m & 0x000000FFu) != 0;
        results[i + 1] = (m & 0x0000FF00u) != 0;
        results[i + 2] = (m & 0x00FF0000u) != 0;
        results[i + 3] = (m & 0xFF000000u) != 0;
    }

    for (; i < count; ++i) {
        results[i] = lookup_avx512(buckets, mask, fps[i], i1s[i], i2s[i]);
    }
}

} // namespace bchaves::core
#endif
