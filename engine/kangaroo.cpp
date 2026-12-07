/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Algoritmo Pollard's Kangaroo (Pure-Affine Fleet Model + van Oorschot-Wiener).
 *            Ultra-RAM Edition: Sharding uniforme via SplitMix64, salto adaptativo à frota,
 *            adição afim pura em lote (~6 mults/salto) e persistência atômica em disco.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "engine/app.hpp"
#include "core/secp256k1.hpp"
#include "core/hash.hpp"
#include "core/hash_table.hpp"
#include "core/flat_map.hpp"
#include "core/adaptive_filter.hpp"
#include "system/checkpoint.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace bchaves::engine {

namespace {

alignas(64) std::atomic<bool> g_stop_requested{false};
void handle_sig(int) { g_stop_requested = true; }

inline uint64_t splitmix64(uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

struct KangarooTrap {
    bchaves::core::BigInt distance;
    bool is_wild = false;
};

struct MappedFile {
    void* data = nullptr;
    size_t size = 0;
#ifdef _WIN32
    HANDLE hFile = INVALID_HANDLE_VALUE;
    HANDLE hMap = nullptr;
#endif

    MappedFile() = default;
    ~MappedFile() { unmap(); }

    bool map(const std::string& path) {
        unmap();
#if defined(__unix__) || defined(__APPLE__)
        int fd = open(path.c_str(), O_RDONLY);
        if (fd < 0) return false;
        struct stat st;
        if (fstat(fd, &st) < 0 || st.st_size <= 0) {
            close(fd);
            return false;
        }
        size = static_cast<size_t>(st.st_size);
        data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (data == MAP_FAILED) {
            data = nullptr;
            size = 0;
            return false;
        }
        return true;
#elif defined(_WIN32)
        hFile = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER fsize{};
        if (!GetFileSizeEx(hFile, &fsize) || fsize.QuadPart <= 0) {
            unmap();
            return false;
        }
        size = static_cast<size_t>(fsize.QuadPart);
        hMap = CreateFileMappingA(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!hMap) {
            unmap();
            return false;
        }
        data = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
        if (!data) {
            unmap();
            return false;
        }
        return true;
#else
        (void)path;
        return false;
#endif
    }

    void unmap() {
#if defined(__unix__) || defined(__APPLE__)
        if (data) munmap(data, size);
#elif defined(_WIN32)
        if (data) UnmapViewOfFile(data);
        if (hMap) CloseHandle(hMap);
        if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
        hMap = nullptr;
        hFile = INVALID_HANDLE_VALUE;
#endif
        data = nullptr;
        size = 0;
    }

    bool is_mapped() const { return data != nullptr; }
};

struct TrapKey {
    bchaves::core::BigInt x;
    bool odd = false;

    bool operator==(const TrapKey& other) const {
        return odd == other.odd && x == other.x;
    }

    bool operator<(const TrapKey& other) const {
        if (x != other.x) return x < other.x;
        return odd < other.odd;
    }
};

struct TrapKeyHasher {
    std::size_t operator()(const TrapKey& key) const noexcept {
        const uint64_t seed = key.x.limbs[1] ^ (key.x.limbs[0] * 0x9e3779b97f4a7c15ULL) ^ (key.odd ? 0x517cc1b727220a95ULL : 0ULL);
        return static_cast<std::size_t>(splitmix64(seed));
    }
};

struct TrapShard {
    std::mutex mtx;
    std::shared_mutex disk_mtx;
    std::unique_ptr<bchaves::core::TrapTable> table;
};

static constexpr std::size_t kFleetSize = 512;
static constexpr std::size_t kCheckpointWordsPerKangaroo = 3;

struct AffineFleetState {
    std::vector<bchaves::core::BigInt> px;
    std::vector<bchaves::core::BigInt> py;
    std::vector<bchaves::core::BigInt> dist;
    std::vector<bchaves::core::BigInt> dx;
    std::vector<bchaves::core::BigInt> dx_inv;
    std::vector<bool> is_wild;

    explicit AffineFleetState(size_t n)
        : px(n), py(n), dist(n), dx(n), dx_inv(n), is_wild(n, false) {}
};

struct KangarooWorkerState {
    std::mutex mutex;
    AffineFleetState fleet;

    KangarooWorkerState() : fleet(kFleetSize) {}
};

struct Jump {
    bchaves::core::Secp256k1Point point;
    bchaves::core::BigInt distance;
};

static constexpr uint32_t TRAP_MAGIC = 0x42544B47; // "BTKG"
static constexpr uint32_t TRAP_VERSION = 4;
static constexpr size_t TRAP_HEADER_SIZE = 4 + 4 + 32 * 4;
static constexpr size_t TRAP_ENTRY_SIZE = 32 + 1 + 32 + 1;

alignas(64) std::array<Jump, 64> g_jump_table;

std::vector<std::array<std::uint8_t, 32>> snapshot_worker_states(
    const std::vector<std::unique_ptr<KangarooWorkerState>>& workers) {
    std::vector<std::array<std::uint8_t, 32>> snapshot;
    snapshot.reserve(workers.size() * kFleetSize * kCheckpointWordsPerKangaroo);
    for (const auto& worker : workers) {
        std::lock_guard<std::mutex> lock(worker->mutex);
        for (std::size_t i = 0; i < kFleetSize; ++i) {
            snapshot.push_back(bchaves::core::to_bytes32(worker->fleet.px[i]));
            snapshot.push_back(bchaves::core::to_bytes32(worker->fleet.py[i]));
            snapshot.push_back(bchaves::core::to_bytes32(worker->fleet.dist[i]));
        }
    }
    return snapshot;
}

bool restore_worker_states(const bchaves::system::CheckpointState& checkpoint,
                           std::vector<std::unique_ptr<KangarooWorkerState>>& workers) {
    const std::size_t expected_words = workers.size() * kFleetSize * kCheckpointWordsPerKangaroo;
    if (checkpoint.worker_currents.size() != expected_words) {
        return false;
    }

    std::size_t offset = 0;
    for (auto& worker : workers) {
        std::lock_guard<std::mutex> lock(worker->mutex);
        for (std::size_t i = 0; i < kFleetSize; ++i) {
            worker->fleet.px[i] = bchaves::core::bytes32_to_bigint(checkpoint.worker_currents[offset++]);
            worker->fleet.py[i] = bchaves::core::bytes32_to_bigint(checkpoint.worker_currents[offset++]);
            worker->fleet.dist[i] = bchaves::core::bytes32_to_bigint(checkpoint.worker_currents[offset++]);
        }
    }
    return true;
}

inline int clz64_portable(uint64_t x) {
    if (x == 0) return 64;
#ifdef _MSC_VER
    unsigned long idx = 0;
    _BitScanReverse64(&idx, x);
    return static_cast<int>(63 - idx);
#else
    return __builtin_clzll(x);
#endif
}

int compute_range_bits(const bchaves::core::BigInt& range_width) {
    int width_bits = 0;
    for (int limb = 3; limb >= 0; --limb) {
        if (range_width.limbs[limb] != 0) {
            width_bits = limb * 64 + (63 - clz64_portable(range_width.limbs[limb]));
            break;
        }
    }
    return width_bits;
}

bchaves::core::BigInt compute_proportional_offset(const bchaves::core::BigInt& width,
                                                  uint64_t idx,
                                                  uint64_t total) {
    if (idx == 0 || total == 0) return bchaves::core::BigInt(0);
    const bchaves::core::BigInt total_b(total);
    const bchaves::core::BigInt idx_b(idx);
    const bchaves::core::BigInt q = width / total_b;
    const bchaves::core::BigInt r = width % total_b;
    return (q * idx_b) + ((r * idx_b) / total_b);
}

void init_jump_table(const bchaves::core::BigInt& range_width, uint64_t total_kangaroos) {
    const int width_bits = compute_range_bits(range_width);
    int m_bits = 0;
    if (total_kangaroos > 1) {
        m_bits = 63 - clz64_portable(total_kangaroos);
    }
    // Optimal van Oorschot-Wiener mean jump: s_bar ~ (m * sqrt(W)) / 4
    // Com bits inferiores pseudoaleatórios + bit 0 = 1 para garantir gcd(saltos) = 1.
    const int opt_center = width_bits / 2 + m_bits - 2;
    const int upper_cap = std::min(120, std::max(4, width_bits - 4));
    const int max_exp = std::clamp(opt_center + 2, 4, upper_cap);
    const int span = std::min(21, max_exp + 1);
    const int min_exp = std::max(1, max_exp - span + 1);

    for (int i = 0; i < 64; ++i) {
        const int exp = min_exp + (i % (max_exp - min_exp + 1));
        const uint64_t rnd = splitmix64(0x9e3779b97f4a7c15ULL * static_cast<uint64_t>(i + 1));
        bchaves::core::BigInt d = bchaves::core::BigInt(1) << static_cast<std::size_t>(exp);
        if (exp < 64) {
            const uint64_t low_mask = (1ULL << exp) - 1ULL;
            d.limbs[0] |= (rnd & low_mask);
        } else {
            d.limbs[0] |= rnd;
        }
        if ((i & 1) == 0) {
            d.limbs[0] |= 1ULL;
        } else {
            d.limbs[0] &= ~1ULL;
        }
        g_jump_table[i].distance = d;
        g_jump_table[i].point = bchaves::core::secp256k1_multiply(d);
    }
}

uint64_t trap_filter_hash(const TrapKey& key) noexcept {
    // Mix limbs[0..1] + parity so trailing DP zeros never cluster into shard 0 or collapse fingerprints
    const uint64_t mixed = key.x.limbs[1] ^ (key.x.limbs[0] * 0x9e3779b97f4a7c15ULL) ^ (key.odd ? 0x517cc1b727220a95ULL : 0ULL);
    return splitmix64(mixed);
}

bool candidate_matches_target(const bchaves::core::BigInt& candidate,
                              const bchaves::core::Secp256k1Point& target) {
    if (candidate.is_zero() || candidate >= bchaves::core::kCurveOrder) {
        return false;
    }
    const bchaves::core::Secp256k1Point pub = bchaves::core::secp256k1_multiply(candidate);
    return !pub.infinity && pub.x == target.x && pub.y == target.y;
}

bool write_trap_header(std::ofstream& out,
                       const bchaves::core::BigInt& range_start,
                       const bchaves::core::BigInt& range_end,
                       const bchaves::core::Secp256k1Point& target_y) {
    out.write(reinterpret_cast<const char*>(&TRAP_MAGIC), 4);
    out.write(reinterpret_cast<const char*>(&TRAP_VERSION), 4);
    out.write(reinterpret_cast<const char*>(range_start.limbs.data()), 32);
    out.write(reinterpret_cast<const char*>(range_end.limbs.data()), 32);
    out.write(reinterpret_cast<const char*>(target_y.x.limbs.data()), 32);
    out.write(reinterpret_cast<const char*>(target_y.y.limbs.data()), 32);
    return out.good();
}

bool validate_trap_header_raw(const void* data, size_t size,
                              const bchaves::core::BigInt& range_start,
                              const bchaves::core::BigInt& range_end,
                              const bchaves::core::Secp256k1Point& target_y) {
    if (size < TRAP_HEADER_SIZE) return false;
    const uint8_t* ptr = static_cast<const uint8_t*>(data);

    uint32_t magic = 0, version = 0;
    std::memcpy(&magic, ptr, 4);
    std::memcpy(&version, ptr + 4, 4);
    if (magic != TRAP_MAGIC || version != TRAP_VERSION) return false;

    for (int i = 0; i < 4; ++i) {
        uint64_t s_l = 0, e_l = 0, tx_l = 0, ty_l = 0;
        std::memcpy(&s_l, ptr + 8 + i * 8, 8);
        std::memcpy(&e_l, ptr + 40 + i * 8, 8);
        std::memcpy(&tx_l, ptr + 72 + i * 8, 8);
        std::memcpy(&ty_l, ptr + 104 + i * 8, 8);
        if (s_l != range_start.limbs[i] || e_l != range_end.limbs[i] ||
            tx_l != target_y.x.limbs[i] || ty_l != target_y.y.limbs[i]) {
            return false;
        }
    }
    return true;
}

bool validate_trap_header(std::ifstream& in,
                          const bchaves::core::BigInt& range_start,
                          const bchaves::core::BigInt& range_end,
                          const bchaves::core::Secp256k1Point& target_y) {
    uint32_t magic = 0, version = 0;
    bchaves::core::BigInt file_start, file_end, file_tx, file_ty;

    in.read(reinterpret_cast<char*>(&magic), 4);
    in.read(reinterpret_cast<char*>(&version), 4);
    in.read(reinterpret_cast<char*>(file_start.limbs.data()), 32);
    in.read(reinterpret_cast<char*>(file_end.limbs.data()), 32);
    in.read(reinterpret_cast<char*>(file_tx.limbs.data()), 32);
    in.read(reinterpret_cast<char*>(file_ty.limbs.data()), 32);

    if (!in.good()) return false;
    if (magic != TRAP_MAGIC || version != TRAP_VERSION) return false;
    return file_start == range_start && file_end == range_end &&
           file_tx == target_y.x && file_ty == target_y.y;
}

uint64_t load_traps_from_disk(std::vector<TrapShard>& shards,
                              bchaves::core::AdaptiveCuckooFilter& filter,
                              std::atomic<bool>& filter_complete,
                              const bchaves::core::BigInt& range_start,
                              const bchaves::core::BigInt& range_end,
                              const bchaves::core::Secp256k1Point& target_y,
                              const std::string& trap_dir) {
    uint64_t loaded = 0;
    std::error_code ec;
    if (!std::filesystem::exists(trap_dir, ec)) return 0;

    auto start_time = std::chrono::steady_clock::now();
    std::cout << "[+] Cold Boot: Carregando armadilhas do disco...\n";

    for (int i = 0; i < 64; ++i) {
        std::string filename = trap_dir + "/shard_" + std::to_string(i) + ".bin";
        MappedFile mf;
        if (!mf.map(filename)) continue;
        if (!validate_trap_header_raw(mf.data, mf.size, range_start, range_end, target_y)) continue;

        const size_t num_entries = (mf.size - TRAP_HEADER_SIZE) / TRAP_ENTRY_SIZE;
        const uint8_t* ptr = static_cast<const uint8_t*>(mf.data) + TRAP_HEADER_SIZE;

        for (size_t k = 0; k < num_entries; ++k) {
            TrapKey key;
            bchaves::core::BigInt distance;
            std::memcpy(key.x.limbs.data(), ptr, 32);
            key.odd = ptr[32] != 0;
            std::memcpy(distance.limbs.data(), ptr + 33, 32);
            const bool wild = ptr[65] != 0;
            ptr += TRAP_ENTRY_SIZE;

            const uint64_t hash = trap_filter_hash(key);
            const int shard_idx = static_cast<int>(hash & 63ULL);
            auto& shard = shards[shard_idx];
            std::lock_guard<std::mutex> lock(shard.mtx);
            if (!shard.table) shard.table = std::make_unique<bchaves::core::TrapTable>(1024);
            if (shard.table->insert(key.x, key.odd, distance, wild)) {
                if (!filter.insert(hash)) {
                    filter_complete.store(false, std::memory_order_relaxed);
                }
                ++loaded;
            }
        }
    }

    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_time).count();
    std::cout << "[+] Cold Boot concluido: " << loaded
              << " armadilhas carregadas em " << elapsed << "ms\n";
    return loaded;
}

bool lookup_trap_on_disk(const std::string& trap_dir,
                         TrapShard& shard,
                         int shard_idx,
                         const TrapKey& target_key,
                         KangarooTrap& out_trap,
                         const bchaves::core::BigInt& range_start,
                         const bchaves::core::BigInt& range_end,
                         const bchaves::core::Secp256k1Point& target_y) {
    std::shared_lock<std::shared_mutex> disk_lock(shard.disk_mtx);
    std::string filename = trap_dir + "/shard_" + std::to_string(shard_idx) + ".bin";
    MappedFile mf;
    if (!mf.map(filename)) return false;
    if (!validate_trap_header_raw(mf.data, mf.size, range_start, range_end, target_y)) return false;

    if (mf.size < TRAP_HEADER_SIZE + TRAP_ENTRY_SIZE) return false;

    const uint64_t num_entries = (mf.size - TRAP_HEADER_SIZE) / TRAP_ENTRY_SIZE;
    uint64_t low = 0;
    uint64_t high = num_entries - 1;
    const uint8_t* base = static_cast<const uint8_t*>(mf.data) + TRAP_HEADER_SIZE;

    while (low <= high) {
        const uint64_t mid = low + (high - low) / 2;
        const uint8_t* ptr = base + mid * TRAP_ENTRY_SIZE;

        TrapKey key;
        std::memcpy(key.x.limbs.data(), ptr, 32);
        key.odd = ptr[32] != 0;

        if (key == target_key) {
            std::memcpy(out_trap.distance.limbs.data(), ptr + 33, 32);
            out_trap.is_wild = ptr[65] != 0;
            return true;
        }
        if (key < target_key) {
            low = mid + 1;
        } else {
            if (mid == 0) break;
            high = mid - 1;
        }
    }
    return false;
}

void dump_shards_to_disk(const std::string& trap_dir,
                         std::vector<TrapShard>& shards,
                         const bchaves::core::BigInt& range_start,
                         const bchaves::core::BigInt& range_end,
                         const bchaves::core::Secp256k1Point& target_y,
                         bool clear_ram_after_snapshot,
                         std::atomic<uint64_t>& total_traps_in_ram,
                         std::atomic<bool>& found,
                         bchaves::core::BigInt& solution,
                         std::mutex& sol_mtx) {
    std::error_code ec;
    std::filesystem::create_directories(trap_dir, ec);
    uint64_t total_dumped = 0;

    for (int i = 0; i < 64; ++i) {
        auto& shard = shards[i];
        std::vector<std::pair<TrapKey, KangarooTrap>> ram_snapshot;
        {
            std::lock_guard<std::mutex> lock(shard.mtx);
            if (!shard.table || shard.table->capacity() == 0) continue;
            const auto* entries = shard.table->entries();
            for (size_t k = 0; k < shard.table->capacity(); ++k) {
                const uint8_t fl = shard.table->entry_flags(k);
                if (fl & 1u) {
                    TrapKey key;
                    std::memcpy(key.x.limbs.data(), entries[k].x, 32);
                    key.odd = (fl & 2u) != 0;
                    KangarooTrap trap;
                    std::memcpy(trap.distance.limbs.data(), entries[k].dist, 32);
                    trap.is_wild = (fl & 4u) != 0;
                    ram_snapshot.emplace_back(key, trap);
                }
            }
            if (clear_ram_after_snapshot && !ram_snapshot.empty()) {
                shard.table->clear();
                total_traps_in_ram.fetch_sub(
                    std::min<uint64_t>(ram_snapshot.size(), total_traps_in_ram.load(std::memory_order_relaxed)),
                    std::memory_order_relaxed);
            }
        }
        if (ram_snapshot.empty()) continue;

        const std::string filename = trap_dir + "/shard_" + std::to_string(i) + ".bin";
        bchaves::core::FlatHashMap<TrapKey, KangarooTrap, TrapKeyHasher> merged(ram_snapshot.size() * 2 + 64);

        {
            std::shared_lock<std::shared_mutex> disk_read_lock(shard.disk_mtx);
            std::ifstream in(filename, std::ios::binary);
            if (in.is_open() && validate_trap_header(in, range_start, range_end, target_y)) {
                while (in.good() && !in.eof()) {
                    TrapKey key;
                    bchaves::core::BigInt distance;
                    uint8_t odd = 0, wild = 0;
                    in.read(reinterpret_cast<char*>(key.x.limbs.data()), 32);
                    in.read(reinterpret_cast<char*>(&odd), 1);
                    in.read(reinterpret_cast<char*>(distance.limbs.data()), 32);
                    in.read(reinterpret_cast<char*>(&wild), 1);
                    if (!in.good()) break;
                    key.odd = odd != 0;
                    merged[key] = {distance, wild != 0};
                }
            }
        }

        for (const auto& [k, t] : ram_snapshot) {
            if (const auto* prev = merged.find(k); prev != nullptr && prev->is_wild != t.is_wild) {
                const bchaves::core::BigInt candidate = t.is_wild
                    ? bchaves::core::mod_sub(prev->distance, t.distance, bchaves::core::kCurveOrder)
                    : bchaves::core::mod_sub(t.distance, prev->distance, bchaves::core::kCurveOrder);
                if (candidate_matches_target(candidate, target_y)) {
                    std::lock_guard<std::mutex> slock(sol_mtx);
                    if (!found.load(std::memory_order_relaxed)) {
                        solution = candidate;
                        found.store(true, std::memory_order_release);
                    }
                }
            }
            merged[k] = t;
        }

        std::vector<TrapKey> sorted_keys;
        sorted_keys.reserve(merged.size());
        for (auto it = merged.begin(); it != merged.end(); ++it) {
            auto [key, _] = *it;
            sorted_keys.push_back(key);
        }
        std::sort(sorted_keys.begin(), sorted_keys.end());

        const std::string tmp_filename = filename + ".tmp";
        {
            std::ofstream out(tmp_filename, std::ios::binary | std::ios::trunc);
            if (!out) continue;
            write_trap_header(out, range_start, range_end, target_y);
            for (const auto& key : sorted_keys) {
                const auto* trap_ptr = merged.find(key);
                const auto& trap = *trap_ptr;
                out.write(reinterpret_cast<const char*>(key.x.limbs.data()), 32);
                const uint8_t odd = key.odd ? 1 : 0;
                out.write(reinterpret_cast<const char*>(&odd), 1);
                out.write(reinterpret_cast<const char*>(trap.distance.limbs.data()), 32);
                const uint8_t wild = trap.is_wild ? 1 : 0;
                out.write(reinterpret_cast<const char*>(&wild), 1);
            }
            out.flush();
            if (!out) {
                std::filesystem::remove(tmp_filename, ec);
                continue;
            }
        }

        {
            std::unique_lock<std::shared_mutex> disk_write_lock(shard.disk_mtx);
#ifdef _WIN32
            if (MoveFileExA(tmp_filename.c_str(), filename.c_str(), MOVEFILE_REPLACE_EXISTING) == 0) {
                std::filesystem::remove(tmp_filename, ec);
                continue;
            }
#else
            std::filesystem::rename(tmp_filename, filename, ec);
            if (ec) {
                std::filesystem::remove(tmp_filename, ec);
                continue;
            }
#endif
        }
        total_dumped += merged.size();
    }

    std::cout << "\n[+] Dump merge: " << total_dumped
              << " armadilhas totais no disco (RAM + historico).\n";
}

inline void add_dist_lazy(bchaves::core::BigInt& dst, const bchaves::core::BigInt& delta) noexcept {
    unsigned __int128 sum = static_cast<unsigned __int128>(dst.limbs[0]) + delta.limbs[0];
    dst.limbs[0] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[1] + delta.limbs[1];
    dst.limbs[1] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[2] + delta.limbs[2];
    dst.limbs[2] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[3] + delta.limbs[3];
    dst.limbs[3] = static_cast<std::uint64_t>(sum);
    const std::uint64_t carry = static_cast<std::uint64_t>(sum >> 64u);

    if (carry != 0) {
        // 2^256 - kCurveOrder = 0x14551231950B75FC4402DA1732FC9BEBF
        static constexpr std::uint64_t kNegN[3] = {
            0x402DA1732FC9BEBFULL, 0x4551231950B75FC4ULL, 1ULL};
        unsigned __int128 adj = static_cast<unsigned __int128>(dst.limbs[0]) + kNegN[0];
        dst.limbs[0] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + dst.limbs[1] + kNegN[1];
        dst.limbs[1] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + dst.limbs[2] + kNegN[2];
        dst.limbs[2] = static_cast<std::uint64_t>(adj);
        dst.limbs[3] += static_cast<std::uint64_t>(adj >> 64u);
    } else if (dst.limbs[3] == 0xFFFFFFFFFFFFFFFFULL && dst >= bchaves::core::kCurveOrder) {
        dst -= bchaves::core::kCurveOrder;
    }
}

}  // namespace

