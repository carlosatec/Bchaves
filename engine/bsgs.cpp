/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Algoritmo Baby-Step Giant-Step (BSGS) com AdaptiveCuckooFilter,
 *            simetria de negação (±P), geração paralela de Baby Steps e salto inicial em range_start.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "engine/app.hpp"
#include "core/secp256k1.hpp"
#include "core/adaptive_filter.hpp"
#include "core/hash.hpp"
#include "system/checkpoint.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <ctime>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace bchaves::engine {

using bchaves::core::bytes32_to_bigint;
using bchaves::core::to_bytes32;

namespace {

volatile std::sig_atomic_t g_interrupt_requested = 0;

void handle_signal(int) noexcept {
    g_interrupt_requested = 1;
}

bool div_bigint_by_u64_checked(const bchaves::core::BigInt& num,
                               std::uint64_t denom,
                               std::uint64_t& out) {
    if (denom == 0) return false;
    __uint128_t rem = 0;
    std::uint64_t quotient[4] = {};
    for (int i = 3; i >= 0; --i) {
        const __uint128_t cur = (rem << 64) | num.limbs[i];
        quotient[i] = static_cast<std::uint64_t>(cur / denom);
        rem = cur % denom;
    }
    if (quotient[1] != 0 || quotient[2] != 0 || quotient[3] != 0) {
        return false;
    }
    out = quotient[0];
    return true;
}

struct Entry {
    bchaves::core::BigInt x;  // full 256-bit x-coordinate (±P symmetry drops odd bit)
    uint64_t index;
    bool operator<(const Entry& other) const {
        if (x != other.x) return x < other.x;
        return index < other.index;
    }
};

struct BSGSShard {
    std::mutex mtx;
    std::vector<Entry> table;
};

bool matches_target(const bchaves::core::BigInt& candidate, const bchaves::core::Secp256k1Point& target) {
    const bchaves::core::Secp256k1Point pub = bchaves::core::secp256k1_multiply(candidate);
    return !pub.infinity && pub.x == target.x && pub.y == target.y;
}

}  // namespace

