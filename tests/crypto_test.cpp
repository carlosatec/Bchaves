/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Suite mínima de regressão para corretude criptográfica.
 *            Usa asserts reais contra vetores de teste conhecidos.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "core/secp256k1.hpp"
#include "core/base58.hpp"
#include "core/bitcoin_format.hpp"
#include "core/hash.hpp"
#include "core/hash_table.hpp"
#include "core/ripemd160.hpp"
#include "system/checkpoint.hpp"
#include "system/cli.hpp"
#include "system/hardware.hpp"
#include "system/targets.hpp"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace bchaves::core;

static int g_pass = 0;
static int g_fail = 0;

#define EXPECT(cond, msg) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << (msg) << "\n"; \
        ++g_fail; \
    } else { \
        ++g_pass; \
    } \
} while (0)

static std::vector<char*> make_argv(std::vector<std::string>& args) {
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (std::string& arg : args) {
        argv.push_back(arg.data());
    }
    return argv;
}

// ============================================================
// SHA-256: vetores de teste NIST
// ============================================================
static void test_sha256() {
    std::cout << "[*] test_sha256\n";

    // Vetor 1: SHA-256("") = e3b0c44298fc1c149afbf4c8996fb924...
    {
        auto h = sha256(nullptr, 0);
        const char* expected = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
        EXPECT(to_hex(std::vector<uint8_t>(h.begin(), h.end())) == expected,
               "SHA-256 empty string");
    }

    // Vetor 2: SHA-256("abc") = ba7816bf8f01cfea414140de5dae2223...
    {
        const uint8_t msg[] = {'a', 'b', 'c'};
        auto h = sha256(msg, 3);
        const char* expected = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        EXPECT(to_hex(std::vector<uint8_t>(h.begin(), h.end())) == expected,
               "SHA-256 'abc'");
    }
}

// ============================================================
// RIPEMD-160: vetores de teste padrão
// ============================================================
static void test_ripemd160() {
    std::cout << "[*] test_ripemd160\n";

    // RIPEMD-160("abc") = 8eb208f7e05d987a9b044a8e98c6b087f15a0bfc
    {
        const uint8_t msg[] = {'a', 'b', 'c'};
        auto h = ripemd160(msg, 3);
        const char* expected = "8eb208f7e05d987a9b044a8e98c6b087f15a0bfc";
        EXPECT(to_hex(std::vector<uint8_t>(h.begin(), h.end())) == expected,
               "RIPEMD-160 'abc'");
    }
}

// ============================================================
// Hash160: SHA-256 + RIPEMD-160 de pubkey comprimida conhecida
// ============================================================
static void test_hash160_pubkey() {
    std::cout << "[*] test_hash160_pubkey\n";

    // Chave privada = 1
    // Pubkey comprimida: 0279BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798
    // Hash160:          751e76e8199196d454941c45d1b3a323f1433bd6
    BigInt priv(1);
    Secp256k1Point pub = secp256k1_multiply(priv);
    EXPECT(!pub.infinity, "multiply(1) not infinity");

    uint8_t serialized[33];
    serialize_pubkey(pub, true, serialized);

    auto sha = sha256(serialized, 33);
    auto rmd = ripemd160(sha.data(), sha.size());
    const char* expected = "751e76e8199196d454941c45d1b3a323f1433bd6";
    EXPECT(to_hex(std::vector<uint8_t>(rmd.begin(), rmd.end())) == expected,
           "Hash160 of G (privkey=1)");
}

// ============================================================
// Scalar Multiplication: vetores conhecidos de secp256k1
// ============================================================
static void test_scalar_multiply() {
    std::cout << "[*] test_scalar_multiply\n";

    // G (privkey=1)
    {
        BigInt priv(1);
        Secp256k1Point pub = secp256k1_multiply(priv);
        EXPECT(!pub.infinity, "G not infinity");
        const char* gx = "79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798";
        EXPECT(bigint_to_hex(pub.x) == gx, "G.x matches");
    }

    // 2*G
    {
        BigInt priv(2);
        Secp256k1Point pub = secp256k1_multiply(priv);
        EXPECT(!pub.infinity, "2G not infinity");
        const char* expected_x = "c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5";
        EXPECT(bigint_to_hex(pub.x) == expected_x, "2G.x matches");
    }

    // 7*G
    {
        BigInt priv(7);
        Secp256k1Point pub = secp256k1_multiply(priv);
        EXPECT(!pub.infinity, "7G not infinity");
        const char* expected_x = "5cbdf0646e5db4eaa398f365f2ea7a0e3d419b7e0330e39ce92bddedcac4f9bc";
        EXPECT(bigint_to_hex(pub.x) == expected_x, "7G.x matches");
    }
}

// ============================================================
// Pubkey Serialization / Deserialization round-trip
// ============================================================
static void test_pubkey_serde() {
    std::cout << "[*] test_pubkey_serde\n";

    BigInt priv(42);
    Secp256k1Point original = secp256k1_multiply(priv);

    // Compressed round-trip
    {
        uint8_t buf[33];
        serialize_pubkey(original, true, buf);
        EXPECT(buf[0] == 0x02 || buf[0] == 0x03, "compressed prefix valid");
        Secp256k1Point recovered = deserialize_pubkey(buf, 33);
        EXPECT(!recovered.infinity, "compressed deserialized not infinity");
        EXPECT(recovered.x == original.x, "compressed round-trip x matches");
        EXPECT(recovered.y == original.y, "compressed round-trip y matches");
    }

    // Uncompressed round-trip
    {
        uint8_t buf[65];
        serialize_pubkey(original, false, buf);
        EXPECT(buf[0] == 0x04, "uncompressed prefix is 0x04");
        Secp256k1Point recovered = deserialize_pubkey(buf, 65);
        EXPECT(!recovered.infinity, "uncompressed deserialized not infinity");
        EXPECT(recovered.x == original.x, "uncompressed round-trip x matches");
        EXPECT(recovered.y == original.y, "uncompressed round-trip y matches");
    }
}

