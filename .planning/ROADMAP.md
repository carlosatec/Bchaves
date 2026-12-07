# Project Roadmap

## 🎯 Milestone 1: Core Engine Stabilization

### Phase 1: Fix Cryptographic Kernel (DONE)
- [x] Fix `reduce_p256_64` carry ripple bug.
- [x] Fix `mod_square_k1` alignment and carry bug.
- [x] Replace broken `mod_inv` binary GCD with robust Fermat path.
- [x] Correct Tonelli-Shanks constant for Secp256k1.
- [x] Fix `parse_big_int` hex detection heuristic.

### Phase 2: Validation & Quality Assurance (DONE)
- [x] Run `crypto_test` and verify all EC operations (100% pass).
- [x] Benchmark Kangaroo mode with Puzzle #135 target (Success).
- [x] Audit `mod_mul_k1` for overflow edge cases (Verified).

### Phase 3: Persistence & Checkpoint Audit (DONE)
- [x] Stress test checkpoint save/load in Kangaroo mode.
- [x] Verify Cuckoo Filter integrity after large-scale trap dumps.
- [x] Implement trap file versioning check (v3).
- [x] Fix Hybrid mode checkpoint restoration (restoring progress counter).
- [x] Implement signal handling and emergency save in BSGS engine.

### Phase 4: Final Polish & Benchmarking (DONE)
- [x] Comprehensive throughput benchmarking for all engines.
- [x] Documentation update for all CLI flags.
- [x] Final multi-arch validation.

### Phase 5: Kangaroo SSE2 Optimization (DONE)
- [x] Implement SSE2 SIMD hashing (SHA256/RIPEMD160).
- [x] Replace `std::unordered_map` with high-performance `FlatMap`.
- [x] Increase trap sharding to 64 to reduce mutex contention.
- [x] Tune prefetching and cache alignment for DDR3 systems.
- [x] Implement assembly-optimized arithmetic kernels.

### Phase 6: Hardware Detection & Auto Mode (DONE)
- [x] Enhance CPU feature detection (AVX-512 sub-features, CPU brand string)
- [x] Add L1/L2 cache detection (currently hardcoded)
- [x] Add NUMA topology detection
- [x] Improve physical core detection (AMD SMT-aware)
- [x] Add memory bandwidth estimation
- [x] Hardware-adaptive auto-derive profiles
- [x] Add `--list-hardware` CLI flag

**Plans:** 1 plan
- [x] 06-01-PLAN.md — Enhanced hardware detection and auto-derive with improved auto-tuning

### Phase 7: Fix Critical Crypto Implementation Issues (COMPLETED)
- [x] Fix ARM64 64-bit modular multiplication (uses 32-bit split)
- [x] Fix SSE4/AVX2/AVX512 modular multiplication (implemented with 512-bit accumulators)
- [x] Implement Jacobian point addition for all backends (SSE4, AVX2, AVX512, ARM64)
- [x] Fix invalid intrinsic macro usage in system/hardware.cpp (FIXED)

**Plans:** 1 plan
- [x] 07-01-PLAN.md — Fix secp256k1 SIMD implementation bugs (COMPLETED & VALIDATED)

---

### Phase 8: Fleet Batching Integration (COMPLETED)
- [x] Implement SIMD point addition dispatcher in `kangaroo.cpp` (COMPLETED)
- [x] Refactor `KangarooWorkerState` to support vectorized point sets (COMPLETED)
- [x] Implement batch normalization for parallel distinguished point detection (COMPLETED)
- [x] Optimize memory prefetching for vectorized jump tables (COMPLETED)
- [x] Final performance benchmarking vs target (~2.14 M/s on i3-7020U) (COMPLETED)

**Plans:** 1 plan
- [x] phases/08-fleet-integration/08-01-PLAN.md — Integrate SIMD kernels into Kangaroo search engine (COMPLETED)

**Review:** [08-REVIEW.md](phases/08-fleet-integration/08-REVIEW.md)

---

### Phase 9: Adaptive Multi-Address Cuckoo Filters (DONE)
- [x] Implement `AdaptiveCuckooFilter` with ISA-specific dispatch (AVX512/AVX2/SSE4/NEON)
- [x] Integrate "Zero-Cost" hashing for HASH160 fingerprints
- [x] Implement cache-line alignment and optimized SIMD kernels
- [x] Integrate filter into `Address` search loop with batch lookup
- [x] Validate performance via unit tests and WSL build

---

### Phase 10: ARM64 Crypto & Hash Acceleration (DONE)
- [x] Implement SHA256 with ARMv8 Crypto Extensions (sha256h/sha256h2).
- [x] Implement RIPEMD160 NEON vectorized kernels.
- [x] Optimize Secp256k1 NEON arithmetic for AArch64.
- [x] Integrate hardware-adaptive dispatch for ARM features in `AdaptiveCuckooFilter`.
- [x] **Global Project Audit**: Code deduplication, assembly safety check, and architectural review completed.

