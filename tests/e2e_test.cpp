/*
 * Bchaves: End-to-End Search Engine Regression Suite
 *
 * Descrição: Valida busca determinística ponta a ponta nos motores
 *            address (sequential & hybrid compressed/uncompressed), bsgs e kangaroo.
 */
#include "core/bitcoin_format.hpp"
#include "core/secp256k1.hpp"
#include "engine/app.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#define REQUIRE(cond) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " << #cond << "\n"; \
        std::exit(1); \
    } \
} while (0)

using namespace bchaves::core;
using namespace bchaves::engine;
using namespace bchaves::system;

namespace {

struct CoutCapture {
    std::ostringstream buffer;
    std::streambuf* prev;
    CoutCapture() : prev(std::cout.rdbuf(buffer.rdbuf())) {}
    ~CoutCapture() { std::cout.rdbuf(prev); }
};

BigInt find_odd_y_key_in_range(uint64_t start, uint64_t end) {
    for (uint64_t k = start; k <= end; ++k) {
        BigInt candidate(k);
        Secp256k1Point pt = secp256k1_multiply(candidate);
        if (!pt.infinity && pt.y.is_odd()) {
            return candidate;
        }
    }
    REQUIRE(false && "no odd-y key found in test range");
    return BigInt(start);
}

std::filesystem::path write_temp_file(const std::string& name, const std::string& content) {
    auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream out(path, std::ios::trunc);
    REQUIRE(out.is_open());
    out << content << "\n";
    return path;
}

void test_address_sequential_e2e() {
    std::cout << "[*] E2E: address sequential (12-bit, multi-thread)...\n";
    BigInt priv(0x0B43ULL); // 2883 in [2048, 4095], offset mod 4 != 0
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_addr_seq.txt", info.address_compressed);
    AddressOptions opts;
    opts.target_path = target_file;
    opts.bits = 12;
    opts.threads = 4;
    opts.mode = SearchMode::sequential;
    opts.type = SearchType::compress;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_address(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_address_hybrid_uncompressed_odd_y_e2e() {
    std::cout << "[*] E2E: address hybrid uncompressed odd-Y + GLV (14-bit)...\n";
    BigInt priv = find_odd_y_key_in_range(8192 + 123, 16383);
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_addr_hyb.txt", info.address_uncompressed);
    AddressOptions opts;
    opts.target_path = target_file;
    opts.bits = 14;
    opts.threads = 2;
    opts.mode = SearchMode::hybrid;
    opts.type = SearchType::uncompress;
    opts.endomorphism = true;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_address(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_bsgs_e2e() {
    std::cout << "[*] E2E: bsgs (18-bit)...\n";
    BigInt priv(198765ULL); // in [131072, 262143]
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_bsgs.txt", info.pubkey_compressed_hex);
    BsgsOptions opts;
    opts.target_path = target_file;
    opts.bits = 18;
    opts.threads = 2;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_bsgs(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_kangaroo_e2e() {
    std::cout << "[*] E2E: kangaroo (28-bit, SIMD fleet + adaptive jump table)...\n";
    BigInt priv(190000000ULL); // in [2^27, 2^28 - 1]
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_kangaroo.txt", info.pubkey_compressed_hex);
    KangarooOptions opts;
    opts.target_path = target_file;
    opts.range = "bits:28";
    opts.threads = 1;
    opts.max_ram_mb = 64;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_kangaroo(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_address_hybrid_compressed_e2e() {
    std::cout << "[*] E2E: address hybrid compressed (14-bit, 2 threads)...\n";
    BigInt priv(9876ULL); // in [8192, 16383]
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_addr_hyb_comp.txt", info.address_compressed);
    AddressOptions opts;
    opts.target_path = target_file;
    opts.bits = 14;
    opts.threads = 2;
    opts.mode = SearchMode::hybrid;
    opts.type = SearchType::compress;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_address(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_kangaroo_multithread_30bit_e2e() {
    std::cout << "[*] E2E: kangaroo (30-bit, 2 threads, affine batching)...\n";
    BigInt priv(777654321ULL); // in [2^29, 2^30 - 1]
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_kangaroo_mt.txt", info.pubkey_compressed_hex);
    KangarooOptions opts;
    opts.target_path = target_file;
    opts.range = "bits:30";
    opts.threads = 2;
    opts.max_ram_mb = 64;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_kangaroo(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_address_hybrid_compressed_glv_both_parities_e2e() {
    std::cout << "[*] E2E: address hybrid compressed + GLV (even-Y & odd-Y)...\n";
    BigInt even_k, odd_k;
    for (uint64_t k = 9000; k < 16380; ++k) {
        auto pt = secp256k1_multiply(BigInt(k));
        if (!pt.infinity && !pt.y.is_odd() && even_k.is_zero()) even_k = BigInt(k);
        if (!pt.infinity && pt.y.is_odd() && odd_k.is_zero()) odd_k = BigInt(k);
        if (!even_k.is_zero() && !odd_k.is_zero()) break;
    }
    REQUIRE(!even_k.is_zero() && !odd_k.is_zero());

    for (const BigInt& priv : {even_k, odd_k}) {
        DerivedKeyInfo info{};
        REQUIRE(derive_key_info(priv, info));
        auto target_file = write_temp_file("bchaves_e2e_addr_comp_glv.txt", info.address_compressed);
        AddressOptions opts;
        opts.target_path = target_file;
        opts.bits = 14;
        opts.threads = 2;
        opts.mode = SearchMode::hybrid;
        opts.type = SearchType::compress;
        opts.endomorphism = true;
        opts.checkpoint_enabled = false;
        opts.benchmark = true;

        std::string captured;
        {
            CoutCapture cap;
            int rc = run_address(opts);
            captured = cap.buffer.str();
            REQUIRE(rc == 0);
        }
        std::filesystem::remove(target_file);
        REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    }
    std::cout << "  [+] PASSED\n";
}

void test_address_hybrid_multitarget_e2e() {
    std::cout << "[*] E2E: address hybrid multi-target (64-item lookup_batch)...\n";
    DerivedKeyInfo target1{}, target2{};
    REQUIRE(derive_key_info(BigInt(12345ULL), target1));
    REQUIRE(derive_key_info(BigInt(9876543210123ULL), target2)); // outside 14-bit range

    auto target_file = write_temp_file(
        "bchaves_e2e_addr_multi.txt",
        target1.address_compressed + "\n" + target2.address_compressed);
    AddressOptions opts;
    opts.target_path = target_file;
    opts.bits = 14;
    opts.threads = 2;
    opts.mode = SearchMode::hybrid;
    opts.type = SearchType::compress;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_address(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(target1.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_bsgs_multithread_affine_e2e() {
    std::cout << "[*] E2E: bsgs (20-bit, 4 threads, pure-affine giant steps)...\n";
    BigInt priv(812345ULL); // in [2^19, 2^20 - 1]
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_bsgs_mt.txt", info.pubkey_compressed_hex);
    BsgsOptions opts;
    opts.target_path = target_file;
    opts.bits = 20;
    opts.threads = 4;
    opts.max_ram_mb = 64;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_bsgs(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

void test_kangaroo_near_curve_order_e2e() {
    std::cout << "[*] E2E: kangaroo near kCurveOrder (add_dist_lazy wrap)...\n";
    const BigInt start = kCurveOrder - BigInt(1ULL << 22);
    const BigInt end = kCurveOrder - BigInt(1);
    const BigInt priv = kCurveOrder - BigInt(1234567ULL);
    DerivedKeyInfo info{};
    REQUIRE(derive_key_info(priv, info));

    auto target_file = write_temp_file("bchaves_e2e_kangaroo_wrap.txt", info.pubkey_compressed_hex);
    KangarooOptions opts;
    opts.target_path = target_file;
    opts.range = bigint_to_hex(start, 32) + ":" + bigint_to_hex(end, 32);
    opts.threads = 2;
    opts.max_ram_mb = 64;
    opts.checkpoint_enabled = false;
    opts.benchmark = true;

    std::string captured;
    {
        CoutCapture cap;
        int rc = run_kangaroo(opts);
        captured = cap.buffer.str();
        REQUIRE(rc == 0);
    }
    std::filesystem::remove(target_file);
    REQUIRE(captured.find(info.wif_compressed) != std::string::npos);
    std::cout << "  [+] PASSED\n";
}

} // namespace

int main() {
    std::cout << "=== Bchaves E2E Search Engine Suite ===\n\n";
    test_address_sequential_e2e();
    test_address_hybrid_uncompressed_odd_y_e2e();
    test_address_hybrid_compressed_e2e();
    test_address_hybrid_compressed_glv_both_parities_e2e();
    test_address_hybrid_multitarget_e2e();
    test_bsgs_e2e();
    test_bsgs_multithread_affine_e2e();
    test_kangaroo_e2e();
    test_kangaroo_multithread_30bit_e2e();
    test_kangaroo_near_curve_order_e2e();
    std::cout << "\n[+] ALL E2E ENGINE TESTS PASSED\n";
    return 0;
}
