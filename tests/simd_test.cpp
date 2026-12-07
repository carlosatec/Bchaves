/*
 * Bchaves: SIMD Crypto Validation Suite
 * 
 * Descrição: Validação diferencial bit a bit dos kernels SIMD (SSE4, AVX2, AVX-512, ARM64)
 *            e da frota (secp256k1_fleet) contra a implementação escalar de referência.
 */
#include "core/secp256k1.hpp"
#include "core/secp256k1-sse4.hpp"
#include "core/secp256k1-avx2.hpp"
#include "core/secp256k1-avx512.hpp"
#include "core/secp256k1-arm64.hpp"
#include "core/secp256k1_fleet.hpp"
#include "core/adaptive_filter.hpp"
#include "system/hardware.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <random>
#include <vector>

using namespace bchaves::core;

namespace {

#if defined(__SSE4_1__) || defined(__AVX2__) || defined(__AVX512F__) || (defined(__aarch64__) && defined(__ARM_NEON))
BigInt random_field_element(std::mt19937_64& rng) {
    BigInt v;
    do {
        for (int i = 0; i < 4; ++i) v.limbs[i] = rng();
    } while (v >= kFieldPrime);
    return v;
}

std::vector<BigInt> edge_field_elements() {
    BigInt zero(0);
    BigInt one(1);
    BigInt two(2);
    BigInt p_minus_1 = kFieldPrime - BigInt(1);
    BigInt p_minus_2 = kFieldPrime - BigInt(2);
    BigInt c_val(0x1000003D1ULL);
    BigInt c_minus_1(0x1000003D0ULL);
    BigInt max64(0xFFFFFFFFFFFFFFFFULL);
    BigInt high_carry;
    high_carry.limbs = {0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0ULL};
    return {zero, one, two, c_minus_1, c_val, max64, high_carry, p_minus_2, p_minus_1};
}
#endif

#if defined(__SSE4_1__)
void test_sse4_differential() {
    std::cout << "[*] Testing SSE4.1 SIMD Backend (differential vs scalar)...\n";
    using namespace bchaves::core::secp256k1_sse4;

    // 1. mul64x64_full edge checks (including lh+hl overflow)
    {
        const uint64_t lhs[2] = {0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFF00000001ULL};
        const uint64_t rhs[2] = {0xFFFFFFFFFFFFFFFFULL, 2ULL};
        __m128i a = _mm_set_epi64x(lhs[1], lhs[0]);
        __m128i b = _mm_set_epi64x(rhs[1], rhs[0]);
        __m128i lo, hi;
        mul64x64_full(a, b, lo, hi);

        uint64_t r_lo[2], r_hi[2];
        _mm_storeu_si128(reinterpret_cast<__m128i*>(r_lo), lo);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(r_hi), hi);

        for (int lane = 0; lane < 2; ++lane) {
            unsigned __int128 prod = static_cast<unsigned __int128>(lhs[lane]) * rhs[lane];
            assert(r_lo[lane] == static_cast<uint64_t>(prod));
            assert(r_hi[lane] == static_cast<uint64_t>(prod >> 64));
        }
    }

    // 2. add_mod / sub_mod / mul_mod edge + random checks
    std::mt19937_64 rng(0x55E40001ULL);
    auto edges = edge_field_elements();
    std::vector<BigInt> pool = edges;
    for (int i = 0; i < 200; ++i) pool.push_back(random_field_element(rng));

    for (size_t idx = 0; idx + 1 < pool.size(); idx += 2) {
        BigInt a0 = pool[idx];
        BigInt a1 = pool[idx + 1];
        BigInt b0 = pool[(idx * 7 + 3) % pool.size()];
        BigInt b1 = pool[(idx * 13 + 5) % pool.size()];

        fe_sse4 va, vb, vr;
        for (int l = 0; l < 4; ++l) {
            va[l] = _mm_set_epi64x(a1.limbs[l], a0.limbs[l]);
            vb[l] = _mm_set_epi64x(b1.limbs[l], b0.limbs[l]);
        }

        auto extract = [&](const fe_sse4& v, int lane) {
            BigInt out;
            for (int l = 0; l < 4; ++l) {
                uint64_t tmp[2];
                _mm_storeu_si128(reinterpret_cast<__m128i*>(tmp), v[l]);
                out.limbs[l] = tmp[lane];
            }
            return out;
        };

        add_mod_sse4(vr, va, vb);
        assert(extract(vr, 0) == mod_add(a0, b0, kFieldPrime));
        assert(extract(vr, 1) == mod_add(a1, b1, kFieldPrime));

        sub_mod_sse4(vr, va, vb);
        assert(extract(vr, 0) == mod_sub(a0, b0, kFieldPrime));
        assert(extract(vr, 1) == mod_sub(a1, b1, kFieldPrime));

        mul_mod_sse4(vr, va, vb);
        assert(extract(vr, 0) == mod_mul_k1(a0, b0));
        assert(extract(vr, 1) == mod_mul_k1(a1, b1));
    }

