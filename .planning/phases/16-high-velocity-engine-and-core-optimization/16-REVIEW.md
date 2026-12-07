# Phase 16 Review: Correções Críticas, Salto de Velocidade dos Motores & Limpeza

## Status: COMPLETED & VALIDATED IN WSL (x86_64 AVX2/SSE4.1 + ASan/UBSan)

**Data:** 2026-12-07
**Ambiente:** WSL2 Ubuntu (`g++ 15.2.0`, `-std=c++17 -O3 -flto=auto -pthread -funroll-loops -fomit-frame-pointer -march=native`)

---

## Resumo das Melhorias Executadas (4 Ondas)

1. **Onda 1 — Corretude, Concorrência & Segurança**:
   - **Kangaroo DP Hash & Sharding**: Eliminado clustering de trailing-zeros em [`engine/kangaroo.cpp`](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/engine/kangaroo.cpp) e [`core/hash_table.hpp`](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/core/hash_table.hpp) usando SplitMix64 sobre `x.limbs[0..1]`; corrigido `mod_sub(..., kCurveOrder)`, sincronização de checkpoint por thread (`target_y.x` e `dp_bits`), retorno de `TrapTable::insert`, threshold em `75%` de `total_max_traps`, `CreateFileMappingA` no Windows e snapshot sem lock durante I/O em `dump_shards_to_disk`.
   - **Address Hybrid & Sequencial**: LCG com aritmética 128-bit (`unsigned __int128`) em [`engine/address.cpp`](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/engine/address.cpp), claim de chunk protegido por mutex (`g_chunk_claim_mtx`), clamp de `end < kCurveOrder`, guarda para `bits == 256`, checkpoint validado com erro explícito (`return 1`), tracking de taxa apenas da sessão e reset de `g_interrupt_requested`.
   - **BSGS**: Corrida de dados protegida com `std::mutex sol_mtx`, rastreamento exato do menor `j` por thread (`thread_next_j`), ponto no infinito e validação de alvo/threads em [`engine/bsgs.cpp`](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/engine/bsgs.cpp).
   - **Core, Targets, Base58, CLI & Checkpoint**:
     - `secp256k1.cpp`: corrigida inversão em `add_points_mixed`, preservado `k1_neg` quando `k2.is_zero()` no GLV e corrigida heurística decimal/hex de `parse_big_int` (`>= 64` chars).
     - `secp256k1.hpp`: substituído aliasing `uint64_t*` por `std::memcpy` e removida declaração duplicada.
     - `core/base58.cpp`: zeros iniciais corrigidos (`digits_length = 0`, `output_length = 0`).
     - `core/ripemd160.hpp` & `core/ripemd160-neon.cpp`: suporte a mensagens multi-bloco `>= 56` bytes, correção da função de round `F1`, proteção contra lanes nulas (`all_valid`), `std::memcpy` no I/O e `ROTL_N` seguro em runtime no NEON.
     - `core/sha256-arm64.cpp` & `core/hash.cpp`: prefixos `0x` em constantes ARM64, detecção em runtime via `getauxval(AT_HWCAP)` / `sysctlbyname`, proteção `all_valid` em `hash4`/`hash8`.
     - `system/targets.cpp`: decodificador BIP-173 Bech32 completo (`bech32_polymod`), versão `0x00` obrigatória no Base58Check e `require_pubkeys_only` rejeitando `hash160`.
     - `system/cli.cpp` & `system/checkpoint.cpp`: parsing estrito `parse_uint64_strict`/`parse_uint32_strict`, `--help` funcional no `address` e validação de bounds/enums de checkpoint.
     - `core/adaptive_filter.hpp` & `.cpp`: rule-of-five (move-only), fallback para bytes `8..15` quando os bytes baixos são zero, threshold HugePages `>= 1MB`, checagem de bucket 2 antes de eviction e `lookup_batch` em blocos de `<= 1024` (sem truncamento).

2. **Onda 2 — Salto de Velocidade nos Motores**:
   - **Kangaroo Pure-Affine Fleet**: modelo Pure-Affine em lote (`kFleetSize = 512`, inversão única via Montgomery `batch_mod_inv_k1`, ~6 mults/salto), inicialização distribuída van Oorschot-Wiener, tabela de saltos escalada com `gcd = 1` garantindo mistura de paridade e quebra de congruências modulares, e `TrapEntry` alinhado a exatos 64 bytes em [`core/hash_table.hpp`](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/core/hash_table.hpp). Observado `14 M/s` em 4 threads (benchmark `-b 50 --max-ram 128MB`) e solução de alvo 45-bit em `< 7s` no WSL2.
   - **BSGS**: filtro Cuckoo adaptativo com lookup em lote, baby steps paralelos, recorte de range `[j_start..j_end]` e simetria `±P` dobrando o alcance por passo gigante (`step_size = 2 * num_baby_steps`).
   - **Address**: `kBatch = 4096` (`kHalfBatch = 2048`), cálculo de `Y` pulado quando apenas `compress` está ativo e serialização única do coordenador `X` para `0x02`/`0x03`.

