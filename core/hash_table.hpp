/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Tabela Hash de endereçamento aberto otimizada para armadilhas.
 *            Entradas de 64 bytes alinhadas em cache line + vetor denso de flags.
 */
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#if defined(_WIN32)
#include <malloc.h>
#endif
#include "core/secp256k1.hpp"
#include "system/hardware.hpp"

namespace bchaves::core {

struct alignas(64) TrapEntry {
    uint64_t x[4];
    uint64_t dist[4];
};
static_assert(sizeof(TrapEntry) == 64, "TrapEntry must fit in a single 64-byte cache line");

class TrapTable {
public:
    explicit TrapTable(size_t capacity) {
        if (capacity > (std::numeric_limits<size_t>::max() / sizeof(TrapEntry)) >> 1) {
            throw std::bad_alloc();
        }
        m_capacity = 1;
        while (m_capacity < capacity) m_capacity <<= 1;
        m_mask = m_capacity - 1;

        constexpr size_t kHugeThreshold = 1024ULL * 1024ULL;
        const size_t entries_bytes = m_capacity * sizeof(TrapEntry);
        m_alloc_size = ((entries_bytes + 63ULL) / 64ULL) * 64ULL;

        if (m_alloc_size >= kHugeThreshold) {
            m_entries = static_cast<TrapEntry*>(bchaves::system::allocate_huge_pages(m_alloc_size));
            m_use_huge_pages = (m_entries != nullptr);
        }
        if (!m_entries) {
#if defined(_WIN32)
            m_entries = static_cast<TrapEntry*>(_aligned_malloc(m_alloc_size, 64));
#else
            if (posix_memalign(reinterpret_cast<void**>(&m_entries), 64, m_alloc_size) != 0) {
                m_entries = nullptr;
            }
#endif
            m_use_huge_pages = false;
        }

        m_flags = static_cast<uint8_t*>(std::calloc(m_capacity, sizeof(uint8_t)));
        if (!m_entries || !m_flags) {
            release();
            throw std::bad_alloc();
        }
        std::memset(m_entries, 0, m_alloc_size);
    }

    ~TrapTable() {
        release();
    }

    TrapTable(const TrapTable&) = delete;
    TrapTable& operator=(const TrapTable&) = delete;

    TrapTable(TrapTable&& other) noexcept
        : m_entries(other.m_entries),
          m_flags(other.m_flags),
          m_capacity(other.m_capacity),
          m_mask(other.m_mask),
          m_alloc_size(other.m_alloc_size),
          m_use_huge_pages(other.m_use_huge_pages) {
        other.m_entries = nullptr;
        other.m_flags = nullptr;
        other.m_capacity = 0;
        other.m_mask = 0;
        other.m_alloc_size = 0;
        other.m_use_huge_pages = false;
    }

    TrapTable& operator=(TrapTable&& other) noexcept {
        if (this != &other) {
            release();
            m_entries = other.m_entries;
            m_flags = other.m_flags;
            m_capacity = other.m_capacity;
            m_mask = other.m_mask;
            m_alloc_size = other.m_alloc_size;
            m_use_huge_pages = other.m_use_huge_pages;
            other.m_entries = nullptr;
            other.m_flags = nullptr;
            other.m_capacity = 0;
            other.m_mask = 0;
            other.m_alloc_size = 0;
            other.m_use_huge_pages = false;
        }
        return *this;
    }

    static inline uint64_t hash_key(const BigInt& x) noexcept {
        uint64_t h = x.limbs[1] ^ (x.limbs[0] * 0x9e3779b97f4a7c15ULL);
        h ^= h >> 30;
        h *= 0xbf58476d1ce4e5b9ULL;
        h ^= h >> 27;
        h *= 0x94d049bb133111ebULL;
        h ^= h >> 31;
        return h;
    }

    bool insert(const BigInt& x, bool x_odd, const BigInt& dist, bool is_wild) {
        const size_t h = static_cast<size_t>(hash_key(x)) & m_mask;
        for (size_t i = 0; i < 128; ++i) {
            const size_t idx = (h + i) & m_mask;
            const uint8_t fl = m_flags[idx];
            if (!(fl & 1u)) {
                std::memcpy(m_entries[idx].x, x.limbs.data(), 32);
                std::memcpy(m_entries[idx].dist, dist.limbs.data(), 32);
                m_flags[idx] = static_cast<uint8_t>(1u | (x_odd ? 2u : 0u) | (is_wild ? 4u : 0u));
                return true;
            }
            bool match = true;
            for (int j = 0; j < 4; ++j) {
                if (m_entries[idx].x[j] != x.limbs[j]) { match = false; break; }
            }
            if (match && ((fl & 2u) != 0) == x_odd) return true;
        }
        return false;
    }

    bool lookup(const BigInt& x, bool x_odd, BigInt& out_dist, bool& out_is_wild) const {
        const size_t h = static_cast<size_t>(hash_key(x)) & m_mask;
        for (size_t i = 0; i < 128; ++i) {
            const size_t idx = (h + i) & m_mask;
            const uint8_t fl = m_flags[idx];
            if (!(fl & 1u)) return false;

            bool match = true;
            for (int j = 0; j < 4; ++j) {
                if (m_entries[idx].x[j] != x.limbs[j]) { match = false; break; }
            }
            if (match && ((fl & 2u) != 0) == x_odd) {
                std::memcpy(out_dist.limbs.data(), m_entries[idx].dist, 32);
                out_is_wild = (fl & 4u) != 0;
                return true;
            }
        }
        return false;
    }

    void clear() {
        if (m_flags && m_capacity > 0) {
            std::memset(m_flags, 0, m_capacity);
        }
    }

    size_t capacity() const { return m_capacity; }
    const TrapEntry* entries() const { return m_entries; }
    uint8_t entry_flags(size_t idx) const { return m_flags[idx]; }

private:
    void release() noexcept {
        if (m_entries) {
            if (m_use_huge_pages) {
                bchaves::system::free_huge_pages(m_entries, m_alloc_size);
            } else {
#if defined(_WIN32)
                _aligned_free(m_entries);
#else
                free(m_entries);
#endif
            }
            m_entries = nullptr;
        }
        if (m_flags) {
            std::free(m_flags);
            m_flags = nullptr;
        }
    }

    TrapEntry* m_entries = nullptr;
    uint8_t* m_flags = nullptr;
    size_t m_capacity = 0;
    size_t m_mask = 0;
    size_t m_alloc_size = 0;
    bool m_use_huge_pages = false;
};

} // namespace bchaves::core