    // 3. point_add_sse4 + add_fleet_sse4 + batch_normalize_fleet vs scalar
    fleet::FleetState fs(4);
    std::vector<Secp256k1Point> ref_p(4);
    Secp256k1Point jump = secp256k1_multiply(BigInt(1234567));
    for (size_t i = 0; i < 4; ++i) {
        ref_p[i] = secp256k1_multiply(BigInt(1000 + i * 73));
        for (int l = 0; l < 4; ++l) {
            fs.x[l][i] = ref_p[i].x.limbs[l];
            fs.y[l][i] = ref_p[i].y.limbs[l];
            fs.z[l][i] = (l == 0) ? 1 : 0;
        }
    }
    fleet::add_fleet_sse4(fs, 0, jump);
    fleet::add_fleet_sse4(fs, 2, jump);
    fleet::batch_normalize_fleet(fs);
    for (size_t i = 0; i < 4; ++i) {
        Secp256k1Point exp = secp256k1_add(ref_p[i], jump);
        for (int l = 0; l < 4; ++l) {
            assert(fs.x[l][i] == exp.x.limbs[l]);
            assert(fs.y[l][i] == exp.y.limbs[l]);
            assert(fs.z[l][i] == ((l == 0) ? 1ULL : 0ULL));
        }
    }
    std::cout << "  [+] SSE4.1 differential field & fleet checks: PASSED\n";
}
#endif

#if defined(__AVX2__)
void test_avx2_differential() {
    std::cout << "[*] Testing AVX2 SIMD Backend (differential vs scalar)...\n";
    using namespace bchaves::core::secp256k1_avx2;

    std::mt19937_64 rng(0xA7E20002ULL);
    auto pool = edge_field_elements();
    for (int i = 0; i < 400; ++i) pool.push_back(random_field_element(rng));

    for (size_t idx = 0; idx + 3 < pool.size(); idx += 4) {
        BigInt a[4], b[4];
        fe_avx2 va, vb, vr;
        for (int lane = 0; lane < 4; ++lane) {
            a[lane] = pool[idx + lane];
            b[lane] = pool[(idx * 5 + lane * 11 + 1) % pool.size()];
        }
        for (int l = 0; l < 4; ++l) {
            va[l] = _mm256_set_epi64x(a[3].limbs[l], a[2].limbs[l], a[1].limbs[l], a[0].limbs[l]);
            vb[l] = _mm256_set_epi64x(b[3].limbs[l], b[2].limbs[l], b[1].limbs[l], b[0].limbs[l]);
        }

        auto extract = [&](const fe_avx2& v, int lane) {
            BigInt out;
            for (int l = 0; l < 4; ++l) {
                uint64_t tmp[4];
                _mm256_storeu_si256(reinterpret_cast<__m256i*>(tmp), v[l]);
                out.limbs[l] = tmp[lane];
            }
            return out;
        };

        add_mod_avx2(vr, va, vb);
        for (int lane = 0; lane < 4; ++lane) assert(extract(vr, lane) == mod_add(a[lane], b[lane], kFieldPrime));

        sub_mod_avx2(vr, va, vb);
        for (int lane = 0; lane < 4; ++lane) assert(extract(vr, lane) == mod_sub(a[lane], b[lane], kFieldPrime));

        mul_mod_avx2(vr, va, vb);
        for (int lane = 0; lane < 4; ++lane) assert(extract(vr, lane) == mod_mul_k1(a[lane], b[lane]));
    }

    fleet::FleetState fs(8);
    std::vector<Secp256k1Point> ref_p(8);
    Secp256k1Point jump = secp256k1_multiply(BigInt(987654321));
    for (size_t i = 0; i < 8; ++i) {
        ref_p[i] = secp256k1_multiply(BigInt(500 + i * 97));
        for (int l = 0; l < 4; ++l) {
            fs.x[l][i] = ref_p[i].x.limbs[l];
            fs.y[l][i] = ref_p[i].y.limbs[l];
            fs.z[l][i] = (l == 0) ? 1 : 0;
        }
    }
    fleet::add_fleet_avx2(fs, 0, jump);
    fleet::add_fleet_avx2(fs, 4, jump);
    fleet::batch_normalize_fleet(fs);
    for (size_t i = 0; i < 8; ++i) {
        Secp256k1Point exp = secp256k1_add(ref_p[i], jump);
        for (int l = 0; l < 4; ++l) {
            assert(fs.x[l][i] == exp.x.limbs[l]);
            assert(fs.y[l][i] == exp.y.limbs[l]);
            assert(fs.z[l][i] == ((l == 0) ? 1ULL : 0ULL));
        }
    }
    std::cout << "  [+] AVX2 differential field & fleet checks: PASSED\n";
}
#endif

