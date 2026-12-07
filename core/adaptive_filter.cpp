/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Implementação base do AdaptiveCuckooFilter.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "core/adaptive_filter.hpp"
#include "system/hardware.hpp"
#include <cstdlib>
#include <algorithm>
#include <new>

#if defined(_WIN32)
#include <malloc.h>
#else
#include <stdlib.h>
#endif

namespace bchaves::core {

namespace {

// Kernels Escalares (Fallback)
bool lookup_scalar(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2) {
    (void)mask;
    const uint16_t* b1 = &buckets[i1 * 4];
    const uint16_t* b2 = &buckets[i2 * 4];
    
    if (b1[0] == fp || b1[1] == fp || b1[2] == fp || b1[3] == fp) return true;
    if (b2[0] == fp || b2[1] == fp || b2[2] == fp || b2[3] == fp) return true;
    
    return false;
}

void batch_lookup_scalar(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        results[i] = lookup_scalar(buckets, mask, fps[i], i1s[i], i2s[i]);
    }
}

} // namespace

AdaptiveCuckooFilter::AdaptiveCuckooFilter(size_t num_items, const system::HardwareInfo& hw) {
    // Calcula capacidade (potência de 2), garantindo ao menos 2 buckets para sets pequenos
    size_t min_buckets = ((num_items + kEntriesPerBucket - 1) / kEntriesPerBucket);
    size_t num_buckets = std::max<size_t>(2, (min_buckets * 5) / 4 + 1);
    m_capacity_pow2 = 1;
    while (m_capacity_pow2 < num_buckets) m_capacity_pow2 <<= 1;
    m_bucket_mask = m_capacity_pow2 - 1;
    
    size_t total_size = ((m_capacity_pow2 * kBucketSize) + 64 + 63) & ~size_t(63);
    m_alloc_size = total_size;
    constexpr size_t kHugeThreshold = 1024ULL * 1024ULL;
    if (total_size >= kHugeThreshold) {
        m_buckets = static_cast<uint16_t*>(bchaves::system::allocate_huge_pages(total_size));
        m_use_huge_pages = (m_buckets != nullptr);
    } else {
        m_buckets = nullptr;
        m_use_huge_pages = false;
    }
    if (!m_buckets) {
        // Fallback final: alocação convencional
#if defined(_WIN32)
        m_buckets = static_cast<uint16_t*>(_aligned_malloc(total_size, 64));
#else
        if (posix_memalign(reinterpret_cast<void**>(&m_buckets), 64, total_size) != 0) {
            m_buckets = nullptr;
        }
#endif
        m_use_huge_pages = false;
    }

    if (!m_buckets) {
        throw std::bad_alloc();
    }
    std::memset(m_buckets, 0, total_size);
    
    m_count = 0;
    
    // Seleciona os kernels baseados no hardware
    select_kernels(hw);
}

void AdaptiveCuckooFilter::release() noexcept {
    if (m_buckets) {
        if (m_use_huge_pages) {
            bchaves::system::free_huge_pages(m_buckets, m_alloc_size);
        } else {
#if defined(_WIN32)
            _aligned_free(m_buckets);
#else
            free(m_buckets);
#endif
        }
        m_buckets = nullptr;
    }
    m_capacity_pow2 = 0;
    m_bucket_mask = 0;
    m_count = 0;
    m_alloc_size = 0;
    m_use_huge_pages = false;
    m_has_victim = false;
    m_victim_fp = 0;
    m_victim_i1 = 0;
    m_victim_i2 = 0;
}

AdaptiveCuckooFilter::~AdaptiveCuckooFilter() {
    release();
}

AdaptiveCuckooFilter::AdaptiveCuckooFilter(AdaptiveCuckooFilter&& other) noexcept
    : m_buckets(other.m_buckets),
      m_capacity_pow2(other.m_capacity_pow2),
      m_bucket_mask(other.m_bucket_mask),
      m_count(other.m_count),
      m_alloc_size(other.m_alloc_size),
      m_use_huge_pages(other.m_use_huge_pages),
      m_has_victim(other.m_has_victim),
      m_victim_fp(other.m_victim_fp),
      m_victim_i1(other.m_victim_i1),
      m_victim_i2(other.m_victim_i2),
      m_kernel(other.m_kernel) {
    other.m_buckets = nullptr;
    other.m_capacity_pow2 = 0;
    other.m_bucket_mask = 0;
    other.m_count = 0;
    other.m_alloc_size = 0;
    other.m_use_huge_pages = false;
    other.m_has_victim = false;
    other.m_victim_fp = 0;
    other.m_victim_i1 = 0;
    other.m_victim_i2 = 0;
}

AdaptiveCuckooFilter& AdaptiveCuckooFilter::operator=(AdaptiveCuckooFilter&& other) noexcept {
    if (this != &other) {
        release();
        m_buckets = other.m_buckets;
        m_capacity_pow2 = other.m_capacity_pow2;
        m_bucket_mask = other.m_bucket_mask;
        m_count = other.m_count;
        m_alloc_size = other.m_alloc_size;
        m_use_huge_pages = other.m_use_huge_pages;
        m_has_victim = other.m_has_victim;
        m_victim_fp = other.m_victim_fp;
        m_victim_i1 = other.m_victim_i1;
        m_victim_i2 = other.m_victim_i2;
        m_kernel = other.m_kernel;
        other.m_buckets = nullptr;
        other.m_capacity_pow2 = 0;
        other.m_bucket_mask = 0;
        other.m_count = 0;
        other.m_alloc_size = 0;
        other.m_use_huge_pages = false;
        other.m_has_victim = false;
        other.m_victim_fp = 0;
        other.m_victim_i1 = 0;
        other.m_victim_i2 = 0;
    }
    return *this;
}