// ============================================================
// WIF: Base58Check com versão 0x80 e checksum
// ============================================================
static void test_wif() {
    std::cout << "[*] test_wif\n";

    // Privkey = 1
    // WIF compressed: KwDiBf89QgGbjEhKnhXJuH7LrciVrZi3qYjgd9M7rFU73sVHnoWn
    // WIF uncompressed: 5HpHagT65TZzG1PH3CSu63k8DbpvD8s5ip4nEB3kEsreAnchuDf
    BigInt priv(1);
    DerivedKeyInfo info;
    bool ok = derive_key_info(priv, info);
    EXPECT(ok, "derive_key_info(1) succeeds");
    EXPECT(info.wif_compressed == "KwDiBf89QgGbjEhKnhXJuH7LrciVrZi3qYjgd9M7rFU73sVHnoWn",
           "WIF compressed for privkey 1");
    EXPECT(info.wif_uncompressed == "5HpHagT65TZzG1PH3CSu63k8DbpvD8s5ip4nEB3kEsreAnchuDf",
           "WIF uncompressed for privkey 1");
}

// ============================================================
// Address: P2PKH do privkey 1
// ============================================================
static void test_address() {
    std::cout << "[*] test_address\n";

    // Privkey = 1 → compressed address = 1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH
    BigInt priv(1);
    DerivedKeyInfo info;
    bool ok = derive_key_info(priv, info);
    EXPECT(ok, "derive_key_info(1) for address");
    EXPECT(info.address_compressed == "1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH",
           "P2PKH compressed address for privkey 1");
}

// ============================================================
// BigInt Arithmetic: sanidade básica
// ============================================================
static void test_bigint_ops() {
    std::cout << "[*] test_bigint_ops\n";

    BigInt a(0xFFFFFFFFFFFFFFFFULL);
    BigInt b(1);
    BigInt c = a + b;
    EXPECT(c.limbs[0] == 0 && c.limbs[1] == 1, "BigInt carry propagation");

    BigInt d(100);
    BigInt e(42);
    BigInt f = d - e;
    EXPECT(f.limbs[0] == 58, "BigInt subtraction");

    BigInt g(1000);
    BigInt h(1000);
    EXPECT(g == h, "BigInt equality");
    EXPECT(!(g < h), "BigInt not less-than equal");

    BigInt i(999);
    EXPECT(i < g, "BigInt less-than");
}

// ============================================================
// GLV Decomposition: k1 + lambda*k2 ≡ k (mod n)
// ============================================================
static BigInt get_pseudo_random_scalar(uint32_t seed) {
    BigInt r;
    uint64_t state = seed;
    for (int i = 0; i < 4; ++i) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        uint64_t high = state;
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        uint64_t low = state;
        r.limbs[i] = (high ^ low);
    }
    return r % kCurveOrder;
}

static void test_curve_ops() {
    std::cout << "[*] test_curve_ops\n";

    BigInt one(1);
    Secp256k1Point G = secp256k1_multiply(one);
    Secp256k1Point twoG = secp256k1_multiply(BigInt(2));
    Secp256k1Point threeG = secp256k1_multiply(BigInt(3));

    Secp256k1Point add_g_g = secp256k1_add(G, G);
    EXPECT(add_g_g.x == twoG.x && add_g_g.y == twoG.y, "G + G == 2G");

    Secp256k1Point add_2g_g = secp256k1_add(twoG, G);
    EXPECT(add_2g_g.x == threeG.x && add_2g_g.y == threeG.y, "2G + G == 3G");

    Secp256k1Point add_g_2g = secp256k1_add(G, twoG);
    EXPECT(add_g_2g.x == threeG.x && add_g_2g.y == threeG.y, "G + 2G == 3G");

    Secp256k1Point inf;
    Secp256k1Point add_g_inf = secp256k1_add(G, inf);
    EXPECT(add_g_inf.x == G.x && add_g_inf.y == G.y && !add_g_inf.infinity, "G + inf == G");
    Secp256k1Point add_inf_g = secp256k1_add(inf, G);
    EXPECT(add_inf_g.x == G.x && add_inf_g.y == G.y && !add_inf_g.infinity, "inf + G == G");

    Secp256k1Point negG = G;
    negG.y = mod_sub(BigInt(0), G.y, kFieldPrime);
    Secp256k1Point add_g_negg = secp256k1_add(G, negG);
    EXPECT(add_g_negg.infinity, "G + (-G) == infinity");
}