#if defined(__AVX512F__)
void test_avx512_differential() {
    std::cout << "[*] Testing AVX-512 SIMD Backend (differential vs scalar)...\n";
    using namespace bchaves::core::secp256k1_avx512;

    std::mt19937_64 rng(0xA5120003ULL);
    auto pool = edge_field_elements();
    for (int i = 0; i < 400; ++i) pool.push_back(random_field_element(rng));

    for (size_t idx = 0; idx + 7 < pool.size(); idx += 8) {
        BigInt a[8], b[8];
        fe_avx512 va, vb, vr;
        for (int lane = 0; lane < 8; ++lane) {
            a[lane] = pool[idx + lane];
            b[lane] = pool[(idx * 3 + lane * 17 + 1) % pool.size()];
        }
        for (int l = 0; l < 4; ++l) {
            va[l] = _mm512_set_epi64(a[7].limbs[l], a[6].limbs[l], a[5].limbs[l], a[4].limbs[l],
                                     a[3].limbs[l], a[2].limbs[l], a[1].limbs[l], a[0].limbs[l]);
            vb[l] = _mm512_set_epi64(b[7].limbs[l], b[6].limbs[l], b[5].limbs[l], b[4].limbs[l],
                                     b[3].limbs[l], b[2].limbs[l], b[1].limbs[l], b[0].limbs[l]);
        }

        auto extract = [&](const fe_avx512& v, int lane) {
            BigInt out;
            for (int l = 0; l < 4; ++l) {
                uint64_t tmp[8];
                _mm512_storeu_si512(tmp, v[l]);
                out.limbs[l] = tmp[lane];
            }
            return out;
        };

        add_mod_avx512(vr, va, vb);
        for (int lane = 0; lane < 8; ++lane) assert(extract(vr, lane) == mod_add(a[lane], b[lane], kFieldPrime));

        sub_mod_avx512(vr, va, vb);
        for (int lane = 0; lane < 8; ++lane) assert(extract(vr, lane) == mod_sub(a[lane], b[lane], kFieldPrime));

        mul_mod_avx512(vr, va, vb);
        for (int lane = 0; lane < 8; ++lane) assert(extract(vr, lane) == mod_mul_k1(a[lane], b[lane]));
    }

    fleet::FleetState fs(8);
    std::vector<Secp256k1Point> ref_p(8);
    Secp256k1Point jump = secp256k1_multiply(BigInt(222333444));
    for (size_t i = 0; i < 8; ++i) {
        ref_p[i] = secp256k1_multiply(BigInt(700 + i * 31));
        for (int l = 0; l < 4; ++l) {
            fs.x[l][i] = ref_p[i].x.limbs[l];
            fs.y[l][i] = ref_p[i].y.limbs[l];
            fs.z[l][i] = (l == 0) ? 1 : 0;
        }
    }
    fleet::add_fleet_avx512(fs, 0, jump);
    fleet::batch_normalize_fleet(fs);
    for (size_t i = 0; i < 8; ++i) {
        Secp256k1Point exp = secp256k1_add(ref_p[i], jump);
        for (int l = 0; l < 4; ++l) {
            assert(fs.x[l][i] == exp.x.limbs[l]);
            assert(fs.y[l][i] == exp.y.limbs[l]);
        }
    }
    std::cout << "  [+] AVX-512 differential field & fleet checks: PASSED\n";
}
#endif