int run_kangaroo(const bchaves::system::KangarooOptions& options) {
    g_stop_requested.store(false, std::memory_order_relaxed);
    auto hardware = bchaves::system::detect_hardware();
    const std::string trap_dir = options.trap_dir.value_or(std::filesystem::path("traps")).string();
    const bool persist_traps = !options.benchmark;
    const bool load_traps = persist_traps && !options.no_load;

    if (options.help) {
        std::cout << "[*] Hardware Detectado:\n"
                  << "    Cores: " << hardware.num_cores << " (Fisicos: " << hardware.num_physical_cores << ")\n"
                  << "    RAM: " << (hardware.ram_total / (1024*1024*1024)) << " GB (Livre: " << (hardware.ram_available / (1024*1024*1024)) << " GB)\n"
                  << "    Cache L3: " << (hardware.l3_cache / (1024*1024)) << " MB\n"
                  << "    Features: " << (hardware.features & bchaves::system::cpu_avx2 ? "AVX2 " : "")
                                     << (hardware.features & bchaves::system::cpu_bmi2 ? "BMI2 " : "")
                                     << (hardware.features & bchaves::system::cpu_sha_ni ? "SHA-NI " : "") << "\n";
        return 0;
    }

    std::signal(SIGINT, handle_sig);
    std::string backend_error;
    if (!configure_secp256k1_backend(options.secp256k1_backend, backend_error)) {
        std::cerr << "[E] Falha ao configurar secp256k1: " << backend_error << '\n';
        return 1;
    }
    std::cout << "[+] Iniciando Kangaroo (Pure-Affine Fleet Model)\n";

    bchaves::core::BigInt range_start, range_end;
    std::optional<std::uint32_t> range_bits;
    if (options.range.rfind("bits:", 0) == 0) {
        uint32_t bits = 0;
        try {
            bits = static_cast<uint32_t>(std::stoul(options.range.substr(5)));
        } catch (const std::exception&) {
            std::cerr << "[E] Bit range invalido.\n";
            return 1;
        }
        if (bits == 0 || bits > 256) {
            std::cerr << "[E] Bit range invalido: use entre 1 e 256.\n";
            return 1;
        }
        std::cout << "[*] Modo Bits Detectado: " << bits << "\n";
        range_bits = bits;
        range_start = (bits == 1) ? bchaves::core::BigInt(1) : (bchaves::core::BigInt(1) << (bits - 1));
        range_end = bchaves::core::BigInt(0);
        for (uint32_t b = 0; b < bits; ++b) {
            range_end.limbs[b / 64] |= (1ULL << (b % 64));
        }
        if (range_end >= bchaves::core::kCurveOrder) {
            range_end = bchaves::core::kCurveOrder - bchaves::core::BigInt(1);
        }
        if (range_start > range_end) range_start = bchaves::core::BigInt(1);
    } else {
        const size_t colon = options.range.find(':');
        if (colon == std::string::npos) {
            std::cerr << "[E] Formato de range invalido. Use -b bits ou -r start:end (HEX)\n";
            return 1;
        }
        if (!bchaves::core::parse_big_int(options.range.substr(0, colon), range_start) ||
            !bchaves::core::parse_big_int(options.range.substr(colon + 1), range_end) ||
            range_start.is_zero() || range_start > range_end || range_end >= bchaves::core::kCurveOrder) {
            std::cerr << "[E] Range hexadecimal invalido ou fora da ordem da curva (inicio >= 1).\n";
            return 1;
        }
    }

    auto target_load = bchaves::system::load_targets(options.target_path, true);
    if (target_load.entries.empty()) {
        std::cerr << "[E] Nenhuma Public Key encontrada no arquivo de alvos.\n";
        return 1;
    }
    bchaves::core::Secp256k1Point target_y = bchaves::core::deserialize_pubkey(
        target_load.entries[0].payload.data(), target_load.entries[0].payload.size());
    if (target_y.infinity) {
        std::cerr << "[E] Falha ao desserializar Ponto Y.\n";
        return 1;
    }
    std::cout << "[+] Alvo Y carregado com sucesso.\n";

    auto tune = bchaves::system::tune_for(hardware, options.auto_tune, options.threads);
    const std::uint32_t num_threads = std::max<std::uint32_t>(1, tune.threads);
    const uint64_t total_kangaroos = static_cast<uint64_t>(num_threads) * kFleetSize;

    const bchaves::core::BigInt range_width = (range_end >= range_start)
        ? (range_end - range_start + bchaves::core::BigInt(1))
        : bchaves::core::BigInt(1);
    const int width_bits = compute_range_bits(range_width);
    const uint32_t dp_bits = static_cast<uint32_t>(std::clamp(width_bits / 4 + 1, 6, 20));
    const uint64_t dp_mask = (dp_bits >= 64) ? ~0ULL : ((1ULL << dp_bits) - 1ULL);
    init_jump_table(range_width, total_kangaroos);

    uint64_t effective_ram = hardware.ram_available;
    if (options.max_ram_mb > 0) {
        effective_ram = options.max_ram_mb * 1024ULL * 1024ULL;
        std::cout << "[*] Limite de RAM forcado pelo usuario: " << options.max_ram_mb << " MB\n";
    }
    if (effective_ram < 64ULL * 1024ULL * 1024ULL) {
        effective_ram = 64ULL * 1024ULL * 1024ULL;
    }

    const uint64_t filter_floor = (options.max_ram_mb > 0) ? 1000000ULL : 100000000ULL;
    const uint64_t filter_cap = std::max(filter_floor, static_cast<uint64_t>((effective_ram / 10) / 2));
    auto trap_filter = std::make_unique<bchaves::core::AdaptiveCuckooFilter>(filter_cap, hardware);

    const uint64_t target_ram_for_tables = (effective_ram * 7) / 10;
    const uint64_t max_entries_per_shard = std::max<uint64_t>(1024ULL, target_ram_for_tables / 64 / sizeof(bchaves::core::TrapEntry));
    uint64_t shard_cap_pow2 = 1;
    while (shard_cap_pow2 * 2 <= max_entries_per_shard) shard_cap_pow2 <<= 1;

    const uint64_t total_max_traps = shard_cap_pow2 * 64;
    const uint64_t emergency_dump_traps = std::max<uint64_t>(1024ULL, (total_max_traps * 3) / 4);
    std::cout << "[+] Limite de RAM: " << (effective_ram / 1024 / 1024) << " MB\n";
    std::cout << "[+] Capacidade do Filtro: " << filter_cap / 1000000 << "M entradas\n";
    std::cout << "[+] Limite de Armadilhas em RAM: " << emergency_dump_traps
              << " (64 shards de " << shard_cap_pow2 << ", DP=" << dp_bits << " bits)\n";

    std::vector<TrapShard> shards(64);
    for (int i = 0; i < 64; ++i) {
        shards[i].table = std::make_unique<bchaves::core::TrapTable>(shard_cap_pow2);
    }

    std::atomic<uint64_t> total_hops{0};
    std::atomic<uint64_t> total_traps_in_ram{0};
    std::atomic<bool> found{false};
    std::atomic<bool> filter_complete{load_traps};
    bchaves::core::BigInt solution;
    std::mutex sol_mtx;
    std::mutex filter_mtx;

    if (options.benchmark) {
        std::cout << "[+] --benchmark ativado: pulando carga e dump de armadilhas.\n";
    } else if (!load_traps) {
        std::cout << "[+] --no-load ativado: pulando carregamento de armadilhas do disco.\n";
    } else {
        const uint64_t preloaded = load_traps_from_disk(
            shards, *trap_filter, filter_complete, range_start, range_end, target_y, trap_dir);
        total_traps_in_ram.store(preloaded);
    }

    const std::filesystem::path checkpoint_path = options.checkpoint_path.value_or(
        bchaves::system::default_checkpoint_path("kangaroo", range_bits));
    std::cout << "[+] Checkpoint: " << checkpoint_path.string() << "\n";
    std::cout << "[+] Perfil: " << bchaves::system::to_string(options.auto_tune) << " | Threads: " << num_threads << '\n';

    // Inicialização distribuída (van Oorschot-Wiener):
    // Tame espalhados uniformemente em [range_start, range_end]; Wild espalhados em [0, W/2].
    const uint32_t wild_per_worker = static_cast<uint32_t>((kFleetSize * options.wild_ratio) / 100);
    const uint32_t tame_per_worker = static_cast<uint32_t>(kFleetSize - wild_per_worker);
    const uint64_t total_wild = std::max<uint64_t>(1ULL, static_cast<uint64_t>(num_threads) * wild_per_worker);
    const uint64_t total_tame = std::max<uint64_t>(1ULL, static_cast<uint64_t>(num_threads) * tame_per_worker);
    const bchaves::core::BigInt half_width = range_width >> 1;

    std::vector<std::unique_ptr<KangarooWorkerState>> worker_states;
    worker_states.reserve(num_threads);
    uint64_t wild_seq = 0;
    uint64_t tame_seq = 0;
    for (std::uint32_t thread_id = 0; thread_id < num_threads; ++thread_id) {
        auto state = std::make_unique<KangarooWorkerState>();
        for (std::size_t i = 0; i < kFleetSize; ++i) {
            const bool is_wild = static_cast<uint32_t>(i) < wild_per_worker;
            state->fleet.is_wild[i] = is_wild;
            bchaves::core::Secp256k1Point start_p;
            bchaves::core::BigInt distance;
            if (is_wild) {
                const uint64_t idx = wild_seq++;
                const bchaves::core::BigInt offset = compute_proportional_offset(half_width, idx, total_wild);
                start_p = offset.is_zero()
                    ? target_y
                    : bchaves::core::secp256k1_add(target_y, bchaves::core::secp256k1_multiply(offset));
                distance = offset;
                if (start_p.infinity) {
                    const bchaves::core::BigInt candidate = bchaves::core::mod_sub(
                        bchaves::core::BigInt(0), offset, bchaves::core::kCurveOrder);
                    if (candidate_matches_target(candidate, target_y)) {
                        solution = candidate;
                        found.store(true, std::memory_order_release);
                    }
                    distance = bchaves::core::mod_add(offset, bchaves::core::BigInt(1), bchaves::core::kCurveOrder);
                    start_p = bchaves::core::secp256k1_add(target_y, bchaves::core::secp256k1_multiply(distance));
                }
            } else {
                const uint64_t idx = tame_seq++;
                const bchaves::core::BigInt offset = compute_proportional_offset(range_width, idx, total_tame);
                distance = range_start + offset;
                if (distance >= bchaves::core::kCurveOrder) {
                    distance = range_start;
                }
                start_p = bchaves::core::secp256k1_multiply(distance);
            }
            state->fleet.px[i] = start_p.x;
            state->fleet.py[i] = start_p.y;
            state->fleet.dist[i] = distance;
        }
        worker_states.push_back(std::move(state));
    }

    uint64_t resumed_hops_base = 0;
    if (options.checkpoint_enabled && std::filesystem::exists(checkpoint_path)) {
        bchaves::system::CheckpointState checkpoint{};
        std::string err;
        if (bchaves::system::load_checkpoint(checkpoint_path, checkpoint, err)) {
            const bool compatible =
                checkpoint.algorithm == "kangaroo" &&
                checkpoint.threads == num_threads &&
                checkpoint.batch_size == static_cast<std::uint32_t>(kFleetSize) &&
                checkpoint.progress_secondary == options.wild_ratio &&
                checkpoint.range_start == bchaves::core::to_bytes32(range_start) &&
                checkpoint.range_end == bchaves::core::to_bytes32(range_end) &&
                checkpoint.current == bchaves::core::to_bytes32(target_y.x) &&
                checkpoint.current_aux[0] == static_cast<std::uint8_t>(target_y.y.is_odd() ? 1u : 0u) &&
                checkpoint.hybrid_chunk_size == dp_bits &&
                restore_worker_states(checkpoint, worker_states);
            if (!compatible) {
                std::cerr << "\n[!] ERRO CRITICO DE CHECKPOINT [!]\n";
                std::cerr << "O checkpoint do kangaroo nao e compativel com os parametros atuais.\n";
                std::cerr << "Verifique alvo, range, threads, --wild/--tame ou remova '"
                          << checkpoint_path.string() << "' para reiniciar.\n\n";
                return 1;
            }
            total_hops.store(checkpoint.progress_primary, std::memory_order_relaxed);
            resumed_hops_base = checkpoint.progress_primary;
            std::cout << "[+] Checkpoint do kangaroo detectado. Retomando frota por thread.\n";
            std::cout << "    Hops acumulados: " << total_hops.load() << "\n";
        } else {
            std::cerr << "[!] Falha ao ler checkpoint: " << err << "\n";
        }
    }

    auto worker = [&](std::uint32_t thread_id) {
        bchaves::system::pin_thread_to_core(thread_id);
        KangarooWorkerState& worker_state = *worker_states[thread_id];
        AffineFleetState local_fleet(kFleetSize);
        {
            std::lock_guard<std::mutex> state_lock(worker_state.mutex);
            local_fleet.px = worker_state.fleet.px;
            local_fleet.py = worker_state.fleet.py;
            local_fleet.dist = worker_state.fleet.dist;
            local_fleet.is_wild = worker_state.fleet.is_wild;
        }

        struct PendingDp {
            TrapKey key;
            bchaves::core::BigInt distance;
            bool is_wild = false;
            bool filter_maybe_present = false;
        };

        std::array<PendingDp, 64> local_dps{};
        std::size_t local_dp_count = 0;

        auto sync_local_fleet = [&]() {
            std::lock_guard<std::mutex> state_lock(worker_state.mutex);
            worker_state.fleet.px = local_fleet.px;
            worker_state.fleet.py = local_fleet.py;
            worker_state.fleet.dist = local_fleet.dist;
        };

        auto flush_local_dps = [&]() {
            if (local_dp_count == 0) return;

            {
                std::lock_guard<std::mutex> filter_lock(filter_mtx);
                for (std::size_t n = 0; n < local_dp_count; ++n) {
                    const uint64_t h = trap_filter_hash(local_dps[n].key);
                    local_dps[n].filter_maybe_present = trap_filter->lookup(h);
                    if (!local_dps[n].filter_maybe_present) {
                        if (!trap_filter->insert(h)) {
                            filter_complete.store(false, std::memory_order_relaxed);
                        }
                    }
                }
            }

            auto try_resolve_collision = [&](const PendingDp& dp, const KangarooTrap& other) -> bool {
                if (other.is_wild == dp.is_wild) return false;
                const bchaves::core::BigInt candidate = dp.is_wild
                    ? bchaves::core::mod_sub(other.distance, dp.distance, bchaves::core::kCurveOrder)
                    : bchaves::core::mod_sub(dp.distance, other.distance, bchaves::core::kCurveOrder);
                if (candidate_matches_target(candidate, target_y)) {
                    std::lock_guard<std::mutex> slock(sol_mtx);
                    if (!found.load(std::memory_order_relaxed)) {
                        solution = candidate;
                        found.store(true, std::memory_order_release);
                    }
                    return true;
                }
                return false;
            };

            for (std::size_t n = 0; n < local_dp_count; ++n) {
                const uint64_t h = trap_filter_hash(local_dps[n].key);
                const int shard_idx = static_cast<int>(h & 63ULL);
                auto& shard = shards[shard_idx];
                bool matched_in_ram = false;
                {
                    std::lock_guard<std::mutex> lock(shard.mtx);
                    KangarooTrap other;
                    if (shard.table->lookup(local_dps[n].key.x, local_dps[n].key.odd, other.distance, other.is_wild)) {
                        matched_in_ram = true;
                        if (try_resolve_collision(local_dps[n], other)) {
                            local_dp_count = 0;
                            return;
                        }
                    } else if (shard.table->insert(local_dps[n].key.x,
                                                   local_dps[n].key.odd,
                                                   local_dps[n].distance,
                                                   local_dps[n].is_wild)) {
                        total_traps_in_ram.fetch_add(1, std::memory_order_relaxed);
                    }
                }

                if (!matched_in_ram && persist_traps &&
                    (local_dps[n].filter_maybe_present || !filter_complete.load(std::memory_order_relaxed))) {
                    KangarooTrap disk_other;
                    if (lookup_trap_on_disk(trap_dir, shard, shard_idx, local_dps[n].key, disk_other,
                                            range_start, range_end, target_y)) {
                        if (try_resolve_collision(local_dps[n], disk_other)) {
                            local_dp_count = 0;
                            return;
                        }
                    }
                }
            }
            local_dp_count = 0;
        };

        std::array<uint32_t, kFleetSize> jump_indices{};
        uint64_t local_iters = 0;

        while (!g_stop_requested && !found.load(std::memory_order_relaxed)) {
            // 1. Preparar dx = J.x - P.x para todo o lote de 512 cangurus
            for (size_t i = 0; i < kFleetSize; ++i) {
                const uint32_t j_idx = static_cast<uint32_t>(local_fleet.px[i].limbs[0] & 63ULL);
                jump_indices[i] = j_idx;
                add_dist_lazy(local_fleet.dist[i], g_jump_table[j_idx].distance);
                local_fleet.dx[i] = bchaves::core::mod_sub_k1(g_jump_table[j_idx].point.x, local_fleet.px[i]);
            }

            // 2. Única inversão em lote (Montgomery) para toda a frota
            bchaves::core::batch_mod_inv_k1(local_fleet.dx.data(), kFleetSize, local_fleet.dx_inv.data());

            // 3. Adição afim pura (~6 mults/salto) + checagem imediata de DP
            for (size_t i = 0; i < kFleetSize; ++i) {
                const auto& jp = g_jump_table[jump_indices[i]].point;
                if (local_fleet.dx[i].is_zero()) {
                    auto next_p = bchaves::core::secp256k1_add({local_fleet.px[i], local_fleet.py[i], false}, jp);
                    if (next_p.infinity) {
                        if (local_fleet.is_wild[i]) {
                            const bchaves::core::BigInt candidate = bchaves::core::mod_sub(
                                bchaves::core::BigInt(0), local_fleet.dist[i], bchaves::core::kCurveOrder);
                            if (candidate_matches_target(candidate, target_y)) {
                                std::lock_guard<std::mutex> slock(sol_mtx);
                                if (!found.load(std::memory_order_relaxed)) {
                                    solution = candidate;
                                    found.store(true, std::memory_order_release);
                                }
                                break;
                            }
                        }
                        const uint32_t alt_j = (jump_indices[i] + 1u) & 63u;
                        add_dist_lazy(local_fleet.dist[i], g_jump_table[alt_j].distance);
                        next_p = g_jump_table[alt_j].point;
                    }
                    local_fleet.px[i] = next_p.x;
                    local_fleet.py[i] = next_p.y;
                } else {
                    const bchaves::core::BigInt dy = bchaves::core::mod_sub_k1(jp.y, local_fleet.py[i]);
                    const bchaves::core::BigInt s = bchaves::core::mod_mul_k1(dy, local_fleet.dx[i]);
                    const bchaves::core::BigInt s2 = bchaves::core::mod_square_k1(s);
                    const bchaves::core::BigInt x3 = bchaves::core::mod_sub_k1(
                        bchaves::core::mod_sub_k1(s2, local_fleet.px[i]), jp.x);
                    const bchaves::core::BigInt y3 = bchaves::core::mod_sub_k1(
                        bchaves::core::mod_mul_k1(s, bchaves::core::mod_sub_k1(local_fleet.px[i], x3)),
                        local_fleet.py[i]);
                    local_fleet.px[i] = x3;
                    local_fleet.py[i] = y3;
                }

                if ((local_fleet.px[i].limbs[0] & dp_mask) == 0) {
                    PendingDp& dp = local_dps[local_dp_count++];
                    dp.key.x = local_fleet.px[i];
                    dp.key.odd = local_fleet.py[i].is_odd();
                    dp.distance = local_fleet.dist[i];
                    dp.is_wild = local_fleet.is_wild[i];
                    dp.filter_maybe_present = false;
                    if (local_dp_count == local_dps.size()) flush_local_dps();
                }
            }

            total_hops.fetch_add(kFleetSize, std::memory_order_relaxed);
            ++local_iters;
            if ((local_iters & 31u) == 0u) {
                flush_local_dps();
            }

            if (local_iters % 100 == 0) {
                sync_local_fleet();
            }
        }

        flush_local_dps();
        sync_local_fleet();
    };

    std::vector<std::thread> threads;
    for (std::uint32_t i = 0; i < num_threads; ++i) threads.emplace_back(worker, i);

    auto save_kangaroo_ckp = [&](bool verbose_err) {
        bchaves::system::CheckpointState ckp{};
        ckp.algorithm = "kangaroo";
        ckp.range_start = bchaves::core::to_bytes32(range_start);
        ckp.range_end = bchaves::core::to_bytes32(range_end);
        ckp.current = bchaves::core::to_bytes32(target_y.x);
        ckp.current_aux.fill(0);
        ckp.current_aux[0] = static_cast<std::uint8_t>(target_y.y.is_odd() ? 1u : 0u);
        ckp.threads = num_threads;
        ckp.batch_size = static_cast<std::uint32_t>(kFleetSize);
        ckp.progress_primary = total_hops.load(std::memory_order_relaxed);
        ckp.progress_secondary = options.wild_ratio;
        ckp.hybrid_chunk_size = dp_bits;
        ckp.worker_currents = snapshot_worker_states(worker_states);
        ckp.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
        std::string err;
        const bool ok = bchaves::system::save_checkpoint(checkpoint_path, ckp, err);
        if (!ok && verbose_err) {
            std::cerr << "\n[!] Falha ao salvar checkpoint do kangaroo: " << err << "\n";
        }
        return ok;
    };

    auto start_time = std::chrono::steady_clock::now();
    auto last_print = start_time;
    auto last_dump = start_time;
    auto last_checkpoint = start_time;
    constexpr auto DUMP_INTERVAL = std::chrono::minutes(5);

    while (!found.load(std::memory_order_acquire) && !g_stop_requested) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (found.load(std::memory_order_acquire) || g_stop_requested) break;

        const uint64_t current_traps = total_traps_in_ram.load(std::memory_order_relaxed);
        auto now = std::chrono::steady_clock::now();

        if (now - last_print >= std::chrono::seconds(5)) {
            auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - start_time).count();
            const uint64_t session_hops = total_hops.load(std::memory_order_relaxed) - resumed_hops_base;
            const double rate = static_cast<double>(session_hops) / std::max<double>(1.0, static_cast<double>(elapsed));

            std::cout << "\r[*] Total Hops: " << total_hops.load(std::memory_order_relaxed)
                      << " | Speed: " << bchaves::system::format_rate(rate)
                      << " | Traps: " << current_traps << " / " << emergency_dump_traps << "        " << std::flush;
            last_print = now;
        }

        if (persist_traps && now - last_dump >= DUMP_INTERVAL) {
            dump_shards_to_disk(trap_dir, shards, range_start, range_end, target_y, false,
                                total_traps_in_ram, found, solution, sol_mtx);
            last_dump = now;
        }

        if (options.checkpoint_enabled &&
            !options.benchmark &&
            now - last_checkpoint >= std::chrono::seconds(options.checkpoint_interval_seconds)) {
            if (persist_traps && total_traps_in_ram.load(std::memory_order_relaxed) > 0) {
                dump_shards_to_disk(trap_dir, shards, range_start, range_end, target_y, false,
                                    total_traps_in_ram, found, solution, sol_mtx);
                last_dump = now;
            }
            save_kangaroo_ckp(true);
            last_checkpoint = now;
        }

        if (current_traps >= emergency_dump_traps) {
            if (persist_traps) {
                std::cout << "\n[!] Limite de RAM atingido. Salvando armadilhas...\n";
                dump_shards_to_disk(trap_dir, shards, range_start, range_end, target_y, true,
                                    total_traps_in_ram, found, solution, sol_mtx);
            } else {
                std::cout << "\n[!] Limite de RAM atingido em benchmark. Limpando armadilhas em memoria...\n";
                for (int i = 0; i < 64; ++i) {
                    std::lock_guard<std::mutex> lock(shards[i].mtx);
                    if (shards[i].table) shards[i].table->clear();
                }
                total_traps_in_ram.store(0, std::memory_order_relaxed);
            }
            last_dump = now;
        }
    }

    for (auto& t : threads) if (t.joinable()) t.join();
    std::cout << "\n";

    if (persist_traps && !found.load() && total_traps_in_ram.load() > 0) {
        std::cout << "[+] Salvando armadilhas antes de encerrar...\n";
        dump_shards_to_disk(trap_dir, shards, range_start, range_end, target_y, false,
                            total_traps_in_ram, found, solution, sol_mtx);
    }

    if (g_stop_requested && !found.load() && options.checkpoint_enabled && !options.benchmark) {
        if (save_kangaroo_ckp(true)) {
            std::cout << "[+] Checkpoint do kangaroo salvo com sucesso.\n";
        }
    }

    if (found.load()) {
        bchaves::core::DerivedKeyInfo info;
        if (bchaves::core::derive_key_info(solution, info)) {
            bchaves::engine::report_found(
                info,
                "Kangaroo Search (range:" + options.range + ")",
                !options.benchmark);
        }
    }

    return 0;
}

