/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Cuckoo Filter adaptativo com despacho SIMD e alinhamento de cache.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#include <vector>
#include <cstdint>
#include <cstring>
#include <memory>
#include <functional>
#include "system/types.hpp"

namespace bchaves::core {

/**
 * @brief Estrutura de despacho para kernels especializados de Cuckoo Filter.
 */
struct CuckooKernel {
    typedef bool (*LookupFunc)(const uint16_t* buckets, size_t mask, uint16_t fp, size_t i1, size_t i2);
    typedef void (*BatchLookupFunc)(const uint16_t* buckets, size_t mask, const uint16_t* fps, const size_t* i1s, const size_t* i2s, bool* results, size_t count);

    LookupFunc lookup;
    BatchLookupFunc batch_lookup;
};

/**
 * @brief Cuckoo Filter de alta performance que se adapta ao hardware (SIMD, Cache, NUMA).
 */
class AdaptiveCuckooFilter {
public:
    static constexpr size_t kEntriesPerBucket = 4;
    static constexpr size_t kMaxCuckooCount = 500;
    static constexpr size_t kBucketSize = kEntriesPerBucket * sizeof(uint16_t); // 8 bytes

    AdaptiveCuckooFilter(size_t num_items, const system::HardwareInfo& hw);
    ~AdaptiveCuckooFilter();
    AdaptiveCuckooFilter(const AdaptiveCuckooFilter&) = delete;
    AdaptiveCuckooFilter& operator=(const AdaptiveCuckooFilter&) = delete;
    AdaptiveCuckooFilter(AdaptiveCuckooFilter&& other) noexcept;
    AdaptiveCuckooFilter& operator=(AdaptiveCuckooFilter&& other) noexcept;

    // Inserção (Scalar, não crítico para throughput de busca)
    bool insert(const uint8_t* hash160);
    
    // Busca Individual
    bool lookup(const uint8_t* hash160) const;
    
    // Busca em Lote (SIMD-Optimized)
    void lookup_batch(const uint8_t* hash160_batch, bool* results, size_t count) const;

    // Codificação determinística para inteiros uint64_t (com mistura SplitMix64 para evitar colapso de zeros)
    static inline void encode_u64(uint64_t val, uint8_t out[20]) noexcept {
        uint64_t h = val * 0x9e3779b97f4a7c15ULL;
        h ^= h >> 30;
        h *= 0xbf58476d1ce4e5b9ULL;
        h ^= h >> 27;
        std::memset(out, 0, 20);
        std::memcpy(out, &val, 8);
        std::memcpy(out + 8, &h, 8);
    }

    // Sobrecargas para uint64_t (com mistura SplitMix64 para evitar colapso de zeros)
    bool insert(uint64_t val) {
        uint8_t buf[20];
        encode_u64(val, buf);
        return insert(buf);
    }

    bool lookup(uint64_t val) const {
        uint8_t buf[20];
        encode_u64(val, buf);
        return lookup(buf);
    }

    size_t size() const { return m_count; }
    size_t capacity() const { return m_capacity_pow2 * kEntriesPerBucket; }

private:
    uint16_t* m_buckets = nullptr; 
    size_t m_capacity_pow2 = 0;
    size_t m_bucket_mask = 0;
    size_t m_count = 0;
    size_t m_alloc_size = 0;
    bool m_use_huge_pages = false;
    bool m_has_victim = false;
    uint16_t m_victim_fp = 0;
    size_t m_victim_i1 = 0;
    size_t m_victim_i2 = 0;
    CuckooKernel m_kernel;

    void release() noexcept;

    // Inicializa os kernels baseado nas features da CPU
    void select_kernels(const system::HardwareInfo& hw);

    // Hashing helpers baseados em Zero-Cost (aproveitando o HASH160)
    static inline uint16_t derive_fingerprint(const uint8_t* data) {
        uint16_t fp = (static_cast<uint16_t>(data[0]) << 8) | data[1];
        if (fp == 0) {
            fp = (static_cast<uint16_t>(data[8]) << 8) | data[9];
        }
        return (fp == 0) ? 1 : fp;
    }

    inline size_t derive_index(const uint8_t* data) const {
        uint64_t idx;
        std::memcpy(&idx, data + 2, 8);
        if (idx == 0) {
            std::memcpy(&idx, data + 8, 8);
        }
        return idx & m_bucket_mask;
    }

    inline size_t alt_index(size_t i, uint16_t fp) const {
        // Avalanche mix em fp + bit 0 forçado a 1 para garantir involução e i2 != i1 (para >= 2 buckets)
        uint64_t h = static_cast<uint64_t>(fp) * 0x9e3779b97f4a7c15ULL;
        h ^= h >> 30;
        h *= 0xbf58476d1ce4e5b9ULL;
        h ^= h >> 27;
        return (i ^ (static_cast<size_t>(h) | 1ULL)) & m_bucket_mask;
    }

    bool insert_internal(uint16_t fp, size_t i1);
};

} // namespace bchaves::core