3. **Onda 3 — Core, Hashing, Hardware, Build & Limpeza**:
   - `core/secp256k1.cpp`: `mod_inv` sobre `kFieldPrime` usando addition chain dedicada (14 multiplicaçōes vs ~252), `double_point`/`add_points*` com `mod_add` no lugar de `mod_mul_k1(2/3/4/8)`, `secp256k1_multiply` com janela pré-normalizada em coordenadas afins (`add_points_mixed`), `phi()` via `mod_mul_k1`, e `deserialize_pubkey` direto via `bytes32_to_bigint`.
   - `core/ripemd160.hpp` (`ripemd160_batch8`): desdobramento em 5×16 rodadas com rotações imediatas, eliminação de adições em palavras zero `X[9..13, 15]` e `ANDNOT` em `F3`.
   - `core/hash.cpp`: remoção do código morto `transform_shani` e otimização do `Sha256::hash8` com janela circular `W[16]` e `MAJ` em 4 operações.
   - `core/adaptive_filter_sse4.cpp`, `avx2.cpp`, `avx512.cpp`: guardas de arquitetura x86 e empacotamento amplo (`__m256i` para 2 itens / 16 slots no AVX2; `__m512i` para 4 itens / 32 slots no AVX-512).
   - **Limpeza**: removidos os 6 arquivos SIMD mortos/quebrados (`core/sha256-sse4.cpp`, `core/sha256-avx.cpp`, `core/sha256-avx2.cpp`, `core/sha256-avx512.cpp`, `core/ripemd160-sse4.cpp`, `core/ripemd160-avx2.cpp`).
   - `system/hardware.cpp`: validação de `OSXSAVE` + `xgetbv(0)` + `AVX512BW`/`AVX512VL`, parsing correto de nível de cache (Leaf 4 e `0x8000001D`), contagem física multi-socket por `(physical_id, core_id)`, `Ryzen 9`/`Cortex-A`, detecção de RAM no macOS e bounds/NUMA pinning + HugePages `GetLargePageMinimum()` no Windows.
   - `Makefile`: compilação incremental `$(BUILD_DIR)/obj/$(OBJ_MODE)/%.o` com `-MMD -MP`, flags `-flto=auto -pthread -funroll-loops -fomit-frame-pointer`, filtro de fontes SIMD por arquitetura, alvos `pgo-gen` / `pgo-use` e inclusão de `test_crypto_arm64` no `make test`.

---

## Validações Observadas

1. **Build Release + Suíte Completa (`make clean && make -j4 all && make -j4 test`)**:
   - `address`, `bsgs`, `kangaroo` e todos os 6 binários de teste compilados sem warnings.
   - `crypto_test`: **125 passed, 0 failed** (incluindo regressões Bech32, Base58 NUL/vazio, TrapTable 10k DPs, GLV `N-1`, `mod_inv` addition chain, `ripemd160` vazio e `>= 56B`, `Sha256` 56B NIST e `hash4`/`hash8` 33B/65B com lanes nulas, `parse_big_int` decimal 40 e 78 dígitos `kCurveOrder - 1`, `deserialize_pubkey` negativo, `batch_normalize` infinito e CLI estrito).
   - `simd_test`: **PASSED** (SSE4.1 e AVX2 diferenciais contra escalar).
   - `cuckoo_test`: **PASSED** (inclui `lookup_batch` de 4096 itens, move semantics e cauda mista de 1027 itens).
   - `stress_test`: **PASSED** (10 sinais SIGINT sem deadlock).
   - `e2e_test`: **PASSED** (6 cenários ponta a ponta com `REQUIRE()` sempre ativo: `address` sequential/hybrid uncompressed odd-Y + GLV/hybrid compressed, `bsgs` 18-bit, `kangaroo` 28-bit 1-thread e `kangaroo` 30-bit 2-threads).
   - `test_crypto_arm64`: **PASSED** (caminho fallback/scalar em x86_64).

2. **Sanitizers (`make -j4 asan` — ASan + UBSan)**, **`ARCH=sse2`** e **PGO (`pgo-gen` / `pgo-use`)**:
   - Todas as 6 suítes passaram com **0 erros de memória e 0 violações de comportamento indefinido** no ASan/UBSan.
   - `make ARCH=sse2 -j4 all test` (`-march=x86-64 -msse2 -mno-avx` em `build/obj/release-sse2`) compilou e passou 100% sem `SIGILL`.
   - `make -j4 pgo-gen && make -j4 pgo-use && make -j4 test` gerou e aplicou perfis `.gcda` sem avisos `-Wmissing-profile` e passou 100%.

3. **Relatório Completo de Code Review**:
   - Ver [16-CODE-REVIEW.md](file:///c:/Users/Carlos/Documents/Workspace/Bchaves/.planning/phases/16-high-velocity-engine-and-core-optimization/16-CODE-REVIEW.md).

3. **Escopo não executado diretamente neste host**:
   - Backends `AVX-512` e `ARM64 NEON` dependem de CPU compatível e não foram executados nativamente neste ambiente AVX2 x86_64.
   - `make verify-formal` permanece opcional caso `elan`/`lake` esteja instalado no PATH.