inline void add_dist_lazy(bchaves::core::BigInt& dst, const bchaves::core::BigInt& delta) noexcept {
    unsigned __int128 sum = static_cast<unsigned __int128>(dst.limbs[0]) + delta.limbs[0];
    dst.limbs[0] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[1] + delta.limbs[1];
    dst.limbs[1] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[2] + delta.limbs[2];
    dst.limbs[2] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + dst.limbs[3] + delta.limbs[3];
    dst.limbs[3] = static_cast<std::uint64_t>(sum);
    const std::uint64_t carry = static_cast<std::uint64_t>(sum >> 64u);

    if (carry != 0) {
        // 2^256 - kCurveOrder = 0x14551231950B75FC4402DA1732FC9BEBF
        static constexpr std::uint64_t kNegN[3] = {
            0x402DA1732FC9BEBFULL, 0x4551231950B75FC4ULL, 1ULL};
        unsigned __int128 adj = static_cast<unsigned __int128>(dst.limbs[0]) + kNegN[0];
        dst.limbs[0] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + dst.limbs[1] + kNegN[1];
        dst.limbs[1] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + dst.limbs[2] + kNegN[2];
        dst.limbs[2] = static_cast<std::uint64_t>(adj);
        dst.limbs[3] += static_cast<std::uint64_t>(adj >> 64u);
    } else if (dst.limbs[3] == 0xFFFFFFFFFFFFFFFFULL && dst >= bchaves::core::kCurveOrder) {
        dst -= bchaves::core::kCurveOrder;
    }
}

}  // namespace bchaves::engine
