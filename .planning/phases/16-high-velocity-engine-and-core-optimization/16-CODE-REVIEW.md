# Code Review — Fase 16 (Revisão Adversarial Multi-Agente + Remediação `/gsd-review --fix`)

**Data:** 2026-12-07
**Status:** **REMEDIADO E VALIDADO** — Todos os achados CRITICAL, HIGH, MEDIUM e LOW foram corrigidos e revalidados no WSL2 (`Release`, `ARCH=sse2`, `pgo-gen`/`pgo-use` e `ASan/UBSan`).
**Escopo:** Todos os 33 arquivos alterados/removidos na Fase 16 (`engine/*`, `core/*`, `system/*`, `Makefile`, `tests/*`).
**Metodologia:** Revisão estática adversarial independente com 3 agentes especializados em paralelo:
1. Motores de Busca (`engine/address.cpp`, `engine/bsgs.cpp`, `engine/kangaroo.cpp`, `modulos/kangaroo.cpp`, `tests/e2e_test.cpp`)
2. Core Criptográfico & SIMD (`core/secp256k1.*`, `core/hash.cpp`, `core/ripemd160.*`, `core/sha256-arm64.cpp`, `core/base58.cpp`, `tests/crypto_test.cpp`)
3. Estruturas de Dados, Sistema & Build (`core/hash_table.hpp`, `core/adaptive_filter*`, `system/*`, `Makefile`, `tests/test_cuckoo_adaptive.cpp`)

---

## Status da Remediação

| Severidade | Quantidade | Status | Observações |
|---|---|---|---|
| **CRITICAL** | 4 | **4 / 4 Corrigidos** | Kangaroo `mod_add`/`compute_proportional_offset`, linkage ARM64 `transform_arm_sha2`, `make pgo-gen`/`pgo-use` |
| **HIGH** | 12 | **12 / 12 Corrigidos** | `AdaptiveCuckooFilter` (`release()`, victim stash), Kangaroo (`infinity`, `range_start != 0`, atomic dump clear, `!filter_complete` + merge check), Hybrid mutex checkpoint + `unique_ptr<atomic[]>`, BSGS `j_end` overflow/underflow, isolamento `noinline target(...)` em `hash.cpp`/`ripemd160.hpp`, strict aliasing `batch_normalize`, `cpu_sse4`/Windows NUMA `GetNumaNodeProcessorMaskEx`, `ARCH=sse2` (`-march=x86-64`, `OBJ_DIR`), overflow checks 32-bit em `checkpoint.cpp`, `REQUIRE` no `e2e_test.cpp` |
| **MEDIUM** | 9 | **9 / 9 Corrigidos** | `flush_local_dps` amortizado a cada 32 iterações, `target_y.y` em checkpoints e `TRAP_VERSION = 4`, `end + 1` sequencial, `parse_big_int` `size == 64` (preservando decimais 65–78 dígitos), `alphabet_index('\0')`, `parse_uint64_strict` estrito + `--max-ram` + `-r bits:`, portabilidade (`arm64`, `clang++`, `<malloc.h>`, `__ARM_NEON`, `MappedFile`, `MoveFileExA`, MSVC CPUID cache), testes `Sha256::hash4`/`hash8`, Base58 e move/cauda do Cuckoo Filter |
| **LOW** | 7 | **7 / 7 Corrigidos** | Polling de 100ms nos loops de monitoramento, `sort_workers` respeitando `num_threads`, guarda `'\0'` em `targets.cpp`, includes/print em `cli.cpp`, checagem de overflow em `TrapTable`, `threads/batch_size == 0` em `checkpoint.cpp`, limpeza de macros/variáveis mortas em `hash.cpp`/`sha256-arm64.cpp`/`secp256k1.cpp` |

---

## Resumo Executivo