#if defined(__x86_64__) || defined(__i386__)
extern bool lookup_avx2(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2);
extern void batch_lookup_avx2(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count);

extern bool lookup_avx512(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2);
extern void batch_lookup_avx512(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count);

extern bool lookup_sse4(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2);
extern void batch_lookup_sse4(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count);
#endif

#if defined(__aarch64__) || defined(__arm__)
extern bool lookup_neon(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2);
extern void batch_lookup_neon(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count);
#endif

void AdaptiveCuckooFilter::select_kernels(const system::HardwareInfo& hw) {
    // Default Fallback
    m_kernel.lookup = lookup_scalar;
    m_kernel.batch_lookup = batch_lookup_scalar;

    // Despacho baseado nas features detectadas e arquitetura compilada
#if defined(__x86_64__) || defined(__i386__)
    if (hw.features & system::cpu_avx512) {
        m_kernel.lookup = lookup_avx512;
        m_kernel.batch_lookup = batch_lookup_avx512;
    } else if (hw.features & system::cpu_avx2) {
        m_kernel.lookup = lookup_avx2;
        m_kernel.batch_lookup = batch_lookup_avx2;
    } else if (hw.features & system::cpu_sse4) {
        m_kernel.lookup = lookup_sse4;
        m_kernel.batch_lookup = batch_lookup_sse4;
    }
#elif defined(__aarch64__) || defined(__arm__)
    if (hw.features & system::cpu_neon) {
        m_kernel.lookup = lookup_neon;
        m_kernel.batch_lookup = batch_lookup_neon;
    }
#else
    (void)hw;
#endif
}

bool AdaptiveCuckooFilter::insert(const uint8_t* hash160) {
    if (m_has_victim) {
        if (insert_internal(m_victim_fp, m_victim_i1) || insert_internal(m_victim_fp, m_victim_i2)) {
            m_has_victim = false;
        }
    }

    uint16_t fp = derive_fingerprint(hash160);
    size_t i1 = derive_index(hash160);
    size_t i2 = alt_index(i1, fp);

    if (insert_internal(fp, i1) || insert_internal(fp, i2)) {
        m_count++;
        return true;
    }

    // Refuse displacement if victim stash is still occupied, preserving no-false-negative invariant
    if (m_has_victim) {
        return false;
    }

    // Cuckoo Displacement usando um PRNG simples (Xorshift64) semeado pelo item
    uint64_t rng = static_cast<uint64_t>(i1) ^ (static_cast<uint64_t>(fp) << 16) ^ 0x9e3779b97f4a7c15ULL;
    if (rng == 0) rng = 0x9e3779b97f4a7c15ULL;
    size_t cur_i = i1;
    for (size_t n = 0; n < kMaxCuckooCount; ++n) {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;

        size_t slot = rng % kEntriesPerBucket;
        uint16_t* bucket = &m_buckets[cur_i * kEntriesPerBucket];

        uint16_t old_fp = bucket[slot];
        bucket[slot] = fp;
        fp = old_fp;

        cur_i = alt_index(cur_i, fp);
        if (insert_internal(fp, cur_i)) {
            m_count++;
            return true;
        }
    }

    // Preserve last kicked entry in 1-item victim stash instead of dropping or mis-bucketing it
    m_has_victim = true;
    m_victim_fp = fp;
    m_victim_i1 = cur_i;
    m_victim_i2 = alt_index(cur_i, fp);
    m_count++;
    return true;
}

bool AdaptiveCuckooFilter::insert_internal(uint16_t fp, size_t i) {
    uint16_t* bucket = &m_buckets[i * kEntriesPerBucket];
    for (size_t s = 0; s < kEntriesPerBucket; ++s) {
        if (bucket[s] == 0) {
            bucket[s] = fp;
            return true;
        }
    }
    return false;
}

bool AdaptiveCuckooFilter::lookup(const uint8_t* hash160) const {
    uint16_t fp = derive_fingerprint(hash160);
    size_t i1 = derive_index(hash160);
    size_t i2 = alt_index(i1, fp);
    if (m_kernel.lookup(m_buckets, m_bucket_mask, fp, i1, i2)) {
        return true;
    }
    return m_has_victim && fp == m_victim_fp && (i1 == m_victim_i1 || i1 == m_victim_i2);
}

void AdaptiveCuckooFilter::lookup_batch(const uint8_t* hash160_batch, bool* results, size_t count) const {
    uint16_t fps[1024];
    size_t i1s[1024];
    size_t i2s[1024];

    for (size_t offset = 0; offset < count; offset += 1024) {
        const size_t batch_size = std::min(count - offset, static_cast<size_t>(1024));
        for (size_t i = 0; i < batch_size; ++i) {
            const uint8_t* item = hash160_batch + ((offset + i) * 20);
            fps[i] = derive_fingerprint(item);
            i1s[i] = derive_index(item);
            i2s[i] = alt_index(i1s[i], fps[i]);
        }
        m_kernel.batch_lookup(m_buckets, m_bucket_mask, fps, i1s, i2s, results + offset, batch_size);
        if (m_has_victim) {
            for (size_t i = 0; i < batch_size; ++i) {
                if (fps[i] == m_victim_fp && (i1s[i] == m_victim_i1 || i1s[i] == m_victim_i2)) {
                    results[offset + i] = true;
                }
            }
        }
    }
}

} // namespace bchaves::core
