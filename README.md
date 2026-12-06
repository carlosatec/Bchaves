<!-- generated-by: gsd-doc-writer -->
# 💎 Bchaves: Bitcoin Performance Engine

**Bchaves** is an ultra-high performance Bitcoin private key search engine, developed from scratch in C++17 with a focus on low-level optimization and advanced elliptic curve mathematics.

---

## Key Features

- **Hybrid-Endo Fusion Engine**: Native GLV endomorphism integration, tripling real throughput by processing 3 related keys per operation.
- **Per-Lane SIMD Secp256k1 Fleet**: Vectorized Jacobian arithmetic (`SSE4.1`, `AVX2`, `AVX-512`, `ARM64 NEON`) with deterministic per-lane jump selection, range-adaptive jump tables, and Montgomery batch inversion.
- **Adaptive Cuckoo Filter**: High-performance target matching with hardware-adaptive SIMD kernels (AVX-512, AVX2, SSE4.2, NEON), HugePages support, and software-pipelined prefetching.
- **ISA-Aware SIMD Acceleration**: Per-ISA optimized kernels for SHA-256 and RIPEMD-160 with automatic dispatching.
- **Optimized Field Arithmetic**: Exact Crandall reduction ($2^{256} \equiv 2^{32} + 977 \pmod p$) and tuned multiplication/square kernels (`mod_mul_k1`, `mod_square_k1`) for Secp256k1.
- **Hardware Detection**: Comprehensive CPU detection including cache sizes, NUMA topology, HugePages allocation, and advanced ISA features.
- **Atomic Checkpoints & Trap Persistence**: v6 checkpoints with CRC32 integrity and atomic `.tmp` + rename writes, plus binary-searched disk trap shards in Kangaroo mode.
- **Offline Formal Verification (`formal/`)**: Optional Lean 4 proofs for Secp256k1 Crandall reduction, GLV lattice identities, and 64-bit carry/borrow propagation (zero runtime overhead).
- **Multi-Architecture Support**: Full compatibility with x86_64 and ARM64 (Apple Silicon, Graviton) architectures.

---

## 🛠️ Build and Test

```bash
# Clone the repository
git clone https://github.com/carlosatec/Bchaves
cd Bchaves

# Build all search engines (address, bsgs, kangaroo)
make all

# Run full validation suite (crypto_test, simd_test, cuckoo_test, stress_test, e2e_test)
make test

# Run test suite under AddressSanitizer + UndefinedBehaviorSanitizer
make asan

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

This displays: CPU vendor/family/model, core counts, cache sizes, memory configuration, supported SIMD features (SSSE3, SSE4, AVX, AVX2, AVX512, SHA-NI, BMI2, NEON), ISA level, NUMA status, and recommended tuning parameters.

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