int run_bsgs(const bchaves::system::BsgsOptions& options) {
    g_interrupt_requested = 0;
    auto hardware = bchaves::system::detect_hardware();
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

    std::cout << "[+] Iniciando BSGS (Adaptive Cuckoo + Simetria ±P)\n";

    std::string backend_error;
    if (!configure_secp256k1_backend(options.secp256k1_backend, backend_error)) {
        std::cerr << "[E] Falha ao configurar secp256k1: " << backend_error << '\n';
        return 1;
    }

    std::signal(SIGINT, handle_signal);

    const uint32_t bits = options.bits;
    if (bits == 0 || bits > 126) {
        std::cerr << "[E] BSGS suporta bit range entre 1 e 126.\n";
        return 1;
    }

    uint64_t num_baby_steps = 0;
    if (options.table_k > 0) {
        if (options.table_k > (std::numeric_limits<std::uint64_t>::max() / 1024ULL)) {
            std::cerr << "[E] Valor de -k excede o limite suportado.\n";
            return 1;
        }
        num_baby_steps = 1024ULL * options.table_k;
    } else {
        const uint32_t b_bits = bits / 2;
        num_baby_steps = 1ULL << b_bits;
    }
    if (num_baby_steps == 0 || num_baby_steps > (std::numeric_limits<std::uint64_t>::max() / 2ULL)) {
        std::cerr << "[E] Numero de baby steps invalido.\n";
        return 1;
    }
    std::cout << "[+] Baby Steps: " << num_baby_steps;
    if (options.table_k > 0) {
        std::cout << " (-k " << options.table_k << ")";
    }
    std::cout << "\n";

    const bchaves::core::BigInt range_start = (bits == 1)
        ? bchaves::core::BigInt(1)
        : (bchaves::core::BigInt(1) << (bits - 1));
    const bchaves::core::BigInt range_end = (bchaves::core::BigInt(1) << bits) - bchaves::core::BigInt(1);

    // Simetria ±P: cada Giant Step avança 2*M, cobrindo [j*2M - M, j*2M + M]
    const uint64_t giant_step_u64 = num_baby_steps * 2ULL;
    const bchaves::core::BigInt step_size(giant_step_u64);
    const bchaves::core::BigInt baby_m(num_baby_steps);

    std::uint64_t j_start = 0;
    if (range_start > baby_m) {
        const bchaves::core::BigInt shifted = range_start - baby_m - bchaves::core::BigInt(1);
        std::uint64_t q = 0;
        if (!div_bigint_by_u64_checked(shifted, giant_step_u64, q) || q == std::numeric_limits<std::uint64_t>::max()) {
            std::cerr << "[E] O range atual exige mais de 2^64 giant steps. Aumente -k ou reduza -b.\n";
            return 1;
        }
        j_start = q + 1ULL;
    }

    std::uint64_t j_end = 0;
    if (!div_bigint_by_u64_checked(range_end + baby_m, giant_step_u64, j_end) ||
        j_end == std::numeric_limits<std::uint64_t>::max()) {
        std::cerr << "[E] O range atual exige mais de 2^64 giant steps. Aumente -k ou reduza -b.\n";
        return 1;
    }

    auto target_load = bchaves::system::load_targets(options.target_path, true);
    if (target_load.entries.empty()) {
        std::cerr << "[E] Nenhuma Public Key encontrada para o BSGS.\n";
        return 1;
    }
    bchaves::core::Secp256k1Point target_y = bchaves::core::deserialize_pubkey(
        target_load.entries[0].payload.data(), target_load.entries[0].payload.size());
    if (target_y.infinity) {
        std::cerr << "[E] Target chave invalida (infinity point)\n";
        return 1;
    }

    auto tune = bchaves::system::tune_for(hardware, options.auto_tune, options.threads, options.table_k);
    const std::uint32_t num_threads = std::max<std::uint32_t>(1, tune.threads);

    // FASE 1: Geração paralela de Baby Steps + AdaptiveCuckooFilter
    bchaves::core::AdaptiveCuckooFilter filter(num_baby_steps, hardware);
    std::vector<BSGSShard> shards(16);
    for (int s = 0; s < 16; ++s) {
        shards[s].table.reserve((num_baby_steps / 16) + 1024);
    }

    std::cout << "[*] Gerando Tabela de Baby Steps (" << num_threads << " threads)...\n";
    const bchaves::core::Secp256k1Point g = bchaves::core::secp256k1_multiply(bchaves::core::BigInt(1));
    std::mutex filter_mtx;
    std::atomic<bool> filter_ok{true};

    {
        std::vector<std::thread> gen_threads;
        const uint64_t per_thread = (num_baby_steps + num_threads - 1ULL) / num_threads;
        for (uint32_t tid = 0; tid < num_threads; ++tid) {
            const uint64_t t_start = 1ULL + tid * per_thread;
            const uint64_t t_end = std::min<uint64_t>(num_baby_steps, t_start + per_thread - 1ULL);
            if (t_start > t_end) continue;

            gen_threads.emplace_back([&, tid, t_start, t_end]() {
                bchaves::system::pin_thread_to_core(tid);
                bchaves::core::Secp256k1Point start_p = bchaves::core::secp256k1_multiply(bchaves::core::BigInt(t_start));
                bchaves::core::PointJacobian cur_jac = bchaves::core::to_jacobian(start_p.x, start_p.y);

                static constexpr size_t kBabyBatch = 1024;
                std::vector<bchaves::core::PointJacobian> batch_p(kBabyBatch);
                std::vector<bchaves::core::Secp256k1Point> batch_affine(kBabyBatch);
                std::vector<std::vector<Entry>> local_shards(16);
                std::vector<uint64_t> local_hashes;
                local_hashes.reserve(kBabyBatch * 4);

                for (uint64_t i = t_start; i <= t_end && !g_interrupt_requested; i += kBabyBatch) {
                    const size_t cnt = std::min<uint64_t>(kBabyBatch, t_end - i + 1ULL);
                    for (size_t k = 0; k < cnt; ++k) {
                        batch_p[k] = cur_jac;
                        cur_jac = bchaves::core::add_points_mixed(cur_jac, g);
                    }
                    bchaves::core::batch_normalize(batch_p.data(), batch_affine.data(), cnt);

                    for (size_t k = 0; k < cnt; ++k) {
                        const uint64_t h = batch_affine[k].x.limbs[0];
                        local_hashes.push_back(h);
                        local_shards[h & 15ULL].push_back({batch_affine[k].x, i + k});
                    }

                    if (local_hashes.size() >= kBabyBatch * 4 || i + cnt > t_end) {
                        std::lock_guard<std::mutex> flock(filter_mtx);
                        for (uint64_t h : local_hashes) {
                            if (!filter.insert(h)) {
                                filter_ok.store(false, std::memory_order_relaxed);
                            }
                        }
                        local_hashes.clear();
                    }
                }

                for (int s = 0; s < 16; ++s) {
                    if (local_shards[s].empty()) continue;
                    std::lock_guard<std::mutex> slock(shards[s].mtx);
                    shards[s].table.insert(shards[s].table.end(),
                                           local_shards[s].begin(),
                                           local_shards[s].end());
                }
            });
        }
        for (auto& t : gen_threads) t.join();
    }

    if (g_interrupt_requested) {
        std::cout << "\n[!] Interrompido durante geracao de Baby Steps.\n";
        return 0;
    }
    if (!filter_ok.load()) {
        std::cerr << "[E] Falha ao inserir todos os baby steps no AdaptiveCuckooFilter.\n";
        return 1;
    }

    std::cout << "[*] Ordenando tabela (16 shards)..." << std::flush;
    {
        const uint32_t sort_workers = std::min<uint32_t>(16u, num_threads);
        std::atomic<uint32_t> next_shard{0};
        std::vector<std::thread> sort_threads;
        sort_threads.reserve(sort_workers);
        for (uint32_t w = 0; w < sort_workers; ++w) {
            sort_threads.emplace_back([&shards, &next_shard]() {
                while (true) {
                    const uint32_t s = next_shard.fetch_add(1u, std::memory_order_relaxed);
                    if (s >= 16u) break;
                    std::sort(shards[s].table.begin(), shards[s].table.end());
                }
            });
        }
        for (auto& t : sort_threads) t.join();
    }
    std::cout << "\n[+] Tabela concluida.\n";

    // FASE 2: Giant Steps
    const std::string checkpoint_name = "bsgs_" + std::to_string(options.bits) + "bit.ckp";
    const std::filesystem::path checkpoint_path = options.checkpoint_path.value_or(std::filesystem::path(checkpoint_name));

    uint64_t resume_j = j_start;
    if (options.checkpoint_enabled && std::filesystem::exists(checkpoint_path)) {
        bchaves::system::CheckpointState loaded{};
        std::string err;
        if (bchaves::system::load_checkpoint(checkpoint_path, loaded, err)) {
            if (loaded.algorithm == "bsgs"
                && loaded.progress_secondary == options.bits
                && loaded.threads == num_threads
                && loaded.current == to_bytes32(step_size)
                && loaded.range_start == to_bytes32(target_y.x)
                && loaded.range_end == to_bytes32(target_y.y)
                && loaded.progress_primary >= j_start
                && loaded.progress_primary <= j_end + 1ULL) {
                resume_j = loaded.progress_primary;
                std::cout << "[+] Checkpoint detectado. Retomando de Giant Step: " << resume_j << "\n";
            } else {
                std::cerr << "[!] Checkpoint incompativel. Reiniciando do inicio do range.\n";
            }
        }
    }

    std::atomic<bool> found{false};
    bchaves::core::BigInt solution;
    std::mutex sol_mtx;
    std::atomic<uint64_t> giant_count{0};
    std::atomic<std::uint32_t> active_workers{0};
    std::vector<std::atomic<uint64_t>> thread_next_j(num_threads);
    for (uint32_t tid = 0; tid < num_threads; ++tid) {
        const uint64_t init_j = (resume_j <= j_end && (j_end - resume_j) >= tid)
            ? (resume_j + tid)
            : (j_end + 1ULL);
        thread_next_j[tid].store(init_j, std::memory_order_relaxed);
    }

    std::cout << "[+] Perfil: " << bchaves::system::to_string(options.auto_tune) << " | Threads: " << num_threads << '\n';

    auto worker = [&](uint32_t tid) {
        struct WorkerExitGuard {
            std::atomic<std::uint32_t>& counter;
            ~WorkerExitGuard() { counter.fetch_sub(1, std::memory_order_relaxed); }
        } guard{active_workers};
        bchaves::system::pin_thread_to_core(tid);

        if (resume_j > j_end || (j_end - resume_j) < tid) {
            thread_next_j[tid].store(j_end + 1ULL, std::memory_order_release);
            return;
        }
        uint64_t j = resume_j + tid;
        thread_next_j[tid].store(j, std::memory_order_relaxed);

        bchaves::core::Secp256k1Point current_giant_affine = target_y;
        if (j > 0) {
            bchaves::core::Secp256k1Point skip_p = bchaves::core::secp256k1_multiply(bchaves::core::BigInt(j) * step_size);
            if (!skip_p.infinity) {
                skip_p.y = bchaves::core::mod_sub(bchaves::core::BigInt(0), skip_p.y, bchaves::core::kFieldPrime);
                current_giant_affine = bchaves::core::secp256k1_add(current_giant_affine, skip_p);
            }
        }

        bchaves::core::PointJacobian current_giant_jac = current_giant_affine.infinity
            ? bchaves::core::PointJacobian{0, 0, 0}
            : bchaves::core::to_jacobian(current_giant_affine.x, current_giant_affine.y);

        bchaves::core::BigInt big_jump_val = step_size;
        bchaves::core::mul_small_in_place(big_jump_val, num_threads);
        bchaves::core::Secp256k1Point big_jump = bchaves::core::secp256k1_multiply(big_jump_val);
        big_jump.y = bchaves::core::mod_sub(bchaves::core::BigInt(0), big_jump.y, bchaves::core::kFieldPrime);

        static constexpr size_t kGiantBatch = 2048;
        std::vector<bchaves::core::PointJacobian> batch_gj(kGiantBatch);
        std::vector<bchaves::core::Secp256k1Point> batch_ga(kGiantBatch);
        std::vector<uint64_t> batch_j(kGiantBatch);

        auto try_candidate = [&](const bchaves::core::BigInt& candidate) -> bool {
            if (candidate >= range_start && candidate <= range_end && matches_target(candidate, target_y)) {
                std::lock_guard<std::mutex> lock(sol_mtx);
                if (!found.load(std::memory_order_relaxed)) {
                    solution = candidate;
                    found.store(true, std::memory_order_release);
                }
                return true;
            }
            return false;
        };

        while (!found.load(std::memory_order_relaxed) && !g_interrupt_requested) {
            std::size_t batch_count = 0;
            for (; batch_count < kGiantBatch && j <= j_end; ++batch_count) {
                batch_gj[batch_count] = current_giant_jac;
                batch_j[batch_count] = j;
                current_giant_jac = bchaves::core::add_points_mixed(current_giant_jac, big_jump);
                if (j_end < num_threads || j > j_end - num_threads) {
                    j = j_end + 1ULL;
                } else {
                    j += num_threads;
                }
            }
            if (batch_count == 0) {
                thread_next_j[tid].store(j_end + 1ULL, std::memory_order_release);
                return;
            }

            bchaves::core::batch_normalize(batch_gj.data(), batch_ga.data(), batch_count);

            for (size_t k = 0; k < batch_count; ++k) {
                const bchaves::core::BigInt j_base = bchaves::core::BigInt(batch_j[k]) * step_size;
                if (batch_ga[k].infinity) {
                    if (try_candidate(j_base)) return;
                    continue;
                }

                const uint64_t h = batch_ga[k].x.limbs[0];
                if (filter.lookup(h)) {
                    const auto& st = shards[h & 15ULL].table;
                    const Entry probe{batch_ga[k].x, 0};
                    auto it = std::lower_bound(st.begin(), st.end(), probe);
                    while (it != st.end() && it->x == batch_ga[k].x) {
                        const bchaves::core::BigInt i_val(it->index);
                        if (try_candidate(j_base + i_val)) return;
                        if (j_base >= i_val && try_candidate(j_base - i_val)) return;
                        ++it;
                    }
                }
            }
            thread_next_j[tid].store(j, std::memory_order_release);
            giant_count.fetch_add(batch_count, std::memory_order_relaxed);
        }
    };

    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < num_threads; ++i) {
        active_workers.fetch_add(1, std::memory_order_relaxed);
        threads.emplace_back(worker, i);
    }

    auto compute_safe_min_j = [&]() -> uint64_t {
        uint64_t min_j = j_end + 1ULL;
        for (uint32_t i = 0; i < num_threads; ++i) {
            min_j = std::min(min_j, thread_next_j[i].load(std::memory_order_acquire));
        }
        return min_j;
    };

    auto save_bsgs_ckp = [&](bool verbose_err) {
        bchaves::system::CheckpointState ckp{};
        ckp.algorithm = "bsgs";
        ckp.threads = num_threads;
        ckp.progress_secondary = options.bits;
        ckp.current = to_bytes32(step_size);
        ckp.range_start = to_bytes32(target_y.x);
        ckp.range_end = to_bytes32(target_y.y);
        ckp.progress_primary = compute_safe_min_j();
        ckp.timestamp = static_cast<uint64_t>(std::time(nullptr));
        std::string err;
        const bool ok = bchaves::system::save_checkpoint(checkpoint_path, ckp, err);
        if (!ok && verbose_err) {
            std::cerr << "[E] Falha ao salvar checkpoint: " << err << "\n";
        }
        return ok;
    };

    auto last_print = std::chrono::steady_clock::now();
    auto last_checkpoint = last_print;
    while (!found.load(std::memory_order_acquire) &&
           active_workers.load(std::memory_order_relaxed) > 0 &&
           !g_interrupt_requested) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (found.load(std::memory_order_acquire) ||
            active_workers.load(std::memory_order_relaxed) == 0 ||
            g_interrupt_requested) {
            break;
        }
        auto now = std::chrono::steady_clock::now();
        if (now - last_print >= std::chrono::seconds(5)) {
            std::cout << "\r[*] Giant Steps: " << giant_count.load(std::memory_order_relaxed) << std::flush;
            last_print = now;
        }

        if (options.checkpoint_enabled && !options.benchmark &&
            now - last_checkpoint >= std::chrono::seconds(options.checkpoint_interval_seconds)) {
            save_bsgs_ckp(false);
            last_checkpoint = now;
        }
    }

    for (auto& t : threads) t.join();

    if (found.load()) {
        bchaves::core::DerivedKeyInfo info;
        if (bchaves::core::derive_key_info(solution, info)) {
            bchaves::engine::report_found(
                info,
                "BSGS Search (bits:" + std::to_string(options.bits) + ")",
                !options.benchmark);
        }
    } else if (g_interrupt_requested) {
        std::cout << "\n[!] Interrompido pelo usuario. Salvando estado final...\n";
        if (options.checkpoint_enabled && !options.benchmark) {
            if (save_bsgs_ckp(true)) {
                std::cout << "[+] Checkpoint de emergencia salvo com sucesso.\n";
            }
        }
    } else {
        std::cout << "\n[!] Exhausted: alvo nao encontrado no range solicitado.\n";
    }

    return 0;
}

}  // namespace bchaves::engine