#if defined(__aarch64__) && defined(__ARM_NEON)
void test_arm64_differential() {
    std::cout << "[*] Testing ARM64 NEON SIMD Backend (differential vs scalar)...\n";
    using namespace bchaves::core::secp256k1_arm64;

    std::mt19937_64 rng(0xAA640004ULL);
    auto pool = edge_field_elements();
    for (int i = 0; i < 200; ++i) pool.push_back(random_field_element(rng));

    for (size_t idx = 0; idx + 1 < pool.size(); idx += 2) {
        BigInt a[2] = {pool[idx], pool[idx + 1]};
        BigInt b[2] = {pool[(idx * 7 + 3) % pool.size()], pool[(idx * 13 + 5) % pool.size()]};
        fe_arm64 va, vb, vr;
        for (int l = 0; l < 4; ++l) {
            uint64_t la[2] = {a[0].limbs[l], a[1].limbs[l]};
            uint64_t lb[2] = {b[0].limbs[l], b[1].limbs[l]};
            va[l] = vld1q_u64(la);
            vb[l] = vld1q_u64(lb);
        }
        auto extract = [&](const fe_arm64& v, int lane) {
            BigInt out;
            for (int l = 0; l < 4; ++l) {
                uint64_t tmp[2];
                vst1q_u64(tmp, v[l]);
                out.limbs[l] = tmp[lane];
            }
            return out;
        };

        add_mod_arm64(vr, va, vb);
        assert(extract(vr, 0) == mod_add(a[0], b[0], kFieldPrime));
        assert(extract(vr, 1) == mod_add(a[1], b[1], kFieldPrime));

        sub_mod_arm64(vr, va, vb);
        assert(extract(vr, 0) == mod_sub(a[0], b[0], kFieldPrime));
        assert(extract(vr, 1) == mod_sub(a[1], b[1], kFieldPrime));

        mul_mod_arm64(vr, va, vb);
        assert(extract(vr, 0) == mod_mul_k1(a[0], b[0]));
        assert(extract(vr, 1) == mod_mul_k1(a[1], b[1]));
    }

    fleet::FleetState fs(4);
    std::vector<Secp256k1Point> ref_p(4);
    Secp256k1Point jump = secp256k1_multiply(BigInt(555666));
    for (size_t i = 0; i < 4; ++i) {
        ref_p[i] = secp256k1_multiply(BigInt(200 + i * 19));
        for (int l = 0; l < 4; ++l) {
            fs.x[l][i] = ref_p[i].x.limbs[l];
            fs.y[l][i] = ref_p[i].y.limbs[l];
            fs.z[l][i] = (l == 0) ? 1 : 0;
        }
    }
    fleet::add_fleet_arm64(fs, 0, jump);
    fleet::add_fleet_arm64(fs, 2, jump);
    fleet::batch_normalize_fleet(fs);
    for (size_t i = 0; i < 4; ++i) {
        Secp256k1Point exp = secp256k1_add(ref_p[i], jump);
        for (int l = 0; l < 4; ++l) {
            assert(fs.x[l][i] == exp.x.limbs[l]);
            assert(fs.y[l][i] == exp.y.limbs[l]);
        }
    }
    std::cout << "  [+] ARM64 differential field & fleet checks: PASSED\n";
}
#endif

} // namespace

int main() {
    std::cout << "=== Bchaves SIMD Differential Validation ===\n\n";
#if defined(__SSE4_1__)
    test_sse4_differential();
#endif
#if defined(__AVX2__)
    test_avx2_differential();
#endif
#if defined(__AVX512F__)
    test_avx512_differential();
#endif
#if defined(__aarch64__) && defined(__ARM_NEON)
    test_arm64_differential();
#endif
    {
        auto hw = bchaves::system::detect_hardware();
        bchaves::core::AdaptiveCuckooFilter f(128, hw);
        uint8_t batch[12 * 20];
        bool results[12]{};
        for (uint64_t i = 0; i < 6; ++i) {
            assert(f.insert(1000ULL + i * 7ULL));
        }
        for (uint64_t i = 0; i < 6; ++i) {
            bchaves::core::AdaptiveCuckooFilter::encode_u64(1000ULL + i * 7ULL, batch + i * 20);
            bchaves::core::AdaptiveCuckooFilter::encode_u64(999900ULL + i * 13ULL, batch + (6 + i) * 20);
        }
        f.lookup_batch(batch, results, 12);
        for (size_t i = 0; i < 6; ++i) assert(results[i]);
        std::cout << "[*] Testing AdaptiveCuckooFilter::encode_u64 batch lookup... PASSED\n";
    }
    std::cout << "\n[+] ALL COMPILED SIMD KERNELS VALIDATED AGAINST SCALAR\n";
    return 0;
}