static void test_endomorphism_relation() {
    std::cout << "[*] test_endomorphism_relation\n";

    BigInt one(1);
    Secp256k1Point G = secp256k1_multiply(one);
    
    Secp256k1Point phi_G = phi(G);
    Secp256k1Point lambda_G = secp256k1_multiply(kGLV_Lambda);
    EXPECT(phi_G.x == lambda_G.x && phi_G.y == lambda_G.y, "phi(G) == lambda * G");

    Secp256k1Point fiveG = secp256k1_multiply(BigInt(5));
    Secp256k1Point phi_fiveG = phi(fiveG);
    BigInt five_lambda = mod_mul(BigInt(5), kGLV_Lambda, kCurveOrder);
    Secp256k1Point expected = secp256k1_multiply(five_lambda);
    EXPECT(phi_fiveG.x == expected.x && phi_fiveG.y == expected.y, "phi(5G) == (5 * lambda) * G");
}

static void test_glv_decomposition() {
    std::cout << "[*] test_glv_decomposition\n";

    // Teste: multiplicar via GLV deve dar o mesmo resultado que multiplicar via escalar direto
    BigInt priv(123456789);
    Secp256k1Point p_direct = secp256k1_multiply(priv);
    Secp256k1Point p_glv = secp256k1_multiply_glv(priv);

    EXPECT(!p_direct.infinity, "direct multiply not infinity");
    EXPECT(!p_glv.infinity, "glv multiply not infinity");
    EXPECT(p_direct.x == p_glv.x, "GLV x matches direct x");
    EXPECT(p_direct.y == p_glv.y, "GLV y matches direct y");

    BigInt big;
    parse_big_int("DEADBEEFCAFEBABE1234567890ABCDEF", big);
    Secp256k1Point p2_direct = secp256k1_multiply(big);
    Secp256k1Point p2_glv = secp256k1_multiply_glv(big);
    EXPECT(p2_direct.x == p2_glv.x, "GLV large scalar x matches");
    EXPECT(p2_direct.y == p2_glv.y, "GLV large scalar y matches");

    bool all_bounds_ok = true;
    bool all_algebra_ok = true;
    for (int i = 0; i < 10000; ++i) {
        BigInt k = get_pseudo_random_scalar(i + 987654);
        BigInt k1, k2;
        bool k1_neg, k2_neg;
        decompose_glv(k, k1, k2, k1_neg, k2_neg);
        
        if (k1.limbs[2] != 0 || k1.limbs[3] != 0 || k2.limbs[2] != 0 || k2.limbs[3] != 0) {
            all_bounds_ok = false;
        }
        
        BigInt term2 = mod_mul(k2, kGLV_Lambda, kCurveOrder);
        BigInt lhs;
        if (k1_neg) {
            lhs = mod_sub(kCurveOrder, k1, kCurveOrder);
        } else {
            lhs = k1 % kCurveOrder;
        }
        
        if (k2_neg) {
            lhs = mod_sub(lhs, term2, kCurveOrder);
        } else {
            lhs = mod_add(lhs, term2, kCurveOrder);
        }
        
        if (lhs != (k % kCurveOrder)) {
            all_algebra_ok = false;
        }
    }
    EXPECT(all_bounds_ok, "All 10,000 decompositions are strictly bounded by 2^128");
    EXPECT(all_algebra_ok, "All 10,000 decompositions satisfy k1 + lambda*k2 == k (mod n)");

    bool all_mult_ok = true;
    for (int i = 0; i < 200; ++i) {
        BigInt k = get_pseudo_random_scalar(i + 12345);
        Secp256k1Point p1 = secp256k1_multiply(k);
        Secp256k1Point p2 = secp256k1_multiply_glv(k);
        if (p1.x != p2.x || p1.y != p2.y || p1.infinity != p2.infinity) {
            all_mult_ok = false;
        }
    }
    EXPECT(all_mult_ok, "GLV multiplication matches direct multiplication for 200 random scalars");
}

// ============================================================
// mul_small_in_place: validação contra operador *
// ============================================================
static void test_mul_small() {
    std::cout << "[*] test_mul_small\n";

    BigInt a;
    a.limbs[0] = 0xFFFFFFFFFFFFFFFFULL;
    a.limbs[1] = 0x1234;
    BigInt expected = a * BigInt(7);
    BigInt actual = a;
    mul_small_in_place(actual, 7);
    EXPECT(actual == expected, "mul_small_in_place matches operator*");
}

// ============================================================
// to_bytes32 / round-trip
// ============================================================
static void test_bytes32_roundtrip() {
    std::cout << "[*] test_bytes32_roundtrip\n";

    BigInt original;
    original.limbs[0] = 0xDEADBEEFCAFEBABEULL;
    original.limbs[1] = 0x1234567890ABCDEFULL;
    original.limbs[2] = 0xFEDCBA0987654321ULL;
    original.limbs[3] = 0x0011223344556677ULL;

    auto bytes = to_bytes32(original);

    // Reconstruct: to_bytes32 produces big-endian
    BigInt reconstructed;
    for (int i = 0; i < 4; ++i) {
        uint64_t limb = 0;
        for (int j = 0; j < 8; ++j) {
            limb |= static_cast<uint64_t>(bytes[31 - (i * 8 + j)]) << (j * 8);
        }
        reconstructed.limbs[i] = limb;
    }
    EXPECT(reconstructed == original, "to_bytes32 round-trip");
}

