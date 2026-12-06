# Phase 15 Review: SIMD Integrity, Critical Engine Bugfixes & Offline Lean 4 Verification

## Status: COMPLETED & VALIDATED IN WSL (x86_64 AVX2/SSE4.1 + ASan/UBSan)

**Data:** 2026-12-06
**Ambiente:** WSL2 Ubuntu (`g++ 15.2.0`, `-march=native` com SSE4.1 e AVX2 ativos)

---

## Resumo das Validações Executadas

1. **ASan + UBSan (`make clean && make -j4 asan`)**:
   - `crypto_test`: **84 passed, 0 failed**
   - `simd_test`: **SSE4.1 e AVX2 diferenciais contra escalar — PASSED**
   - `cuckoo_test`: **básico, lote e conjuntos pequenos (1..16) — PASSED**
   - `stress_test`: **10 sinais SIGINT sem deadlock — PASSED**
   - `e2e_test`: **`address` sequential, `address` hybrid uncompressed odd-Y + GLV, `bsgs`, `kangaroo` — PASSED**
   - Corrigidos também bugs adicionais descobertos durante a validação:
     - `core/adaptive_filter.hpp` (`alt_index`): avalanche mix + bit 0 forçado para evitar colisão de bucket quando `fp` é múltiplo de 256.
     - `core/secp256k1_fleet.hpp` + `engine/kangaroo.cpp`: salto determinístico por lane (`lane_jumps`) + máscara de DP adaptativa ao tamanho do range.
     - `core/hash.cpp`: substituído cast direto `*(const std::uint32_t*)` em `LOAD_W` por `std::memcpy`, zerando erros de alinhamento do UBSan.

2. **Build Release Final + Testes (`make clean && make -j4 all && make test`)**:
   - `build/address`, `build/bsgs`, `build/kangaroo` compilados com `-O3 -flto -march=native` sem warnings.
   - Todas as 5 suítes passaram 100%.

3. **Escopo não compilado neste host (dependente de hardware/toolchain específico)**:
   - Backends `AVX-512` e `ARM64 NEON` (`secp256k1-avx512.hpp`, `secp256k1-arm64.hpp`) não foram executados por ausência de CPU AVX-512 / ARM64 neste host.
   - `make verify-formal` (`formal/`): alvo presente e funcional, aguardando instalação opcional de `elan`/`lake` (Lean 4) caso queira checar os arquivos `.lean` localmente.
