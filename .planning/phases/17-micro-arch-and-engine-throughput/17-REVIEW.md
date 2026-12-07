# Phase 17 Review: Micro-Arch & Engine Throughput

**Status:** DONE — Validated via Release (`-O3 -march=native`), `ASan/UBSan`, `ARCH=sse2`, and `PGO` in WSL2 (`g++`).
**Date:** 2026-12-07

---

## Summary of Implemented Waves

### Wave 1 (`17-01`) — Hardware Detection Hardening & `cpu_adx`
- **`system/types.hpp`**: Added `cpu_adx = 1u << 10u` to `CPUFeature`.
- **`system/hardware.cpp`**:
  - Added CPUID Leaf 7 (`subleaf 0`, `EBX` bit 19) `ADX` detection across MSVC and GCC/Clang.
  - Added static `std::call_once` cache in `detect_hardware()` for immutable hardware fields while keeping `ram_available` dynamically queried per call.
  - Added Linux `sched_getaffinity` active-core cap, macOS `sysctlbyname` detection (`hw.Physicalcpu`, `hw.l1dcachesize`, `hw.l2cachesize`, `hw.l3cachesize`), and modern CPU taxonomy (`EPYC`, `Threadripper`, `Core Ultra`, `Apple M4`, `Neoverse`).
  - Replaced misleading unknown DMI/memory fallbacks so `detect_memory_channels()` and `detect_memory_gen()` return `0` when unknown; updated `system/cli.cpp` `--list-hardware` to display `Free` RAM, `, ADX`, and omit unknown `DDR0`/`Channels: 0`.

### Wave 2 (`17-02`) — Secp256k1 1-Pass Reduction & Runtime BMI2/ADX
- **`core/secp256k1.hpp`**: Added inline `mod_add_k1` and `mod_sub_k1` exploiting $2^{256} - P = \text{0x1000003D1}$.
- **`core/secp256k1.cpp`**:
  - Rewrote `reduce_p256_64` into single-pass Crandall reduction multiplying upper limbs by `0x1000003D1ULL`.
  - Added x86-64 `mulx`/`adcx`/`adox` 256×256 wide multiplication and 10-`mulx` wide squaring (`mul_wide_256_k1_bmi2_adx`, `sqr_wide_256_k1_bmi2_adx`), inline under `__BMI2__ && __ADX__`, plus `[[gnu::noinline]] __attribute__((target("bmi2,adx")))` batch paths for `mod_inv_k1_chain`, `batch_mod_inv_k1`, and `batch_normalize` selected once via `std::call_once` when `(hw.features & (cpu_bmi2 | cpu_adx)) == (cpu_bmi2 | cpu_adx)`.
  - Preserved portable `__int128` path cleanly for `ARCH=sse2`, pre-Broadwell/pre-Zen CPUs, and ARM64.
  - Switched `double_point`, `add_points`, `add_points_mixed`, `is_point_on_curve`, and `secp256k1_multiply_glv` to `mod_add_k1`/`mod_sub_k1`.

### Wave 3 (`17-03`) — Address Engine Throughput
- **`engine/app.hpp` & `engine/address.cpp`**:
  - Precomputed `Gn_neg_y[kHalfBatch]` in `run_hybrid_worker`.
  - Computed `Y` once per base point (shared by all 3 GLV variants via $\phi(P).y = P.y$), hashing only exact parity `0x02`/`0x03` in `-l compress` and `+Y` in `-l uncompress` for `bits < 256` (halving SHA-256 + RIPEMD-160 + filter calls, while keeping dual-sign symmetry checks for `bits == 256`).
  - Added 8-byte `uint64_t` prefix fast-path skipping `AdaptiveCuckooFilter` and binary search for single-target runs, and 64-item `lookup_batch` accumulation for multi-target runs.