// ============================================================
// mod_add / mod_sub: aritmética modular básica
// ============================================================
static void test_mod_arithmetic() {
    std::cout << "[*] test_mod_arithmetic\n";

    {
        BigInt a = kFieldPrime;
        --a;
        BigInt b(1);
        BigInt sum = mod_add(a, b, kFieldPrime);
        EXPECT(sum.is_zero(), "mod_add wraps at field prime");
    }

    {
        BigInt diff = mod_sub(BigInt(0), BigInt(1), kFieldPrime);
        BigInt expected = kFieldPrime;
        --expected;
        EXPECT(diff == expected, "mod_sub underflow wraps with modulus");
    }

    {
        BigInt a;
        a.limbs[0] = 0xFFFFFFFFFFFFFFF0ULL;
        a.limbs[1] = 0x0123456789ABCDEFULL;
        a.limbs[2] = 0x0FEDCBA987654321ULL;
        a.limbs[3] = 0x0000000000000001ULL;

        BigInt b;
        b.limbs[0] = 0x1234567890ABCDEFULL;
        b.limbs[1] = 0x0000000000000010ULL;
        b.limbs[2] = 0;
        b.limbs[3] = 0;

        BigInt sum = mod_add(a, b, kFieldPrime);
        BigInt recovered = mod_sub(sum, b, kFieldPrime);
        EXPECT(recovered == a, "mod_add/mod_sub round-trip preserves operand");
    }
}

// ============================================================
// batch_normalize: normalização de pontos Jacobian
// ============================================================
static void test_batch_normalize() {
    std::cout << "[*] test_batch_normalize\n";

    constexpr size_t N = 8;
    PointJacobian jac[N];
    Secp256k1Point affine[N];

    BigInt priv(1);
    Secp256k1Point g = secp256k1_multiply(priv);
    PointJacobian cur = to_jacobian(g.x, g.y);

    for (size_t i = 0; i < N; ++i) {
        jac[i] = cur;
        cur = add_points_mixed(cur, g);
    }

    batch_normalize(jac, affine, N);

    // Verify each affine point matches direct computation
    for (size_t i = 0; i < N; ++i) {
        BigInt k(static_cast<uint64_t>(i + 1));
        Secp256k1Point expected = secp256k1_multiply(k);
        EXPECT(affine[i].x == expected.x, "batch_normalize x[" + std::to_string(i) + "]");
        EXPECT(affine[i].y == expected.y, "batch_normalize y[" + std::to_string(i) + "]");
    }
}

// ============================================================
// CLI: contratos básicos dos motores
// ============================================================
static void test_cli_contracts() {
    std::cout << "[*] test_cli_contracts\n";

    {
        bchaves::system::AddressOptions options;
        std::string error;
        std::vector<std::string> args = {"address", "targets.txt", "-b", "40", "-R", "backward"};
        auto argv = make_argv(args);
        EXPECT(!bchaves::system::parse_address_cli(static_cast<int>(argv.size()), argv.data(), options, error),
               "address rejects backward mode");
        EXPECT(error.find("backward/both") != std::string::npos,
               "address reports unsupported backward/both");
    }

    {
        bchaves::system::BsgsOptions options;
        std::string error;
        std::vector<std::string> args = {"bsgs", "pubkey.txt", "-b", "40", "-k", "2048"};
        auto argv = make_argv(args);
        EXPECT(bchaves::system::parse_bsgs_cli(static_cast<int>(argv.size()), argv.data(), options, error),
               "bsgs accepts explicit -k");
        EXPECT(options.table_k == 2048, "bsgs stores parsed -k");
    }

    {
        bchaves::system::KangarooOptions options;
        std::string error;
        std::vector<std::string> args = {"kangaroo", "target.txt", "-b", "0"};
        auto argv = make_argv(args);
        EXPECT(!bchaves::system::parse_kangaroo_cli(static_cast<int>(argv.size()), argv.data(), options, error),
               "kangaroo rejects bit range 0");
        EXPECT(error.find("1 e 256") != std::string::npos,
               "kangaroo reports bit range validation");
    }

    {
        bchaves::system::KangarooOptions options;
        std::string error;
        std::vector<std::string> args = {"kangaroo", "target.txt", "-b", "75", "--trap-dir", "traps-test", "-c", "kangaroo.ckp"};
        auto argv = make_argv(args);
        EXPECT(bchaves::system::parse_kangaroo_cli(static_cast<int>(argv.size()), argv.data(), options, error),
               "kangaroo accepts trap dir and checkpoint path");
        EXPECT(options.trap_dir.has_value() && options.trap_dir->string() == "traps-test",
               "kangaroo stores trap_dir");
        EXPECT(options.checkpoint_path.has_value() && options.checkpoint_path->string() == "kangaroo.ckp",
               "kangaroo stores checkpoint path");
    }
}

// ============================================================
// Checkpoint: round-trip do formato v6
// ============================================================
static void test_checkpoint_roundtrip() {
    std::cout << "[*] test_checkpoint_roundtrip\n";

    bchaves::system::CheckpointState state;
    state.algorithm = "kangaroo";
    state.threads = 2;
    state.batch_size = 8192; // validates batch_size > 1024 from AVX2/AVX-512 auto-tune
    state.progress_primary = 123456;
    state.progress_secondary = 75;
    state.range_start = to_bytes32(BigInt(11));
    state.range_end = to_bytes32(BigInt(99));
    state.worker_currents.push_back(to_bytes32(BigInt(1)));
    state.worker_currents.push_back(to_bytes32(BigInt(2)));
    state.worker_currents.push_back(to_bytes32(BigInt(3)));
    state.timestamp = 42;

    const std::filesystem::path temp = std::filesystem::temp_directory_path() / "bchaves_checkpoint_test.ckp";
    std::string error;
    EXPECT(bchaves::system::save_checkpoint(temp, state, error), "save checkpoint round-trip file");

    bchaves::system::CheckpointState loaded;
    error.clear();
    EXPECT(bchaves::system::load_checkpoint(temp, loaded, error), "load checkpoint round-trip file");
    EXPECT(loaded.algorithm == state.algorithm, "checkpoint algorithm round-trip");
    EXPECT(loaded.threads == state.threads, "checkpoint threads round-trip");
    EXPECT(loaded.batch_size == state.batch_size, "checkpoint batch round-trip");
    EXPECT(loaded.progress_primary == state.progress_primary, "checkpoint progress round-trip");
    EXPECT(loaded.progress_secondary == state.progress_secondary, "checkpoint secondary round-trip");
    EXPECT(loaded.worker_currents == state.worker_currents, "checkpoint worker payload round-trip");

    std::error_code ec;
    std::filesystem::remove(temp, ec);
}

