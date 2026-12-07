/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Definições e interfaces para curvas elípticas Secp256k1 e BigInt.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace bchaves::core {

enum class Secp256k1BackendKind {
    auto_select = 0,
    portable,
    external,
};

struct BigInt {
    std::array<std::uint64_t, 4> limbs{};

    BigInt() = default;
    BigInt(std::uint64_t value);

    bool is_zero() const;
    bool is_odd() const;
    bool fits_u64() const;
    std::uint64_t to_u64() const;
    bool bit(std::size_t index) const;
};

bool operator==(const BigInt& lhs, const BigInt& rhs);
bool operator!=(const BigInt& lhs, const BigInt& rhs);
bool operator<(const BigInt& lhs, const BigInt& rhs);
bool operator>(const BigInt& lhs, const BigInt& rhs);
bool operator<=(const BigInt& lhs, const BigInt& rhs);
bool operator>=(const BigInt& lhs, const BigInt& rhs);

BigInt operator+(const BigInt& lhs, const BigInt& rhs);
BigInt operator-(const BigInt& lhs, const BigInt& rhs);
BigInt operator*(const BigInt& lhs, const BigInt& rhs);
BigInt operator%(const BigInt& lhs, const BigInt& rhs);
BigInt operator/(const BigInt& lhs, const BigInt& rhs);
BigInt operator<<(const BigInt& value, std::size_t shift);
BigInt operator>>(const BigInt& value, std::size_t shift);
BigInt& operator+=(BigInt& lhs, const BigInt& rhs);
// ============================================================
// Conversion Utilities
// ============================================================
inline BigInt bytes32_to_bigint(const std::uint8_t* bytes) {
    BigInt out;
    std::uint64_t raw[4];
    std::memcpy(raw, bytes, 32);
    out.limbs[3] = __builtin_bswap64(raw[0]);
    out.limbs[2] = __builtin_bswap64(raw[1]);
    out.limbs[1] = __builtin_bswap64(raw[2]);
    out.limbs[0] = __builtin_bswap64(raw[3]);
    return out;
}

inline BigInt bytes32_to_bigint(const std::array<std::uint8_t, 32>& bytes) {
    return bytes32_to_bigint(bytes.data());
}

inline std::array<std::uint8_t, 32> to_bytes32(const BigInt& val) {
    std::array<std::uint8_t, 32> out;
    std::uint64_t raw[4];
    raw[0] = __builtin_bswap64(val.limbs[3]);
    raw[1] = __builtin_bswap64(val.limbs[2]);
    raw[2] = __builtin_bswap64(val.limbs[1]);
    raw[3] = __builtin_bswap64(val.limbs[0]);
    std::memcpy(out.data(), raw, 32);
    return out;
}
BigInt& operator-=(BigInt& lhs, const BigInt& rhs);
BigInt& operator++(BigInt& value);
BigInt& operator--(BigInt& value);

struct Secp256k1Point {
    BigInt x{};
    BigInt y{};
    bool infinity = true;
};

struct PointJacobian {
    BigInt x{};
    BigInt y{};
    BigInt z{};
};

struct Secp256k1BackendInfo {
    const char* name = "portable";
    bool optimized = false;
    bool external = false;
};

extern const BigInt kFieldPrime;
extern const BigInt kCurveOrder;
extern const BigInt kGLV_Beta;
extern const BigInt kGLV_Beta2;
extern const BigInt kGLV_Lambda;
extern const BigInt kGLV_Lambda2;

bool parse_big_int(const std::string& text, BigInt& out);
const BigInt& secp256k1_curve_order();
bool is_valid_private_key(const BigInt& value);
bool bigint_to_u64(const BigInt& value, std::uint64_t& out);
std::string bigint_to_hex(const BigInt& value, std::size_t width_bytes = 32);
std::string bigint_to_decimal(const BigInt& value);
bool select_secp256k1_backend(Secp256k1BackendKind backend, std::string& error);
Secp256k1BackendKind active_secp256k1_backend();
const Secp256k1BackendInfo& secp256k1_backend_info();

Secp256k1Point secp256k1_multiply(const BigInt& scalar);
std::size_t serialize_pubkey(const Secp256k1Point& point, bool compressed, std::uint8_t* out);
Secp256k1Point deserialize_pubkey(const std::uint8_t* data, std::size_t length);

Secp256k1Point secp256k1_add(const Secp256k1Point& a, const Secp256k1Point& b);
Secp256k1Point secp256k1_multiply_glv(const BigInt& scalar);
Secp256k1Point phi(const Secp256k1Point& p);
void decompose_glv(const BigInt& k, BigInt& k1, BigInt& k2, bool& k1_neg, bool& k2_neg);

// Performance / Batching API
PointJacobian to_jacobian(const BigInt& x, const BigInt& y);
Secp256k1Point from_jacobian(const PointJacobian& p);
PointJacobian double_point(const PointJacobian& p);
PointJacobian add_points(const PointJacobian& p1, const PointJacobian& p2);
PointJacobian add_points_mixed(const PointJacobian& p1, const Secp256k1Point& p2);
void batch_normalize(PointJacobian* points, Secp256k1Point* outputs, std::size_t count);
void batch_mod_inv_k1(BigInt* values, size_t count, BigInt* scratch);

// Aritmética Modular e Utilitários Exportados
BigInt mod_add(const BigInt& a, const BigInt& b, const BigInt& p);
BigInt mod_sub(const BigInt& a, const BigInt& b, const BigInt& p);
BigInt mod_mul(const BigInt& a, const BigInt& b, const BigInt& p);
BigInt mod_mul_k1(const BigInt& a, const BigInt& b);
BigInt mod_square_k1(const BigInt& a);

// Fast field addition/subtraction modulo P = 2^256 - 0x1000003D1 (assumes a, b < P).
inline BigInt mod_add_k1(const BigInt& a, const BigInt& b) {
    constexpr std::uint64_t kC = 0x1000003D1ULL;
    BigInt out;
    unsigned __int128 sum = static_cast<unsigned __int128>(a.limbs[0]) + b.limbs[0];
    out.limbs[0] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + a.limbs[1] + b.limbs[1];
    out.limbs[1] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + a.limbs[2] + b.limbs[2];
    out.limbs[2] = static_cast<std::uint64_t>(sum);
    sum = (sum >> 64u) + a.limbs[3] + b.limbs[3];
    out.limbs[3] = static_cast<std::uint64_t>(sum);
    const std::uint64_t carry = static_cast<std::uint64_t>(sum >> 64u);

    const bool ge_p =
        (out.limbs[3] == 0xFFFFFFFFFFFFFFFFULL && out.limbs[2] == 0xFFFFFFFFFFFFFFFFULL &&
         out.limbs[1] == 0xFFFFFFFFFFFFFFFFULL && out.limbs[0] >= 0xFFFFFFFEFFFFFC2FULL);
    if (carry != 0 || ge_p) {
        unsigned __int128 adj = static_cast<unsigned __int128>(out.limbs[0]) + kC;
        out.limbs[0] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + out.limbs[1];
        out.limbs[1] = static_cast<std::uint64_t>(adj);
        adj = (adj >> 64u) + out.limbs[2];
        out.limbs[2] = static_cast<std::uint64_t>(adj);
        out.limbs[3] += static_cast<std::uint64_t>(adj >> 64u);
    }
    return out;
}

inline BigInt mod_sub_k1(const BigInt& a, const BigInt& b) {
    constexpr std::uint64_t kC = 0x1000003D1ULL;
    BigInt out;
    std::uint64_t borrow = 0;
    for (int i = 0; i < 4; ++i) {
        const std::uint64_t ai = a.limbs[i];
        const std::uint64_t bi = b.limbs[i];
        const std::uint64_t d1 = ai - bi;
        const std::uint64_t b1 = (ai < bi) ? 1ULL : 0ULL;
        const std::uint64_t d2 = d1 - borrow;
        const std::uint64_t b2 = (d1 < borrow) ? 1ULL : 0ULL;
        out.limbs[i] = d2;
        borrow = b1 | b2;
    }
    if (borrow != 0) {
        std::uint64_t b_limb = (out.limbs[0] < kC) ? 1ULL : 0ULL;
        out.limbs[0] -= kC;
        for (int i = 1; i < 4 && b_limb != 0; ++i) {
            const std::uint64_t prev = out.limbs[i];
            out.limbs[i] = prev - b_limb;
            b_limb = (prev < b_limb) ? 1ULL : 0ULL;
        }
    }
    return out;
}
bool mul_small_in_place(BigInt& value, std::uint32_t multiplier);
std::string to_hex(const std::vector<std::uint8_t>& data);

}  // namespace bchaves::core

