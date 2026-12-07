<!-- generated-by: gsd-doc-writer -->
# 💎 Bchaves: Bitcoin Performance Engine

![Versão](https://img.shields.io/badge/Vers%C3%A3o-2.17.0-blue) ![C++](https://img.shields.io/badge/C%2B%2B-%3E%3D%2017-777bb4) ![SIMD](https://img.shields.io/badge/SIMD-AVX512%20%7C%20AVX2%20%7C%20SSE4.1%20%7C%20NEON-brightgreen) ![Licença](https://img.shields.io/badge/Licen%C3%A7a-MIT-orange) ![Arquitetura](https://img.shields.io/badge/Arquitetura-x86__64%20%7C%20ARM64-informational)

**Bchaves** is an ultra-high performance Bitcoin private key search engine, developed from scratch in C++17 with a focus on low-level optimization, Pure-Affine batching, and advanced elliptic curve mathematics.

---

## Key Features

- **Hybrid-Endo Fusion Engine**: Native GLV endomorphism integration (`kBatch = 4096`), computing `Y` once per base point (shared by all 3 GLV variants via $\phi(P).y = P.y$) to cut SHA-256/RIPEMD-160 work by 50% (`bits < 256`), with precomputed `-Gn[i].y`, single-target 8-byte prefix fast-path, and 64-item `AdaptiveCuckooFilter::lookup_batch` accumulation.
- **Pure-Affine Kangaroo Fleet**: 512-kangaroo per-thread affine fleet with single Montgomery batch inversion (`batch_mod_inv_k1`, ~6 mults/hop), `mod_sub_k1` + `add_dist_lazy` modular distance accumulation, van Oorschot-Wiener distributed initialization, `gcd = 1` mixed-parity jump tables, and 64-byte cache-aligned `TrapEntry` shards with SplitMix64 DP hashing.
- **BSGS ±P Symmetry Engine**: Parallel Baby-Step generation, Pure-Affine Giant Steps (`kGiantSubLanes = 256` with `batch_mod_inv_k1`), SIMD `AdaptiveCuckooFilter::lookup_batch`, and ±P negation symmetry doubling giant-step coverage.
- **Adaptive Cuckoo Filter**: High-performance target matching with wide hardware-adaptive SIMD kernels (AVX-512 4-item, AVX2 2-item, SSE4.1, NEON), HugePages (`>= 1MB`), 1-entry victim stash, and software-pipelined prefetching.
- **ISA-Aware SIMD & Field Arithmetic**: Isolated `noinline` SIMD dispatch for SHA-256 (`hash4`/`hash8` rolling `W[16]`) and RIPEMD-160 (5×16 unrolled `batch8`, NEON `batch4`), single-pass Crandall reduction (`0x1000003D1ULL`), inline `mod_add_k1`/`mod_sub_k1`, x86_64 `BMI2/ADX` (`mulx`/`adcx`/`adox`) with portable `__int128` fallback, and addition-chain `mod_inv`.
- **Target & Checkpoint Integrity**: Full BIP-173 Bech32 (`bc1`/`tb1`) + Base58Check + raw pubkey target support, v6 atomic checkpoints with CRC32 integrity, and `TRAP_VERSION = 4` target-bound disk shards (`mmap` / `CreateFileMappingA`).
- **Offline Formal Verification (`formal/`)**: Optional Lean 4 proofs for Secp256k1 Crandall reduction, GLV lattice identities, and 64-bit carry/borrow propagation (zero runtime overhead).
- **Multi-Architecture Support**: Full compatibility with x86_64 (SSE2 baseline up to AVX-512) and ARM64 (Apple Silicon, Graviton).

---

## 🛠️ Build and Test

```bash
# Clone the repository
git clone https://github.com/carlosatec/Bchaves
cd Bchaves

# Run full validation pipeline (clean release build + all 6 test suites + ASan/UBSan)
make clean && make -j4 all && make -j4 test && make -j4 asan

# Optional: Profile-Guided Optimization (PGO) build
make pgo-gen && make pgo-use

# Optional: legacy x86-64 SSE2 baseline build (no AVX)
make ARCH=sse2 all

# Optional: check Lean 4 formal proofs in formal/ (requires elan/lake)
make verify-formal
```

---

## 🎮 Search Modules

### 1. Address Mode (`build/address`)
The primary engine for bit-range exploration (Puzzle search).
```bash
./build/address targets.txt -b 71 -R hybrid -k 4096 -A balanced
```

### 2. Kangaroo Mode (`build/kangaroo`)
Pollard's Kangaroo algorithm for large-range discrete logarithm problems.
```bash
./build/kangaroo targets.txt -b 75 -A max --trap-dir my_traps/
```

### 3. BSGS Mode (`build/bsgs`)
Baby-Step Giant-Step optimized for memory efficiency and lookup speed.
```bash
./build/bsgs pubkey.txt -b 40 -k 8192 -A max
```

---

## ⚙️ Hardware Auto-Tune (`-A`)

The **Auto-Tune** system automatically configures the engine based on your hardware and detected ISA level:

| Profile | Thread Count | Use Case |
|---------|--------------|----------|
| `safe` | 50% physical cores | Notebooks/Multitasking |
| `balanced` | 100% physical cores | Servers/Standard |
| `max` | 100% logical cores | Dedicated Rigs |

Batch size is automatically scaled by ISA level (SSE4=1x, AVX=2x, AVX2=4x, AVX512=8x).

---

## 🔍 Detect Your Hardware

View your system's detected CPU capabilities:

```bash
./build/address --list-hardware
```

This displays: CPU vendor/family/model, core counts, cache sizes, memory configuration, supported SIMD features (SSSE3, SSE4, AVX, AVX2, AVX512, SHA-NI, BMI2, ADX, NEON), ISA level, NUMA status, and recommended tuning parameters.

---

## 📚 Documentation

Detailed documentation is available in the `doc/` directory:

- [🚀 Getting Started](doc/GETTING-STARTED.md)
- [🏗️ System Architecture](doc/ARCHITECTURE.md)
- [⚙️ Configuration Reference](doc/CONFIGURATION.md)
- [🛠️ Development Guide](doc/DEVELOPMENT.md)
- [🧪 Testing and QA](doc/TESTING.md)

---

*Developed for cryptography enthusiasts and puzzle hunters.*
**Use responsibly.**