| Severidade | Quantidade | Principais Áreas |
|---|---|---|
| **CRITICAL** | 4 | Kangaroo 256-bit overflow/wrap, link ARM64 quebrado (`transform_arm_sha2`), `make pgo-gen` com flags inválidas |
| **HIGH** | 12 | UB no move-assign do Cuckoo Filter e `batch_normalize`, eviction incorreta no Cuckoo, raça de checkpoint no Hybrid Address, perda de traps no dump de emergência do Kangaroo, ponto no infinito no Kangaroo, underflow/overflow no BSGS, `SIGILL` potencial em CPUs SSE2/SSE4.1, `ARCH=sse2`/`OBJ_DIR` no `Makefile`, `assert()` no `e2e_test.cpp`, overflow 32-bit em `checkpoint.cpp` |
| **MEDIUM** | 9 | Validação de `target_y.y`/traps por alvo, `parse_big_int` decimais 64–78 dígitos, `parse_uint64_strict` com espaço inicial, `alphabet_index('\0')`, portabilidade MSVC/macOS (`arm64`, `mmap`, `<malloc.h>`, `-flto=thin`), lacunas de teste em `Sha256::hash4`/`hash8` |
| **LOW** | 7 | Contenção de `filter_mtx` no `flush_local_dps()` a cada 512 saltos, sleeps fixos de 1–5s nos loops de monitoramento, macros `#undef` em `hash4`, `strchr('\0')` em `targets.cpp`, variável não usada em `sha256-arm64.cpp` |

### Partes Verificadas como Corretas (Sem Problemas)
- **Aritmética Secp256k1**: Addition chain de `mod_inv_k1_chain` ($p - 2$), fórmulas Jacobian (`double_point`, `add_points`, `add_points_mixed`), GLV (`secp256k1_multiply_glv`, `phi`) e redução 512→256 bits verificadas matematicamente.
- **Kernels Hash**: Todas as 160 rodadas desdobradas de `ripemd160_batch8` (80 esquerda + 80 direita), `ripemd160` multi-bloco `>= 56` bytes, `Sha256::hash8` com `W[16]` circular e `MAJ` de 4 operações, e a matemática dos kernels ARM64/NEON (`ripemd160-neon.cpp`, `sha256-arm64.cpp`).
- **Estruturas e Parsing**: Layout 64B de `TrapEntry` e `m_flags` em `core/hash_table.hpp`; empacotamento AVX2 (2 itens) e AVX-512 (4 itens) e paginação de `lookup_batch` em `AdaptiveCuckooFilter`; decodificador BIP-173 Bech32 (`bech32_polymod`, witness v0, mixed-case) em `system/targets.cpp`; `OSXSAVE`/`xgetbv(0)` e deduplicação multi-socket `(physical id, core id)` em `system/hardware.cpp`.

---

## Achados CRITICAL (4)

### C1. `engine/kangaroo.cpp:858` — Acumulação de distância faz wrap mod $2^{256}$ em vez de mod `kCurveOrder`
- **Causa:** `local_fleet.dist[i] += g_jump_table[j_idx].distance;` usa soma 256-bit bruta. Em ranges próximos de `kCurveOrder` (ex.: `bits = 256`), `dist[i]` ultrapassa `kCurveOrder` (quebrando `mod_sub`, que exige operandos `< mod`) ou estoura $2^{256}$, corrompendo permanentemente a distância do canguru.
- **Correção:** Trocar `+=` por `bchaves::core::mod_add(local_fleet.dist[i], g_jump_table[j_idx].distance, bchaves::core::kCurveOrder)`.

### C2. `engine/kangaroo.cpp:707, 714` — Overflow de multiplicação 256-bit na distribuição inicial da frota
- **Causa:** `(range_width * BigInt(idx)) / BigInt(total_tame)` (e `half_width * BigInt(idx)`) trunca o produto para 256 bits. Quando `width_bits + log2(total_tame) >= 256` (ex.: `bits >= 248` com 1 thread ou `bits >= 243` com 32 threads), o produto estoura e posiciona cangurus fora do intervalo.
- **Correção:** Calcular `(range_width / BigInt(total_tame)) * BigInt(idx)` (somando o termo de resto `((range_width % total_tame) * idx) / total_tame`).

### C3. `core/hash.cpp:30, 46-48, 135-140` e `core/sha256-arm64.cpp:12, 34` — Falha garantida de linkagem em ARM64
- **Causa:**
  1. `extern void transform_arm_sha2(...)` em `core/hash.cpp:47` está dentro de `namespace { ... }` (linkage interno `bchaves::core::(anonymous namespace)::transform_arm_sha2`), nunca casando com `bchaves::core::transform_arm_sha2` definida em `core/sha256-arm64.cpp:34`.
  2. `core/hash.cpp` protege a chamada com `#if defined(__aarch64__)`, enquanto `core/sha256-arm64.cpp` protege a definição com `#if defined(__aarch64__) && defined(__ARM_FEATURE_CRYPTO)`.