---

## 🏁 Milestone 3: Professional Grade Hardening (In Progress)

### Fase 11: Resiliência e Otimização Avançada (DONE)
- [x] **Checkpoint Integrity**: Implementar soma de verificação (CRC32) para validar a integridade dos arquivos `.ckp`.
- [x] **NUMA-Aware Allocation**: Otimizar alocação de memória para processadores multi-socket (afinidade de nó).
- [x] **Manual Prefetching**: Integrar `_mm_prefetch` nos loops críticos do Cuckoo Filter.
- [x] **Structure Refactoring**: Renomear `core/address.cpp` para `core/bitcoin_format.cpp` e centralizar telemetria.
- [x] **Unit Testing Expansion**: Adicionar testes de estresse para condições de corrida na troca de contexto de sinal.

### Fase 12: Memory-Wall Breakthrough & Zero-Copy I/O (DONE)
- [x] **HugePages Allocator**: Implementar alocador nativo de páginas enormes (2MB via `madvise(MADV_HUGEPAGE)` no Linux, `MEM_LARGE_PAGES` via `VirtualAlloc` no Windows) para CuckooFilter e TrapTables, eliminando penalidades de TLB miss.
- [x] **Distinguished Point SIMD Masking**: Substituir o loop escalar `is_distinguished` por máscara vetorial pura (`_mm256_cmpeq_epi64` / `_mm512_cmpeq_epi64_mask`), testando a frota inteira de 1024 cangurus num único passo sem branch escalar.
- [x] **Software Pipelining (Prefetch Distance 4-8)**: Evoluir o prefetching de distância 1 para pipeline de 3 estágios (prefetch em `i+8`, preparo em `i+4`, comparação em `i`) nos kernels do AdaptiveCuckooFilter, cobrindo a latência total de acesso à DRAM (~100ns).
- [x] **Zero-Copy Trap I/O (mmap)**: Substituir `fstream` por memory-mapped files (`mmap` / `CreateFileMapping`) para leitura e escrita de armadilhas no Kangaroo, delegando paginação e I/O ao kernel do SO.
- [x] **Flat Hash Map para Dump**: Substituir `std::unordered_map` em `dump_shards_to_disk` por hash map aberto inline (open-addressing flat map), eliminando alocações de heap por nó e melhorando cache locality (ganho estimado 2-4x no merge).
- [x] **False Sharing Guard**: Alinhar `g_stop_requested` e demais `std::atomic` globais com `alignas(64)` para isolar cada flag em sua própria cache line e eliminar ping-pong no barramento de coerência.

**Review:** [12-REVIEW.md](phases/12-memory-wall-breakthrough/12-REVIEW.md)

---

### Fase 13: Otimização Estrutural e Correção de Checkpoint Híbrido (DONE)
- [x] **Address Hybrid Integrity**: Implementar array de rastreamento de chunks (low-water mark) para garantir 100% de precisão na retomada do checkpoint.
- [x] **Kangaroo State Sync**: Adicionar sincronização obrigatória da frota (`local_fleet`) no encerramento das threads para evitar perda e assincronia de telemetria após um SIGINT.
- [x] **Address Engine SIMD Pipeline**: Consolidar inversões de endianness em header no Core (`simd_hashing.hpp`) via shuffle vetorial com *fallback* cross-platform (AVX2/SSSE3/NEON/Escalar) e forçar o pipeline hash 8-way.
- [x] **Kangaroo Queue DPs & Thread-Safety**: Corrigir vulnerabilidade de *Data Race* no `AdaptiveCuckooFilter` e evitar *Deadlocks* separando os locks (`filter_mtx` e `shard.mtx`) processados a partir de Buffers Locais por thread.
- [x] **Validation via WSL**: Validado via suite de testes rodando no WSL.

**Plans:** 1 plan
- [x] [13-01-PLAN.md](phases/13-hybrid-kangaroo-optimization/13-01-PLAN.md) — Hybrid & Kangaroo Optimization Plan.

**Review:** [13-REVIEW.md](phases/13-hybrid-kangaroo-optimization/13-REVIEW.md)

---

### Fase 14: Precisão Criptográfica e Hardening GLV (DONE)
- [x] **GLV Lambda Correction**: Corrigir constante `kGLV_Lambda` (eigenvalue do endomorfismo) na implementação de secp256k1.
- [x] **GLV Rounding Arithmetic**: Implementar divisão longa de 512 bits e multiplicação de $256 \times 128$ bits para o Babai Rounding exato, com as constantes de base corrigidas.
- [x] **Deduplicação de Símbolos**: Unificar `to_lower` removendo a cópia redundante em `core/secp256k1`.
- [x] **Suíte de Testes Criptográficos**: Criar `tests/crypto_test.cpp` para validar as operações da curva e o endomorfismo GLV sob estresse.