// ============================================================
// Phase 16 Regressions: Bech32, Base58, TrapTable, GLV, RIPEMD160, BigInt
// ============================================================
static void test_phase16_regressions() {
    std::cout << "[*] test_phase16_regressions\n";

    // 1. Base58 single/double leading zeros
    {
        bool ok = false;
        auto dec1 = base58_decode("1", &ok);
        EXPECT(ok && dec1.size() == 1 && dec1[0] == 0x00u, "base58_decode('1') == {0x00}");
        EXPECT(base58_encode({0x00u}) == "1", "base58_encode({0x00}) == '1'");
        auto dec2 = base58_decode("11", &ok);
        EXPECT(ok && dec2.size() == 2 && dec2[0] == 0x00u && dec2[1] == 0x00u, "base58_decode('11') == {0,0}");
    }

    // 2. Decimal >= 32 chars in parse_big_int (previously misdetected as hex)
    {
        BigInt parsed, expected;
        const std::string dec40 = "1234567890123456789012345678901234567890";
        EXPECT(parse_big_int(dec40, parsed), "parse_big_int parses 40-digit decimal");
        EXPECT(parse_big_int("0x03A0C92075C0DBF3B8ACBC5F96CE3F0AD2", expected) && parsed == expected,
               "parse_big_int 40-digit decimal exact value");
    }

    // 3. GLV and standard multiply near kCurveOrder - 1, plus batch_mod_inv_k1 & from_jacobian (mod_inv_k1_chain)
    {
        const Secp256k1Point g = secp256k1_multiply(BigInt(1));
        const BigInt k = kCurveOrder - BigInt(1);
        const Secp256k1Point glv_pt = secp256k1_multiply_glv(k);
        const Secp256k1Point std_pt = secp256k1_multiply(k);
        const BigInt neg_gy = mod_sub(kFieldPrime, g.y, kFieldPrime);
        EXPECT(!glv_pt.infinity && glv_pt.x == g.x && glv_pt.y == neg_gy,
               "secp256k1_multiply_glv(N-1) == -G");
        EXPECT(!std_pt.infinity && std_pt.x == g.x && std_pt.y == neg_gy,
               "secp256k1_multiply(N-1) == -G");

        BigInt vals[3] = {BigInt(1), g.x, kFieldPrime - BigInt(1)};
        BigInt scratch[3];
        batch_mod_inv_k1(vals, 3, scratch);
        EXPECT(vals[0] == BigInt(1), "mod_inv(1) == 1");
        EXPECT(mod_mul_k1(g.x, vals[1]) == BigInt(1), "addition-chain mod_inv(Gx) * Gx == 1");
        EXPECT(vals[2] == kFieldPrime - BigInt(1), "addition-chain mod_inv(P-1) == P-1");
    }

    // 4. RIPEMD-160 multi-block >= 56 bytes and batch4/batch8 correctness + null-lane guard
    {
        const char* vec56 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        auto r56 = ripemd160(reinterpret_cast<const uint8_t*>(vec56), std::strlen(vec56));
        EXPECT(to_hex(std::vector<uint8_t>(r56.begin(), r56.end())) == "12a053384a9c0c88e405a06c27dcf49ada62eb2b",
               "RIPEMD-160 56-byte standard vector");

        uint8_t inputs[8][32];
        uint8_t out4[4][20];
        uint8_t out8[8][20];
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 32; ++j) inputs[i][j] = static_cast<uint8_t>((i * 31 + j * 7) & 0xFF);
        }
        const uint8_t* ptrs4[4] = {inputs[0], inputs[1], inputs[2], inputs[3]};
        uint8_t* optrs4[4] = {out4[0], out4[1], out4[2], out4[3]};
        ripemd160_batch4(ptrs4, 32, optrs4);

        const uint8_t* ptrs8[8] = {inputs[0], inputs[1], inputs[2], inputs[3],
                                   inputs[4], inputs[5], inputs[6], inputs[7]};
        uint8_t* optrs8[8] = {out8[0], out8[1], out8[2], out8[3],
                              out8[4], out8[5], out8[6], out8[7]};
        ripemd160_batch8(ptrs8, 32, optrs8);

        bool batch_ok = true;
        for (int i = 0; i < 8; ++i) {
            auto ref = ripemd160(inputs[i], 32);
            if (i < 4 && std::memcmp(out4[i], ref.data(), 20) != 0) batch_ok = false;
            if (std::memcmp(out8[i], ref.data(), 20) != 0) batch_ok = false;
        }
        EXPECT(batch_ok, "ripemd160_batch4 and ripemd160_batch8 match scalar on all 8 lanes");

        // Null lane must not crash or corrupt valid lanes
        uint8_t out_null[20]{};
        const uint8_t* partial8[8] = {inputs[0], nullptr, inputs[2], nullptr, inputs[4], inputs[5], nullptr, inputs[7]};
        uint8_t* opartial8[8] = {out8[0], nullptr, out8[2], nullptr, out8[4], out8[5], nullptr, out_null};
        ripemd160_batch8(partial8, 32, opartial8);
        auto ref7 = ripemd160(inputs[7], 32);
        EXPECT(std::memcmp(out_null, ref7.data(), 20) == 0, "ripemd160_batch8 safe with null lanes");
    }

    // 5. Bech32 validation and require_pubkeys_only in targets.cpp
    {
        auto res = bchaves::system::load_target_inline("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", false);
        EXPECT(res.entries.size() == 1 && res.warnings.empty(), "load_target_inline accepts valid Bech32 P2WPKH");
        if (res.entries.size() == 1) {
            EXPECT(to_hex(res.entries[0].payload) == "751e76e8199196d454941c45d1b3a323f1433bd6",
                   "Bech32 witness program exact match");
        }

        auto mixed = bchaves::system::load_target_inline("Bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t4", false);
        EXPECT(mixed.entries.empty() && !mixed.warnings.empty(), "load_target_inline rejects mixed-case Bech32");

        auto bad_cs = bchaves::system::load_target_inline("bc1qw508d6qejxtdg4y5r3zarvary0c5xw7kv8f3t5", false);
        EXPECT(bad_cs.entries.empty() && !bad_cs.warnings.empty(), "load_target_inline rejects corrupted Bech32 checksum");

        auto only_h160 = bchaves::system::load_target_inline("751e76e8199196d454941c45d1b3a323f1433bd6", true);
        EXPECT(only_h160.entries.empty() && !only_h160.warnings.empty(), "require_pubkeys_only rejects hash160");

        auto only_addr = bchaves::system::load_target_inline("1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH", true);
        EXPECT(only_addr.entries.empty() && !only_addr.warnings.empty(), "require_pubkeys_only rejects P2PKH address");

        auto only_pk = bchaves::system::load_target_inline(
            "0279BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798", true);
        EXPECT(only_pk.entries.size() == 1 && only_pk.warnings.empty(), "require_pubkeys_only accepts compressed pubkey");
    }

    // 6. TrapTable with 10,000 DP keys (16 trailing zero bits)
    {
        TrapTable table(32768);
        bool all_inserted = true;
        for (uint64_t i = 1; i <= 10000; ++i) {
            BigInt x(i * 0x12345ULL);
            x.limbs[0] &= ~0xFFFFULL; // force 16 trailing zeros
            x.limbs[1] = i;
            BigInt dist(i * 7ULL + 3ULL);
            if (!table.insert(x, (i & 1u) != 0, dist, (i & 2u) != 0)) {
                all_inserted = false;
                break;
            }
        }
        EXPECT(all_inserted, "TrapTable inserts 10k DP keys");
        bool all_found = true;
        for (uint64_t i = 1; i <= 10000; ++i) {
            BigInt x(i * 0x12345ULL);
            x.limbs[0] &= ~0xFFFFULL;
            x.limbs[1] = i;
            BigInt out_dist;
            bool out_wild = false;
            if (!table.lookup(x, (i & 1u) != 0, out_dist, out_wild) ||
                out_dist != BigInt(i * 7ULL + 3ULL) ||
                out_wild != ((i & 2u) != 0)) {
                all_found = false;
                break;
            }
        }
        EXPECT(all_found, "TrapTable retrieves all 10k DP keys accurately");
    }

    // 7. CLI --help succeeds cleanly & strict CLI integer parsing
    {
        bchaves::system::AddressOptions options;
        std::string error;
        std::vector<std::string> args = {"address", "--help"};
        auto argv = make_argv(args);
        EXPECT(bchaves::system::parse_address_cli(static_cast<int>(argv.size()), argv.data(), options, error) &&
               options.help, "address --help succeeds");

        std::vector<std::string> bad_neg = {"address", "targets.txt", "-b", "40", "-t", " -5"};
        auto argv_neg = make_argv(bad_neg);
        EXPECT(!bchaves::system::parse_address_cli(static_cast<int>(argv_neg.size()), argv_neg.data(), options, error),
               "CLI rejects leading-space negative thread count");

        std::vector<std::string> bad_ram = {"address", "targets.txt", "-b", "40", "--max-ram", ""};
        auto argv_ram = make_argv(bad_ram);
        EXPECT(!bchaves::system::parse_address_cli(static_cast<int>(argv_ram.size()), argv_ram.data(), options, error),
               "CLI rejects empty --max-ram");

        bchaves::system::KangarooOptions kopts;
        std::vector<std::string> bad_bits = {"kangaroo", "target.txt", "-r", "bits:64abc"};
        auto argv_bits = make_argv(bad_bits);
        EXPECT(!bchaves::system::parse_kangaroo_cli(static_cast<int>(argv_bits.size()), argv_bits.data(), kopts, error),
               "Kangaroo rejects trailing garbage in -r bits:64abc");
    }

    // 8. Sha256 multi-block (>= 56B), hash4 & hash8 (33B and 65B) + null lanes
    {
        const char* nist56 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        auto h56 = sha256(reinterpret_cast<const uint8_t*>(nist56), std::strlen(nist56));
        EXPECT(to_hex(std::vector<uint8_t>(h56.begin(), h56.end())) ==
               "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
               "SHA-256 56-byte NIST vector");

        uint8_t in65[8][65];
        uint8_t out4[4][32];
        uint8_t out8[8][32];
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 65; ++j) {
                in65[i][j] = static_cast<uint8_t>((i * 41 + j * 13 + 3) & 0xFF);
            }
        }
        in65[0][0] = 0x02; in65[1][0] = 0x03; in65[2][0] = 0x04; in65[3][0] = 0x02;

        const uint8_t* p4[4] = {in65[0], in65[1], in65[2], in65[3]};
        uint8_t* o4[4] = {out4[0], out4[1], out4[2], out4[3]};
        const uint8_t* p8[8] = {in65[0], in65[1], in65[2], in65[3], in65[4], in65[5], in65[6], in65[7]};
        uint8_t* o8[8] = {out8[0], out8[1], out8[2], out8[3], out8[4], out8[5], out8[6], out8[7]};

        for (std::size_t len : {std::size_t(33), std::size_t(65)}) {
            Sha256::hash4(p4, len, o4);
            Sha256::hash8(p8, len, o8);
            bool ok = true;
            for (int i = 0; i < 8; ++i) {
                auto ref = sha256(in65[i], len);
                if (i < 4 && std::memcmp(out4[i], ref.data(), 32) != 0) ok = false;
                if (std::memcmp(out8[i], ref.data(), 32) != 0) ok = false;
            }
            EXPECT(ok, (len == 33 ? "Sha256::hash4 and hash8 exact on 33-byte inputs"
                                  : "Sha256::hash4 and hash8 exact on 65-byte inputs"));
        }

        // Null-lane partial safety
        uint8_t lane7_out[32]{};
        const uint8_t* partial8[8] = {in65[0], nullptr, in65[2], nullptr, in65[4], in65[5], nullptr, in65[7]};
        uint8_t* opartial8[8] = {out8[0], nullptr, out8[2], nullptr, out8[4], out8[5], nullptr, lane7_out};
        Sha256::hash8(partial8, 33, opartial8);
        auto ref7 = sha256(in65[7], 33);
        EXPECT(std::memcmp(lane7_out, ref7.data(), 32) == 0, "Sha256::hash8 safe with null lanes");
    }

    // 9. RIPEMD-160 empty vector & non-32B batch fallback + Base58 edge cases
    {
        auto r0 = ripemd160(nullptr, 0);
        EXPECT(to_hex(std::vector<uint8_t>(r0.begin(), r0.end())) ==
               "9c1185a5c5e9fc54612808977ee8f548b2258d31",
               "RIPEMD-160 empty string standard vector");

        EXPECT(!is_base58_string(""), "is_base58_string rejects empty");
        EXPECT(!is_base58_string(std::string("\0", 1)), "is_base58_string rejects embedded NUL");
        EXPECT(!is_base58_string("1OIl0"), "is_base58_string rejects ambiguous chars");
        bool ok = true;
        auto dec_nul = base58_decode(std::string("\0", 1), &ok);
        EXPECT(!ok && dec_nul.empty(), "base58_decode rejects embedded NUL");
        const std::vector<uint8_t> mixed_b58 = {0x00u, 0x00u, 0x01u, 0xFFu};
        const std::string enc_mixed = base58_encode(mixed_b58);
        EXPECT(base58_decode(enc_mixed, &ok) == mixed_b58 && ok, "base58 round-trips mixed leading zeros");
    }

    // 10. 78-digit decimal parse_big_int & negative deserialize_pubkey & batch_normalize infinity edge cases
    {
        const BigInt nm1 = kCurveOrder - BigInt(1);
        const std::string dec78 = bigint_to_decimal(nm1);
        BigInt parsed_nm1;
        EXPECT(parse_big_int(dec78, parsed_nm1) && parsed_nm1 == nm1,
               "parse_big_int round-trips 77/78-digit decimal kCurveOrder - 1");

        EXPECT(deserialize_pubkey(nullptr, 33).infinity, "deserialize_pubkey rejects nullptr");
        uint8_t bad_prefix[33]{};
        bad_prefix[0] = 0x05u;
        bad_prefix[32] = 0x01u;
        EXPECT(deserialize_pubkey(bad_prefix, 33).infinity, "deserialize_pubkey rejects bad prefix");

        uint8_t bad_x[33]{};
        std::memset(bad_x, 0xFF, sizeof(bad_x));
        bad_x[0] = 0x02u;
        EXPECT(deserialize_pubkey(bad_x, 33).infinity, "deserialize_pubkey rejects x >= P");

        // batch_normalize with infinity points at index 0, middle, end
        const Secp256k1Point g = secp256k1_multiply(BigInt(1));
        PointJacobian pj[4] = {
            {0, 0, 0},
            to_jacobian(g.x, g.y),
            {0, 0, 0},
            to_jacobian(g.x, g.y)
        };
        Secp256k1Point out[4];
        batch_normalize(pj, out, 4);
        EXPECT(out[0].infinity && !out[1].infinity && out[1].x == g.x && out[2].infinity && !out[3].infinity,
               "batch_normalize preserves infinity at index 0 and middle");
    }
}