### Wave 4 (`17-04`) — BSGS Pure-Affine Giant Steps & SIMD Batch Lookup
- **`core/adaptive_filter.hpp`**: Factored `AdaptiveCuckooFilter::encode_u64(uint64_t, uint8_t[20])`.
- **`engine/bsgs.cpp`**:
  - Replaced Giant Step Jacobian additions + `batch_normalize` with Pure-Affine `kGiantSubLanes = 256` strided lanes initialized in a single `batch_normalize`, advancing via `batch_mod_inv_k1` (~3 mults/sqrs per step vs ~15) with exact `dx == 0`/`infinity` scalar fallback and checkpoint `thread_next_j` preservation.
  - Switched Giant Step filter checks to SIMD `filter.lookup_batch(...)` across active lanes.

### Wave 5 (`17-05`) — Kangaroo Lazy-Mod Distance, Tests & Benchmarks
- **`engine/kangaroo.cpp`**: Added `add_dist_lazy` modular distance accumulation (`carry != 0 || (dst.limbs[3] == ~0ULL && dst >= kCurveOrder)`) and `mod_sub_k1` in the Pure-Affine fleet loop.
- **Expanded Tests**:
  - `tests/crypto_test.cpp`: `test_phase17_optimizations` (10,000 differential checks for `mod_add_k1`/`mod_sub_k1`/`mod_mul_k1`/`mod_square_k1`, `batch_mod_inv_k1` zero preservation, `detect_hardware()` idempotency; **135/135 passed**).
  - `tests/simd_test.cpp`: Validated SSE4.1, AVX2, and `AdaptiveCuckooFilter::encode_u64` batch lookup.
  - `tests/e2e_test.cpp`: Added compressed GLV even/odd-Y parity E2E, multi-target 64-item `lookup_batch` E2E, 4-thread Pure-Affine BSGS 20-bit E2E, and Kangaroo `kCurveOrder` wrap E2E (**10/10 E2E scenarios passed**).

---

## Verification Matrix (WSL2 `g++`)

| Check | Command | Result |
|---|---|---|
| Release (`-march=native`, `-O3`, `-flto=auto`) | `make clean && make -j4 all && make -j4 test` | **PASS** (0 warnings; all 6 test binaries green: 135/135 crypto, simd, cuckoo, stress, 10/10 e2e, arm64 fallback) |
| Sanitizers (`ASan + UBSan`) | `make -j4 asan` | **PASS** (all 6 test binaries clean, 0 leaks/UB) |
| Legacy SSE2 Baseline (`-mno-avx`) | `make clean && make ARCH=sse2 -j4 all test` | **PASS** (all 6 test binaries green on host; verifies portable + runtime `bmi2,adx` batch dispatch) |
| Profile-Guided Optimization (`PGO`) | `make clean && make -j4 pgo-gen && make -j4 pgo-use && make -j4 test` | **PASS** (all 6 test binaries green) |
| Hardware Info CLI | `./build/address --list-hardware` | Reported `AVX2, SSSE3, SSE4, AVX, AVX2, SHA-NI, BMI2, ADX`, `Memory: 7GB (Free: 6GB)`, `ISA Level: AVX2` |

## Observed Engine Benchmarks (6 Threads, PGO Release in WSL2)
- **`address`** (`-R hybrid -k 1024 -l compress --no-endo -b 36 -t 6 --benchmark`): **19 M Keys/s** | **19 M Checks/s**
- **`address`** (`-R hybrid -k 1024 -l compress -b 36 -t 6 --benchmark` w/ GLV): **7.6 M Keys/s** | **23 M Checks/s**
- **`address`** (sequential `-b 32 -t 6 --benchmark`): **7.1 M Keys/s**
- **`bsgs`** (`-b 46 -t 6 --max-ram 256MB --benchmark`, 8,388,608 baby steps, $2^{45}$ search space): Exhausted cleanly in **1.722s**
- **`kangaroo`** (`-b 48 -t 6 --max-ram 64MB --benchmark`): **22 M Hops/s**