**Planos:** 1 plano
- [x] [14-01-PLAN.md](phases/14-crypto-precision-glv-hardening/14-01-PLAN.md) — Precisão Criptográfica e Hardening GLV.

---

### Fase 15: Integridade SIMD, Correções Críticas dos Motores & Verificação Formal Offline (DONE)
- [x] **Onda 1 (`15-01`) — Frota & Kernels SIMD (`core/secp256k1_fleet.hpp`, `secp256k1-{sse4,avx2,avx512,arm64}.hpp`)**: Corrigir `j.z = 1`, dispatch ARM64, carry/borrow em `add_*`/`sub_*`, redução modular 512→256 bits, intrínseco AVX-512 (`_mm512_cmplt_epu64_mask`) e assinatura ARM64.
- [x] **Onda 2 (`15-02`) — Motores, Filtro & Checkpoint (`kangaroo.cpp`, `address.cpp`, `adaptive_filter.cpp`, `checkpoint.cpp`)**: Corrigir soma dupla de `range_end`, dispatch AVX-512 (`lanes == 8`), `lookup_trap_on_disk`, jump table adaptativa, uncompressed ímpar e passo sequencial no `address`, substituir VLAs, corrigir buckets pequenos do Cuckoo Filter, limite de `batch_size` e escrita atômica `.tmp`.
- [x] **Onda 3 (`15-03`) — Suíte Diferencial SIMD, Testes E2E & ASan/UBSan (`tests/`, `Makefile`)**: Validar todos os kernels SIMD bit a bit contra o escalar, adicionar testes E2E com puzzles conhecidos e alvo `asan` no `Makefile`.
- [x] **Onda 4 (`15-04`) — Verificação Formal Offline em Lean 4 (`formal/`, zero overhead em runtime)**: Provar matematicamente em Lean 4 a redução `2^256 ≡ 2^32 + 977 (mod p)`, constantes/rede GLV e modelo de carry/borrow 64-bit, via alvo opcional `make verify-formal`.

**Planos (4 ondas):**
- [x] [15-01-PLAN.md](phases/15-simd-engine-integrity-hardening/15-01-PLAN.md) — Onda 1: SIMD Secp256k1 & Fleet Kernel Repair (`wave: 1`)
- [x] [15-02-PLAN.md](phases/15-simd-engine-integrity-hardening/15-02-PLAN.md) — Onda 2: Engine, Cuckoo Filter & Checkpoint Hardening (`wave: 2`)
- [x] [15-03-PLAN.md](phases/15-simd-engine-integrity-hardening/15-03-PLAN.md) — Onda 3: Differential SIMD Verification, E2E Tests & Sanitizers (`wave: 3`)
- [x] [15-04-PLAN.md](phases/15-simd-engine-integrity-hardening/15-04-PLAN.md) — Onda 4: Offline Formal Verification in Lean 4 (`wave: 4`)

**Review:** [15-REVIEW.md](phases/15-simd-engine-integrity-hardening/15-REVIEW.md)

---

### Fase 16: Correções Críticas, Salto de Velocidade dos Motores & Limpeza (DONE — 4 Ondas)
- [x] **Onda 1 (`16-01`) — Correções Críticas de Corretude & Segurança**: Hash SplitMix64 nos DPs/sharding/`TrapTable`, `mod_sub` no Kangaroo, `__uint128_t` no LCG do `address`, clamp `bits == 256`, mutex + `min(next_j)` no `bsgs`, `k1_neg` no GLV, `ripemd160_batch4`/`neon`, `decode_bech32_hash` (BIP-173), `--help` no `address` e `lookup_batch > 1024`.
- [x] **Onda 2 (`16-02`) — Salto de Velocidade nos Motores**: Kangaroo com inicialização distribuída, jump table escalada por $m\sqrt{W}/4$ com `gcd = 1`, **Adição Afim Pura em Lote** (6M/salto), simetria $\{P,-P\}$ e `TrapEntry` de 64B; BSGS com `j_start`, simetria $\pm P$ e baby steps paralelos; Address pulando `Y` em modo `compress`, serializando `X` 1x e `kBatch = 4096`.
- [x] **Onda 3 (`16-03`) — Core, Hashing, Hardware & Limpeza**: `mod_inv` com addition chain (270M), `double_point` com `mod_add`, unroll 5×16 no `ripemd160_batch8`, `W[16]` rolling no `Sha256::hash8`, limpeza dos 6 arquivos SIMD mortos, fixes no `hardware.cpp` (`OSXSAVE`/`_xgetbv`, multi-socket, L2, HugePages) + ARM64 + `Makefile` incremental (`-flto=auto`, `-pthread`, PGO).
- [x] **Onda 4 (`16-04`) — Testes de Regressão, ASan/UBSan & Benchmark**: Cobertura para `targets.cpp` (Bech32), `TrapTable` com DPs, `lookup_batch > 1024`, GLV `n-1`, `ripemd160_batch4`, E2E e benchmark final em WSL.

