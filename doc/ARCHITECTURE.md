<!-- generated-by: gsd-doc-writer -->
# 🏗️ System Architecture

This document provides an in-depth overview of the **Bchaves** system architecture, from low-level cryptographic primitives to high-level search engine orchestration.

---

## 📐 High-Level Architecture

Bchaves follows a **four-layer architecture** designed for performance and modularity:

```
┌─────────────────────────────────────────────────────────────┐
│                     Search Modules (modulos/)                │
│   ┌─────────────┐  ┌─────────────┐  ┌─────────────────┐     │
│   │   address    │  │   kangaroo  │  │      bsgs       │     │
│   └─────────────┘  └─────────────┘  └─────────────────┘     │
└─────────────────────────────────────────────────────────────┘
                              │
                              ▼
┌─────────────────────────────────────────────────────────────┐
│                      Engine Layer (engine/)                 │
│   ┌─────────────┐  ┌─────────────┐  ┌─────────────────┐     │
│   │  app.cpp    │  │ address.cpp │  │  bsgs/kangaroo  │     │
│   └─────────────┘  └─────────────┘  └─────────────────┘     │
└─────────────────────────────────────────────────────────────┘
                              │
                              ▼
┌─────────────────────────────────────────────────────────────┐
│                      Core Layer (core/)                      │
│   ┌─────────────┐  ┌─────────────┐  ┌─────────────────┐     │
│   │ secp256k1   │  │    hash    │  │     cuckoo      │     │
│   └─────────────┘  └─────────────┘  └─────────────────┘     │
└─────────────────────────────────────────────────────────────┘
                              │
                              ▼
┌─────────────────────────────────────────────────────────────┐
│                    System Layer (system/)                    │
│   ┌─────────────┐  ┌─────────────┐  ┌─────────────────┐     │
│   │   hardware  │  │     cli    │  │   checkpoint   │     │
│   └─────────────┘  └─────────────┘  └─────────────────┘     │
└─────────────────────────────────────────────────────────────┘
```

---

## 🧬 Core Layer (`core/`)

The core layer provides low-level cryptographic primitives with no external dependencies.

### Secp256k1 Elliptic Curve & SIMD Fleet

Located in `core/secp256k1.cpp`, `core/secp256k1.hpp`, `core/secp256k1_fleet.hpp`, `core/secp256k1_reduce.hpp`, and `core/secp256k1-{sse4,avx2,avx512,arm64}.hpp`:

- **BigInt**: 256-bit unsigned integer implementation using 4x64-bit limbs.
- **Point Operations**: Jacobian coordinates for efficient point addition and doubling, plus Montgomery batch inversion (`batch_mod_inv_k1`).
- **SIMD Fleet Kernels**: Vectorized 2-lane (`SSE4.1`, `ARM64 NEON`), 4-lane (`AVX2`), and 8-lane (`AVX-512`) Jacobian addition using exact Crandall modular reduction ($2^{256} \equiv 2^{32} + 977 \pmod p$) and branchless 64-bit carry/borrow propagation.
- **GLV Endomorphism**: Implements the Gallant-Vanstone-Zyazin algorithm with exact 512-bit Babai rounding to split scalars into $k_1$ and $k_2$ components, achieving ~2x speedup in scalar multiplication.
- **Backend Selection**: Runtime selection between:
  - `auto`: Uses SIMD / hardware extensions when available
  - `portable`: Plain C++ implementation

### Hash Functions

Located in `core/hash.cpp` and `core/hash.hpp`:

- **SHA-256**: Full implementation with ISA-specific SIMD and Hardware acceleration.
- **Per-ISA Implementations**:
  - `core/sha256-sse4.cpp`: SSE4.1/4.2 optimized.
  - `core/sha256-avx2.cpp`: AVX2 (256-bit) optimized.
  - `core/sha256-arm64.cpp`: **ARMv8 Crypto Extensions** hardware acceleration (using `vsha256hq_u32`).
- **RIPEMD-160**:
  - `core/ripemd160-sse4.cpp`, `core/ripemd160-avx2.cpp`, `core/ripemd160-neon.cpp`: Multi-lane vectorized RIPEMD-160 kernels (`ripemd160_batch8` and NEON 4x).
- **SIMD Serialization**: `core/simd_hashing.hpp` provides vectorized big-endian byte-swap helpers (`store_bigint_be32`).
- **Address Derivation**: P2PKH address generation from public keys with multi-arch dispatch.

### Adaptive Cuckoo Filter

Located in `core/adaptive_filter.cpp` and `core/adaptive_filter.hpp`:

- **Static Performance Dispatch**: Uses a function-pointer based dispatcher that selects optimal kernels at initialization, eliminating branching overhead during the lookup loop.
- **ISA-Specific Kernels**: Specialized search routines for:
  - `core/adaptive_filter_avx512.cpp`: 512-bit bitmask comparisons.
  - `core/adaptive_filter_avx2.cpp`: 256-bit SIMD slot comparisons.
  - `core/adaptive_filter_sse4.cpp`: 128-bit SSE4.2 parallel matching.
  - `core/adaptive_filter_neon.cpp`: 128-bit NEON parallel matching for ARM64.
- **Zero-Cost Hashing**: Leverages HASH160 bits directly for fingerprints and indices, removing additional CPU cycles for hashing targets.
- **Batch Lookup**: Processes targets in batches (e.g., 8 items) to maximize SIMD register utilization and cache locality.
- **Cache-Line Alignment**: Memory is aligned to 64-byte boundaries to prevent false sharing and ensure single-access bucket reads.

---

## ⚙️ Engine Layer (`engine/`)

The engine layer orchestrates search algorithms and target matching.

### Search Modules

| Module | Algorithm | Use Case |
|--------|-----------|----------|
| `address` | Sequential & Hybrid LCG partitioned explorer | Bitcoin Puzzle searches (bit-range) |
| `kangaroo` | Pollard's Kangaroo (SoA Fleet + Disk Shards) | Discrete logarithm in large ranges |
| `bsgs` | Baby-Step Giant-Step | Memory-optimized range searches |

### Kangaroo Fleet & Trap Persistence (`engine/kangaroo.cpp`)

- **Deterministic Per-Lane Jumps**: Each kangaroo lane in the SoA fleet selects its own jump point (`x % 64`), maintaining 100% valid Markov walks across `AVX-512`, `AVX2`, `SSE4.1`, and `ARM64` lanes.
- **Range-Adaptive Scaling**: Jump table exponents and Distinguished Point bit masks automatically scale to the target range width.
- **RAM + Disk Collision Lookup**: Distinguished points are buffered in thread-local queues, filtered via `AdaptiveCuckooFilter`, stored in 64 sharded `TrapTable`s (`core/hash_table.hpp`), and merged atomically (`.tmp` + rename) to sorted shard files on disk (`lookup_trap_on_disk` with `mmap` on Linux and `ifstream` fallback elsewhere).

### Engine Orchestration (`engine/app.cpp`)

- **Target Loading**: Parses `targets.txt` and populates the Cuckoo filter (`system/targets.cpp`).
- **Result Reporting**: Writes found keys to `found.txt` with full context.
- **Backend Configuration**: Selects Secp256k1 arithmetic and hash backend based on CPU features.

### Checkpoint System (`system/checkpoint.cpp`)

- **Atomic Saves**: Progress serialized and written to `<file>.tmp`, flushed, and atomically renamed to `.ckp`.
- **Auto-Resume**: Detects existing checkpoints, validates parameters (including `batch_size` up to `1048576`), and resumes seamlessly (with low-water chunk tracking in Hybrid mode).
- **Corruption Protection**: v6 checkpoint format with CRC32 checksum and strict bounds checking.

---

## 🖥️ System Layer (`system/`)

Platform-specific utilities and runtime infrastructure.

### Hardware Detection (`system/hardware.cpp`) - Phase 6 Enhanced

The hardware detection module provides comprehensive CPU and system profiling:

- **CPU Brand Detection**: Parses CPU vendor (Intel, AMD, ARM), family (Core i7, Ryzen 7, Cortex-A, Apple M1/M2/M3), and model number.
- **Feature Detection**: Identifies available SIMD instructions via CPUID:
  - x86: SSSE3, SSE4, AVX, AVX2, AVX512, SHA-NI, BMI2
  - ARM64: NEON, AES, SHA2, PMULL
- **Cache Detection**: Queries L1, L2, and L3 cache sizes using CPUID leaf 4.
- **Core Topology**: Detects physical cores, logical cores, and SMT/hyper-threading status.
- **NUMA Detection**: Identifies multi-node NUMA configurations on servers.
- **Memory Profiling**: Estimates total RAM, available RAM, memory channels, and DDR generation.
- **ISA Level Resolution**: Determines the highest available instruction set (SSSE3 → SSE4 → AVX → AVX2 → AVX512, or NEON for ARM).

### ISA-Aware Auto-Tune (`system/hardware.cpp`)

The auto-tune system automatically scales batch size based on detected ISA level:

| ISA Level | Base Batch | ISA Multiplier | Optimized Components |
|-----------|------------|----------------|----------------------|
| SSSE3     | 256        | 1x             | Scalar Kernels       |
| SSE4      | 256        | 2x             | SSE4.2 Cuckoo/SHA    |
| AVX       | 256        | 2x             | AVX Hash/ECC         |
| AVX2      | 512        | 4x             | AVX2 Cuckoo/SHA/ECC  |
| AVX512    | 512        | 8x             | AVX512 Cuckoo/SHA/ECC|
| NEON      | 256        | 2x             | NEON Cuckoo/SHA/ECC  |

The batch size is further multiplied by the auto-tune profile (`safe`=1x, `balanced`=2x, `max`=4x) and CPU family adjustments (Xeon/Core i7/i9/Ryzen=1.5x, Apple Silicon=2x).

### CLI Parser (`system/cli.cpp`)

- **Unified Interface**: Consistent argument parsing across all search modules.
- **Validation**: Range checking and parameter validation.
- **Hardware Listing**: `--list-hardware` flag displays detected system capabilities.

### I/O and Checkpointing (`system/io.cpp`, `system/checkpoint.cpp`)

- **Memory-Mapped Files**: Efficient handling of large target sets.
- **Atomic Checkpoints**: Safe state persistence for long-running searches.

---

## 🧪 Data Flow

```
targets.txt
     │
     ▼
┌─────────────┐    ┌─────────────────┐    ┌─────────────────┐
│ Load Targets│───▶│ Build Cuckoo    │───▶│ Initialize      │
│ (system/)   │    │ Filter (core/)  │    │ Search Engine    │
└─────────────┘    └─────────────────┘    └─────────────────┘
                                               │
                    ┌──────────────────────────┤
                    ▼                          ▼
           ┌────────────────┐      ┌─────────────────┐
           │ Generate Keys   │      │ ECC Multiply    │
           │ (modulos/)      │      │ (core/secp256k1)│
           └────────────────┘      └─────────────────┘
                    │                          │
                    └────────────┬─────────────┘
                                 ▼
                    ┌─────────────────────────┐
                    │ Hash (SHA256+RIPEMD160) │
                    │ (core/hash) - ISA-aware │
                    └─────────────────────────┘
                                 │
                                 ▼
                    ┌─────────────────────────┐
                    │ Cuckoo Filter Match     │
                    │ (core/cuckoo)           │
                    └─────────────────────────┘
                                 │
                    ┌────────────┴────────────┐
                    ▼                         ▼
             ┌─────────────┐          ┌──────────────┐
             │ Not Found   │          │ FOUND!       │
             │ Continue    │          │ report_found │
             └─────────────┘          └──────────────┘
```

---

## 🔧 Build System

The project uses a **Makefile-based build system** with modular compilation:

- **Build Directory**: All binaries output to `build/`
- **Target Compilation**: Each search module (`address`, `bsgs`, `kangaroo`) compiles against shared `core/` and `engine/` sources.
- **Cross-Platform**: Supports x86_64 (SSE2, AVX, AVX2, AVX512) and ARM64 (Apple Silicon, AWS Graviton).
- **Build Targets**:
  - `make all` - Build all engines (`address`, `bsgs`, `kangaroo`)
  - `make address` - Build address engine only
  - `make bsgs` - Build BSGS engine only
  - `make kangaroo` - Build Kangaroo engine only
  - `make test` - Build and run all 5 test suites (`crypto_test`, `simd_test`, `cuckoo_test`, `stress_test`, `e2e_test`)
  - `make debug` - Build engines with `-g -O0 -DDEBUG`
  - `make asan` - Build and run all 5 test suites under AddressSanitizer + UndefinedBehaviorSanitizer
  - `make verify-formal` - Run optional offline Lean 4 formal proofs in `formal/` (zero runtime overhead)

---

## 📐 Offline Formal Verification (`formal/`)

The optional `formal/` directory contains standalone **Lean 4** proofs (`Constants.lean`, `FieldReduction.lean`, `GLV.lean`, `CarryModel.lean`) certifying:
- Secp256k1 Crandall identity $2^{256} \equiv 2^{32} + 977 \pmod p$ and limb-shifted reduction ($2^{256+64i}$).
- GLV eigenvalue relations ($\lambda^2 + \lambda + 1 \equiv 0 \pmod n$, $\beta^3 \equiv 1 \pmod p$), lattice determinant $= n$, and decomposition congruence.
- Exact 64-bit unsigned carry-out and borrow-out conditions used by the SIMD field kernels.

Nothing in `formal/` is linked into the C++ executables, preserving **0% runtime overhead**.

---

*Generated by GSD Documentation System.*