static void test_phase17_optimizations() {
    std::cout << "[*] test_phase17_optimizations\n";

    // 1. Hardware detection cache idempotency & ADX/unknown memory contract
    {
        const auto hw1 = bchaves::system::detect_hardware();
        const auto hw2 = bchaves::system::detect_hardware();
        EXPECT(hw1.num_cores >= 1u && hw1.num_cores == hw2.num_cores,
               "detect_hardware cores cached cleanly");
        EXPECT(hw1.num_physical_cores >= 1u && hw1.num_physical_cores == hw2.num_physical_cores,
               "detect_hardware physical cores cached cleanly");
        EXPECT(hw1.features == hw2.features, "detect_hardware CPU feature mask stable");
        EXPECT(hw1.ram_total == hw2.ram_total && hw2.ram_available > 0u,
               "detect_hardware keeps static total RAM and live available RAM");
        EXPECT(hw1.memory_gen == 0u || hw1.memory_gen >= 3u,
               "detect_hardware memory_gen is 0 when unknown or >= DDR3");
        EXPECT(hw1.memory_channels == 0u || hw1.memory_channels >= 1u,
               "detect_hardware memory_channels is 0 when unknown or >= 1");
    }

    // 2. Differential validation for mod_add_k1, mod_sub_k1, mod_mul_k1, mod_square_k1, batch_mod_inv_k1
    std::vector<BigInt> pool = {
        BigInt(0),
        BigInt(1),
        BigInt(2),
        BigInt(0x1000003D0ULL),
        BigInt(0x1000003D1ULL),
        BigInt(0xFFFFFFFFFFFFFFFFULL),
        kFieldPrime - BigInt(1),
        kFieldPrime - BigInt(2),
    };
    {
        BigInt edge1, edge2;
        edge1.limbs = {0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, 0ULL};
        edge2.limbs = {0ULL, 0xFFFFFFFFFFFFFFFFULL, 0ULL, 0xFFFFFFFFFFFFFFFFULL};
        pool.push_back(edge1);
        pool.push_back(edge2);
    }

    std::uint64_t rng_state = 0x1700BEEFCAFECAFEULL;
    auto next_u64 = [&]() -> std::uint64_t {
        rng_state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = rng_state;
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    };
    auto rand_fe = [&]() -> BigInt {
        BigInt v;
        do {
            for (int i = 0; i < 4; ++i) v.limbs[i] = next_u64();
        } while (v >= kFieldPrime);
        return v;
    };

    bool add_sub_ok = true;
    bool mul_sqr_ok = true;
    for (std::size_t i = 0; i < 10000; ++i) {
        const BigInt a = (i < pool.size()) ? pool[i] : rand_fe();
        const BigInt b = (i < pool.size()) ? pool[(i * 7 + 3) % pool.size()] : rand_fe();

        if (mod_add_k1(a, b) != mod_add(a, b, kFieldPrime)) add_sub_ok = false;
        if (mod_sub_k1(a, b) != mod_sub(a, b, kFieldPrime)) add_sub_ok = false;
        if (mod_mul_k1(a, b) != mod_mul(a, b, kFieldPrime)) mul_sqr_ok = false;
        if (mod_square_k1(a) != mod_mul(a, a, kFieldPrime)) mul_sqr_ok = false;
    }
    EXPECT(add_sub_ok, "mod_add_k1/mod_sub_k1 match reference over 10,000 random & edge inputs");
    EXPECT(mul_sqr_ok, "mod_mul_k1/mod_square_k1 (1-pass + BMI2/ADX) match reference over 10,000 inputs");

    // 3. Batch inversion roundtrip with zero entries preserved
    {
        BigInt vals[16];
        BigInt orig[16];
        BigInt scratch[16];
        for (int i = 0; i < 16; ++i) {
            orig[i] = (i == 0 || i == 7) ? BigInt(0) : rand_fe();
            vals[i] = orig[i];
        }
        batch_mod_inv_k1(vals, 16, scratch);
        bool inv_ok = vals[0].is_zero() && vals[7].is_zero();
        for (int i = 0; i < 16; ++i) {
            if (!orig[i].is_zero() && mod_mul_k1(orig[i], vals[i]) != BigInt(1)) {
                inv_ok = false;
            }
        }
        EXPECT(inv_ok, "batch_mod_inv_k1 preserves zeros and yields multiplicative inverses");
        const auto& binfo = secp256k1_backend_info();
        EXPECT(binfo.name != nullptr && std::strlen(binfo.name) > 0u,
               "secp256k1_backend_info reports valid backend name");
    }
}

// ============================================================
// Main
// ============================================================
int main() {
    std::cout << "=== Bchaves Crypto Regression Suite ===\n\n";

    test_sha256();
    test_ripemd160();
    test_hash160_pubkey();
    test_curve_ops();
    test_endomorphism_relation();
    test_scalar_multiply();
    test_pubkey_serde();
    test_wif();
    test_address();
    test_bigint_ops();
    test_glv_decomposition();
    test_mul_small();
    test_bytes32_roundtrip();
    test_mod_arithmetic();
    test_batch_normalize();
    test_cli_contracts();
    test_checkpoint_roundtrip();
    test_phase16_regressions();
    test_phase17_optimizations();

    std::cout << "\n=== Results: " << g_pass << " passed, " << g_fail << " failed ===\n";
    if (g_fail > 0) {
        std::cerr << "[!] SOME TESTS FAILED\n";
        return 1;
    }
    std::cout << "[+] ALL TESTS PASSED\n";
    return 0;
}