**Planos (4 ondas):**
- [x] [16-01-PLAN.md](phases/16-high-velocity-engine-and-core-optimization/16-01-PLAN.md) — Onda 1: Critical Correctness, Concurrency & Security Fixes (`wave: 1`)
- [x] [16-02-PLAN.md](phases/16-high-velocity-engine-and-core-optimization/16-02-PLAN.md) — Onda 2: High-Velocity Search Engine Optimizations (`wave: 2`)
- [x] [16-03-PLAN.md](phases/16-high-velocity-engine-and-core-optimization/16-03-PLAN.md) — Onda 3: Core Arithmetic, Hashing, Hardware & Cleanup (`wave: 3`)
- [x] [16-04-PLAN.md](phases/16-high-velocity-engine-and-core-optimization/16-04-PLAN.md) — Onda 4: Regression Tests, ASan/UBSan & Benchmark (`wave: 4`)

**Review:** [16-REVIEW.md](phases/16-high-velocity-engine-and-core-optimization/16-REVIEW.md)

---

### Fase 17: Otimização Micro-Arquitetural & Vazão dos Motores (DONE — 5 Ondas)
- [x] **Onda 1 (`17-01`) — Hardware Detection & `cpu_adx`**: Adicionar `cpu_adx` (CPUID Leaf 7, EBX bit 19), cache estático em `detect_hardware()`, suporte macOS `sysctl`, reconhecimento de CPUs modernas (`EPYC`, `Threadripper`, `Core Ultra`, `Apple M4`, `Neoverse`), limite real `sched_getaffinity` no Linux e ajustes em `--list-hardware`.
- [x] **Onda 2 (`17-02`) — Secp256k1 1-Pass Reduction & Runtime BMI2/ADX**: Fundir `reduce_p256_64` em 1 passe (`0x1000003D1ULL`), adicionar `mod_add_k1`/`mod_sub_k1` e implementar caminho runtime isolado `BMI2/ADX` (`target("bmi2,adx")`) exigindo `cpu_bmi2 && cpu_adx`, preservando fallback portátil automático para CPUs antigas e ARM64.
- [x] **Onda 3 (`17-03`) — Address Engine (`compress` 50% menos hashes)**: Calcular `Y` uma única vez (reaproveitado pelas 3 variantes GLV), pré-calcular `-Gn[i].y` fora do loop, fast-path 8 bytes para alvo único e lote de 64 HASH160s em `AdaptiveCuckooFilter::lookup_batch`.
- [x] **Onda 4 (`17-04`) — BSGS Pure-Affine Giant Steps & Batch Lookup**: Migrar Giant Steps de Jacobian + `batch_normalize` (~15 mults) para adição afim pura em lote (`kGiantSubLanes = 256`) com `batch_mod_inv_k1` (~3 mults) e usar `filter.lookup_batch(...)` SIMD.
- [x] **Onda 5 (`17-05`) — Kangaroo Lazy-Mod Distance, Validação & Benchmarks**: Acumulação condicional `lazy-mod` em `dist[i]` (segura até `bits = 256`), `mod_sub_k1` no loop afim, regressão `kCurveOrder`, validação Release/ASan/SSE2/PGO e benchmarks.

**Planos (5 ondas):**
- [x] [17-01-PLAN.md](phases/17-micro-arch-and-engine-throughput/17-01-PLAN.md) — Onda 1: Hardware Detection Hardening & `cpu_adx` (`wave: 1`)
- [x] [17-02-PLAN.md](phases/17-micro-arch-and-engine-throughput/17-02-PLAN.md) — Onda 2: Secp256k1 1-Pass Reduction & Runtime BMI2/ADX (`wave: 2`)
- [x] [17-03-PLAN.md](phases/17-micro-arch-and-engine-throughput/17-03-PLAN.md) — Onda 3: Address Engine Hashing Reduction & Batch Prefetch (`wave: 3`)
- [x] [17-04-PLAN.md](phases/17-micro-arch-and-engine-throughput/17-04-PLAN.md) — Onda 4: BSGS Pure-Affine Giant Steps & SIMD Batch Lookup (`wave: 4`)
- [x] [17-05-PLAN.md](phases/17-micro-arch-and-engine-throughput/17-05-PLAN.md) — Onda 5: Kangaroo Lazy-Mod, Verification & Benchmarks (`wave: 5`)

**Review:** [17-REVIEW.md](phases/17-micro-arch-and-engine-throughput/17-REVIEW.md)

---
*Generated by GSD Lifecycle Management.*