- **Correção:** Mover a declaração `extern` para fora do namespace anônimo (em `namespace bchaves::core`) e alinhar as guardas `#if` entre os dois arquivos.

### C4. `Makefile:111-113` — `make pgo-gen` usa flags inválidas e falha sempre
- **Causa:** O alvo chama `--benchmark --threads 2`, mas a CLI só aceita `-t 2` (rejeitando `--threads` com erro) e exige arquivo/alvo inline + range (`-b`/`-r`).
- **Correção:** Usar `-t 2`, alvo inline válido e ranges pequenos (`-b 18`/`-b 20`/`-b 26`) com `--benchmark`, além de limpar os binários antes de relinkar em `pgo-gen`.

---

## Achados HIGH (12)

### H1. `core/adaptive_filter.cpp:117-135` — Move assignment invoca `this->~AdaptiveCuckooFilter()` diretamente (UB)
- **Causa:** Chamar o destrutor explícito encerra o tempo de vida de `*this`; atribuir membros depois sem placement-new é comportamento indefinido em C++17 sob `-O3 -flto`.
- **Correção:** Extrair método privado `void release() noexcept` (como em `TrapTable::release()`) e chamá-lo no destrutor e no `operator=(&&)`.

### H2. `core/adaptive_filter.cpp:193-218` — Falha de eviction no Cuckoo insere item errado em bucket errado e perde entrada existente
- **Causa:** Após `kMaxCuckooCount` realocações falharem, `fp` contém o último item deslocado (cujos buckets válidos são `cur_i` e `alt_index(cur_i, fp)`), mas a linha 214 tenta `insert_internal(fp, i1) || insert_internal(fp, i2)` (buckets do novo item) e, retornando `false`, deixa o item antigo permanentemente perdido.
- **Correção:** Manter uma vaga de `victim`/stash de 1 entrada (verificada em `lookup`/`lookup_batch`) ou fazer rollback da trilha de eviction.

### H3. `engine/kangaroo.cpp:602-607, 708-711, 868-871` — Aceita `range_start == 0` e descarta flag `infinity` na frota afim
- **Causa:** O range hex não rejeita `range_start.is_zero()`, e `AffineFleetState` não trata `next_p.infinity` (quando `target_y == -offset * G` ou `P == -J`), armazenando `(0, 0)` como ponto normal, gerando DP falso e corrompendo saltos futuros.
- **Correção:** Rejeitar `range_start.is_zero()` e tratar `next_p.infinity` explicitamente (resolvendo a chave se for Wild ou reseeding se for Tame).

### H4. `engine/kangaroo.cpp:967-980` — Race no dump de emergência apaga traps inseridos entre snapshot e `clear()`
- **Causa:** `dump_shards_to_disk` lê os shards `0..63` sequencialmente enquanto os workers continuam inserindo; depois o loop limpa todos os 64 shards, descartando traps gravados nesse intervalo.
- **Correção:** Limpar (ou fazer swap por uma `TrapTable` vazia) cada shard atomicamente sob `shard.mtx` no momento do snapshot quando for dump de emergência.

### H5. `engine/kangaroo.cpp:384, 494-496, 788-797, 837` — Colisões em disco ignoradas sob `--no-load` / falha do filtro, e sobrescrita no merge
- **Causa:** `lookup_trap_on_disk` só roda se `filter_maybe_present == true` (que é sempre falso em `--no-load` ou quando `trap_filter->insert()` falha, cujo retorno é ignorado). Em `dump_shards_to_disk`, `merged[k] = t` sobrescreve entradas do disco sem checar colisão Tame/Wild.
- **Correção:** Rastrear `bool filter_complete` (falso se `--no-load` ou qualquer `insert` falhar) para permitir busca em disco nesses casos; checar colisão Tame/Wild antes de sobrescrever em `merged`.

### H6. `engine/address.cpp:78, 90-99, 246-253` — Janela de race no checkpoint Híbrido e limite fixo de 256 threads
- **Causa:** `hybrid_safe_checkpoint_counter` lê `g_chunk_counter` e `g_active_chunks` sem adquirir `g_chunk_claim_mtx`, podendo salvar um contador à frente de um chunk recém-reivindicado antes de `g_active_chunks[tid]` ser gravado. Além disso, `kMaxHybridThreads = 256` ignora workers com `tid >= 256`.
- **Correção:** Travar `g_chunk_claim_mtx` em `hybrid_safe_checkpoint_counter` e dimensionar `active_chunks` dinamicamente por `num_threads`.

### H7. `engine/bsgs.cpp:155-159, 281, 354-361, 399` — Overflow em `j_end + 1ULL` e underflow em `j_end - num_threads`
- **Causa:** `j_end == UINT64_MAX` faz wrap para `0` em `j_end + 1ULL`; e `j > j_end - num_threads` faz underflow unsigned sempre que `j_end < num_threads` (ex.: ranges de 1–4 bits ou `-k` grande).
- **Correção:** Rejeitar `j_end == UINT64_MAX` e reescrever a guarda como `if (j_end < num_threads || j > j_end - num_threads)`.

### H8. `core/ripemd160.hpp:255-268` e `core/hash.cpp:195-198, 212-216, 315-334` — `target("avx2")`/`target("sse4.1")` em funções externas pode gerar `SIGILL` e quebra Clang `-mno-avx`
- **Causa:** `ripemd160_batch8` e `Sha256::hash8` colocam `target("avx2")` na função dispatcher externa (antes do `if (has_avx2)`), permitindo instruções VEX no prólogo; `Sha256::hash4` executa `_mm_shuffle_epi8` (SSSE3) sem checagem CPUID; e `#pragma GCC target` não é suportado no Clang.
- **Correção:** Isolar os kernels AVX2/SSSE3 em helpers `[[gnu::noinline]] __attribute__((target(...)))`, manter os dispatchers externos sem atributo de target e adicionar checagem CPUID de SSSE3 em `Sha256::hash4`.

### H9. `core/secp256k1.cpp:754-758` — Violação de strict aliasing em `batch_normalize`
- **Causa:** `reinterpret_cast<BigInt*>(prod_storage)` sobre array de `std::uint64_t` viola strict aliasing/lifetime em C++17.
- **Correção:** Declarar diretamente `alignas(32) BigInt prod_storage[MAX_STACK];`.

### H10. `system/hardware.cpp:220, 240, 789-793` — `cpu_sse4` com SSE4.1-only vs `target("sse4.2")` e `pin_thread_to_node` incorreto no Windows
- **Causa:** `cpu_sse4` usa `||` (ativando SSE4.2 em CPUs só com SSE4.1, risco de `SIGILL` em `adaptive_filter_sse4.cpp`); no Windows, `pin_thread_to_node` trata `node_id` como Processor Group e usa `Mask = -1` (falha com `ERROR_INVALID_PARAMETER` se grupo < 64 CPUs).
- **Correção:** Usar `&&` para `cpu_sse4` (ou baixar `adaptive_filter_sse4.cpp` para `sse4.1`) e usar `GetNumaNodeProcessorMaskEx` no Windows.

### H11. `Makefile:19-20, 37-41` — `ARCH=sse2` usa `-march=westmere` e `OBJ_DIR` não inclui `ARCH`
- **Causa:** `-march=westmere` habilita SSE4.2/POPCNT/AES-NI; e trocar `ARCH` sem `make clean` reutiliza objetos `-march=native`.
- **Correção:** Trocar para `-march=x86-64` em `ARCH=sse2` e incluir `$(ARCH)` no `OBJ_DIR`.

### H12. `system/checkpoint.cpp:69, 92-95` e `tests/e2e_test.cpp` — Overflow 32-bit no checkpoint e `assert()` no E2E
- **Causa:** `offset + length` e `count * 32u` podem sofrer wrap em builds 32-bit; e `tests/e2e_test.cpp` coloca `derive_key_info(...)` e validações dentro de `assert()`, que desaparecem sob `-DNDEBUG`.
- **Correção:** Usar checagens seguras contra overflow (`length > buffer.size() - offset`, `count > (buffer.size() - offset) / 32u`) e substituir `assert()` no `e2e_test.cpp` por uma macro `REQUIRE(cond)` sempre ativa.

---

## Achados MEDIUM (9)

1. **`engine/kangaroo.cpp:898` (Performance):** `flush_local_dps()` é chamado no fim de **todo** lote de 512 saltos (mesmo com apenas 1 DP), anulando o buffer local de 64 DPs e criando contenção global no `filter_mtx`. Deve fazer flush apenas quando o buffer encher, periodicamente (ex.: a cada 16–32 lotes) e ao encerrar a thread.
2. **`engine/bsgs.cpp:275-282` e `engine/kangaroo.cpp:294-344, 737`:** Checkpoints validam apenas `target_y.x` (ignorando paridade de `Y`), e os arquivos `shard_*.bin` do Kangaroo não registram o alvo `target_y` no cabeçalho (misturando Wild traps se outro alvo for executado no mesmo range).
3. **`engine/address.cpp:698-700, 794-800`:** Worker sequencial exaurido grava `next_key = end` em vez de `end + 1`, reprocessando a última chave ao retomar checkpoint.
4. **`core/secp256k1.cpp:1097-1106`:** `if (value.size() >= 64) base = 16;` corrompe ou rejeita inteiros decimais de 64–78 dígitos (como `bigint_to_decimal(kCurveOrder - 1)`).
5. **`core/base58.cpp:19-22`:** `std::strchr(kAlphabet, '\0')` retorna índice `58` em vez de `-1` para strings contendo NUL embutido.
6. **`system/cli.cpp:55-65, 103-119, 291-297`:** `parse_uint64_strict` aceita `" -5"` (espaço inicial burla `raw[0] == '-'`), `--max-ram ""` é ignorado e `1024ULL` pode dar overflow; `parse_kangaroo_cli` ainda usa `std::stoul` em `-r bits:...`.
7. **Portabilidade (`Makefile`, `core/hash_table.hpp`, `core/hash.cpp`, `core/ripemd160.hpp`, `engine/kangaroo.cpp`, `system/hardware.cpp`):**
   - `Makefile`: `uname -m` = `arm64` no Apple Silicon omite `core/sha256-arm64.cpp`; `-flto=auto` falha com `CXX=clang++`.
   - `core/hash_table.hpp`: falta `#include <malloc.h>` em `_WIN32`.
   - `core/ripemd160.hpp` / `ripemd160-neon.cpp`: checar `defined(__ARM_NEON)` em ARM 32-bit.
   - `engine/kangaroo.cpp`: `MappedFile` só habilita `mmap` em `__linux__` (desabilitado no macOS/BSD); `rename` no Windows pode falhar se o destino existir (usar `MoveFileExA(..., MOVEFILE_REPLACE_EXISTING)`).
   - `system/hardware.cpp`: `query_cpuid_caches` só compila em `__GNUC__` (pula MSVC).
8. **`tests/crypto_test.cpp`:** `Sha256::hash4` e `Sha256::hash8` (33B e 65B, lanes nulas) não possuem testes unitários diretos, nem `sha256` multi-bloco `>= 56B`, `parse_big_int` 64–78 dígitos decimais e `deserialize_pubkey` negativo.
9. **`tests/test_cuckoo_adaptive.cpp`:** Falta cobertura de move constructor/assignment e caudas não múltiplas de 4 (`count = 1027`) com lookups negativos em `lookup_batch`.

---

## Achados LOW (7)

1. `engine/address.cpp:820`, `engine/bsgs.cpp:425`, `engine/kangaroo.cpp:939`: loops de monitoramento dormem 1–5s fixos no topo antes de checar `found`, adicionando latência ociosa em buscas rápidas e testes.
2. `engine/bsgs.cpp:255-263`: sempre cria 16 threads para ordenar shards mesmo quando `-t 1` é solicitado.
3. `system/targets.cpp:89`: `std::strchr(kCharset, lower[i])` aceita `'\0'` embutido.
4. `system/cli.cpp:10-18, 144`: faltam `#include <limits>` / `<cctype>` e linha 144 imprime `ISA Level: AVX2 (AVX2-bit)`.
5. `core/hash_table.hpp:27-28`: loop `while (m_capacity < capacity) m_capacity <<= 1;` sem checagem de overflow extremo.
6. `system/checkpoint.cpp:224-231`: `state.threads == 0` e `state.batch_size == 0` não são rejeitados.
7. `core/sha256-arm64.cpp:46` (`efgh_old` não usada), `core/hash.cpp:227-306` (macros `*4` sem `#undef`), `core/secp256k1.cpp:878-879, 898` (declarações mortas e `data == nullptr`).
