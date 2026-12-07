/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Implementação de curvas elípticas Secp256k1 com otimização GLV.
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "core/secp256k1.hpp"
#include "system/hardware.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace bchaves::core {

namespace {

void mul_wide_256(const BigInt& a, const BigInt& b, std::uint64_t out[8]) {
    // Implementação C++ otimizada usando __int128 para performance portátil.
    // Realiza multiplicação 256x256 -> 512 com propagação de carry.
    // Fallback/Implementação C++ (sempre inclusa para validação ou outras archs)
    for (std::size_t i = 0; i < 8; ++i) out[i] = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        unsigned __int128 carry = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            const unsigned __int128 cur =
                static_cast<unsigned __int128>(a.limbs[i]) * b.limbs[j] + out[i + j] + carry;
            out[i + j] = static_cast<std::uint64_t>(cur);
            carry = cur >> 64u;
        }
        for (std::size_t k = i + 4; carry != 0 && k < 8; ++k) {
            const unsigned __int128 cur = static_cast<unsigned __int128>(out[k]) + carry;
            out[k] = static_cast<std::uint64_t>(cur);
            carry = cur >> 64u;
        }
    }
}

int compare_5_to_4(const std::array<std::uint64_t, 5>& lhs, const BigInt& rhs) {
    if (lhs[4] != 0) return 1;
    for (int i = 3; i >= 0; --i) {
        if (lhs[static_cast<std::size_t>(i)] != rhs.limbs[static_cast<std::size_t>(i)]) {
            return lhs[static_cast<std::size_t>(i)] < rhs.limbs[static_cast<std::size_t>(i)] ? -1 : 1;
        }
    }
    return 0;
}

void sub_5_by_4(std::array<std::uint64_t, 5>& lhs, const BigInt& rhs) {
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const unsigned __int128 left = lhs[i];
        const unsigned __int128 right = static_cast<unsigned __int128>(rhs.limbs[i]) + borrow;
        if (left >= right) {
            lhs[i] = static_cast<std::uint64_t>(left - right);
            borrow = 0;
        } else {
            lhs[i] = static_cast<std::uint64_t>((static_cast<unsigned __int128>(1) << 64u) + left - right);
            borrow = 1;
        }
    }
    if (borrow != 0) {
        lhs[4] -= borrow;
    }
}

inline std::uint64_t sub_borrow_u64(std::uint64_t lhs, std::uint64_t rhs, std::uint64_t borrow_in, std::uint64_t& borrow_out) {
    const std::uint64_t diff = lhs - rhs;
    const std::uint64_t borrow1 = lhs < rhs ? 1ULL : 0ULL;
    const std::uint64_t out = diff - borrow_in;
    const std::uint64_t borrow2 = diff < borrow_in ? 1ULL : 0ULL;
    borrow_out = (borrow1 | borrow2);
    return out;
}

inline void write_big_endian_32(const BigInt& value, std::uint8_t* out) {
    const std::uint64_t limb3 = __builtin_bswap64(value.limbs[3]);
    const std::uint64_t limb2 = __builtin_bswap64(value.limbs[2]);
    const std::uint64_t limb1 = __builtin_bswap64(value.limbs[1]);
    const std::uint64_t limb0 = __builtin_bswap64(value.limbs[0]);
    std::memcpy(out, &limb3, sizeof(limb3));
    std::memcpy(out + 8, &limb2, sizeof(limb2));
    std::memcpy(out + 16, &limb1, sizeof(limb1));
    std::memcpy(out + 24, &limb0, sizeof(limb0));
}

BigInt reduce_wide_mod(const std::uint64_t wide[8], const BigInt& mod) {
    std::array<std::uint64_t, 5> rem{};
    for (int bit = 511; bit >= 0; --bit) {
        std::uint64_t carry = 0;
        for (std::size_t limb = 0; limb < rem.size(); ++limb) {
            const std::uint64_t next_carry = rem[limb] >> 63u;
            rem[limb] = (rem[limb] << 1u) | carry;
            carry = next_carry;
        }
        const std::size_t word = static_cast<std::size_t>(bit / 64);
        const std::size_t shift = static_cast<std::size_t>(bit % 64);
        rem[0] |= (wide[word] >> shift) & 1ULL;

        if (compare_5_to_4(rem, mod) >= 0) {
            sub_5_by_4(rem, mod);
        }
    }

    BigInt out;
    for (std::size_t i = 0; i < 4; ++i) out.limbs[i] = rem[i];
    return out;
}

BigInt add_mod_exact(const BigInt& a, const BigInt& b, const BigInt& mod) {
    BigInt out;
    unsigned __int128 acc = static_cast<unsigned __int128>(a.limbs[0]) + b.limbs[0];
    out.limbs[0] = static_cast<std::uint64_t>(acc);
    std::uint64_t carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(a.limbs[1]) + b.limbs[1] + carry;
    out.limbs[1] = static_cast<std::uint64_t>(acc);
    carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(a.limbs[2]) + b.limbs[2] + carry;
    out.limbs[2] = static_cast<std::uint64_t>(acc);
    carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(a.limbs[3]) + b.limbs[3] + carry;
    out.limbs[3] = static_cast<std::uint64_t>(acc);
    carry = static_cast<std::uint64_t>(acc >> 64u);

    if (carry != 0 || out >= mod) {
        std::uint64_t borrow = 0;
        out.limbs[0] = sub_borrow_u64(out.limbs[0], mod.limbs[0], 0, borrow);
        out.limbs[1] = sub_borrow_u64(out.limbs[1], mod.limbs[1], borrow, borrow);
        out.limbs[2] = sub_borrow_u64(out.limbs[2], mod.limbs[2], borrow, borrow);
        out.limbs[3] = sub_borrow_u64(out.limbs[3], mod.limbs[3], borrow, borrow);
    }
    return out;
}

BigInt sub_mod_exact(const BigInt& a, const BigInt& b, const BigInt& mod) {
    BigInt out;
    std::uint64_t borrow = 0;
    out.limbs[0] = sub_borrow_u64(a.limbs[0], b.limbs[0], 0, borrow);
    out.limbs[1] = sub_borrow_u64(a.limbs[1], b.limbs[1], borrow, borrow);
    out.limbs[2] = sub_borrow_u64(a.limbs[2], b.limbs[2], borrow, borrow);
    out.limbs[3] = sub_borrow_u64(a.limbs[3], b.limbs[3], borrow, borrow);
    if (borrow == 0) return out;

    unsigned __int128 acc = static_cast<unsigned __int128>(out.limbs[0]) + mod.limbs[0];
    out.limbs[0] = static_cast<std::uint64_t>(acc);
    std::uint64_t carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(out.limbs[1]) + mod.limbs[1] + carry;
    out.limbs[1] = static_cast<std::uint64_t>(acc);
    carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(out.limbs[2]) + mod.limbs[2] + carry;
    out.limbs[2] = static_cast<std::uint64_t>(acc);
    carry = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(out.limbs[3]) + mod.limbs[3] + carry;
    out.limbs[3] = static_cast<std::uint64_t>(acc);
    return out;
}

}  // namespace

// BigInt methods
BigInt::BigInt(std::uint64_t value) {
    limbs[0] = value;
}

bool BigInt::is_zero() const {
    return limbs[0] == 0 && limbs[1] == 0 && limbs[2] == 0 && limbs[3] == 0;
}

bool BigInt::is_odd() const {
    return (limbs[0] & 1) != 0;
}

bool BigInt::fits_u64() const {
    return limbs[1] == 0 && limbs[2] == 0 && limbs[3] == 0;
}

std::uint64_t BigInt::to_u64() const {
    return limbs[0];
}

bool BigInt::bit(std::size_t index) const {
    std::size_t limb = index / 64;
    std::size_t offset = index % 64;
    if (limb >= limbs.size()) return false;
    return (limbs[limb] >> offset) & 1;
}

// Operators
bool operator==(const BigInt& lhs, const BigInt& rhs) {
    return lhs.limbs == rhs.limbs;
}

bool operator!=(const BigInt& lhs, const BigInt& rhs) {
    return !(lhs == rhs);
}

bool operator<(const BigInt& lhs, const BigInt& rhs) {
    for (std::size_t i = lhs.limbs.size(); i-- > 0;) {
        if (lhs.limbs[i] != rhs.limbs[i]) return lhs.limbs[i] < rhs.limbs[i];
    }
    return false;
}

bool operator>(const BigInt& lhs, const BigInt& rhs) {
    return rhs < lhs;
}

bool operator<=(const BigInt& lhs, const BigInt& rhs) {
    return !(rhs < lhs);
}

bool operator>=(const BigInt& lhs, const BigInt& rhs) {
    return !(lhs < rhs);
}

BigInt operator+(const BigInt& lhs, const BigInt& rhs) {
    BigInt out;
    unsigned __int128 carry = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        carry += (unsigned __int128)lhs.limbs[i] + rhs.limbs[i];
        out.limbs[i] = (std::uint64_t)carry;
        carry >>= 64;
    }
    return out;
}

BigInt operator-(const BigInt& lhs, const BigInt& rhs) {
    BigInt out;
    __int128 borrow = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        borrow = (__int128)lhs.limbs[i] - rhs.limbs[i] - (borrow < 0 ? 1 : 0);
        out.limbs[i] = (std::uint64_t)borrow;
    }
    return out;
}

BigInt operator<<(const BigInt& value, std::size_t shift) {
    if (shift >= 256) return {};
    BigInt out;
    std::size_t limb_shift = shift / 64;
    std::size_t bit_shift = shift % 64;
    for (std::size_t i = 3; i >= limb_shift; --i) {
        out.limbs[i] = value.limbs[i - limb_shift] << bit_shift;
        if (bit_shift && i > limb_shift) {
            out.limbs[i] |= value.limbs[i - limb_shift - 1] >> (64 - bit_shift);
        }
        if (i == 0) break;
    }
    return out;
}

BigInt operator>>(const BigInt& value, std::size_t shift) {
    if (shift >= 256) return {};
    BigInt out;
    std::size_t limb_shift = shift / 64;
    std::size_t bit_shift = shift % 64;
    for (std::size_t i = 0; i < 4 - limb_shift; ++i) {
        out.limbs[i] = value.limbs[i + limb_shift] >> bit_shift;
        if (bit_shift && i + 1 < 4 - limb_shift) {
            out.limbs[i] |= value.limbs[i + limb_shift + 1] << (64 - bit_shift);
        }
    }
    return out;
}

BigInt& operator+=(BigInt& lhs, const BigInt& rhs) {
    unsigned __int128 carry = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        carry += (unsigned __int128)lhs.limbs[i] + rhs.limbs[i];
        lhs.limbs[i] = (std::uint64_t)carry;
        carry >>= 64;
    }
    return lhs;
}

BigInt& operator-=(BigInt& lhs, const BigInt& rhs) {
    __int128 borrow = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        __int128 diff = (__int128)lhs.limbs[i] - rhs.limbs[i] - borrow;
        lhs.limbs[i] = (std::uint64_t)diff;
        borrow = diff < 0 ? 1 : 0;
    }
    return lhs;
}

BigInt& operator++(BigInt& value) {
    unsigned __int128 carry = 1;
    for (std::size_t i = 0; i < 4 && carry; ++i) {
        carry += (unsigned __int128)value.limbs[i];
        value.limbs[i] = (std::uint64_t)carry;
        carry >>= 64;
    }
    return value;
}

BigInt& operator--(BigInt& value) {
    value -= BigInt(1);
    return value;
}

// BigInt Multiplication
BigInt operator*(const BigInt& lhs, const BigInt& rhs) {
    std::uint64_t wide[8]{};
    mul_wide_256(lhs, rhs, wide);
    BigInt out;
    for (std::size_t i = 0; i < 4; ++i) out.limbs[i] = wide[i];
    return out;
}

BigInt operator%(const BigInt& lhs, const BigInt& rhs) {
    if (rhs.is_zero()) return {};
    if (lhs < rhs) return lhs;
    BigInt rem = lhs;
    BigInt d = rhs;
    int shift = 0;
    while (!(d.limbs[3] & 0x8000000000000000ULL) && (d << 1) <= rem) {
        d = (d << 1);
        ++shift;
    }
    for (int i = 0; i <= shift; ++i) {
        if (rem >= d) rem -= d;
        d = (d >> 1);
    }
    return rem;
}

BigInt operator/(const BigInt& lhs, const BigInt& rhs) {
    if (rhs.is_zero()) return {};
    BigInt quote;
    BigInt rem = lhs;
    BigInt d = rhs;
    int shift = 0;
    while (!(d.limbs[3] & 0x8000000000000000ULL) && (d << 1) <= rem) {
        d = (d << 1);
        ++shift;
    }
    for (int i = 0; i <= shift; ++i) {
        if (rem >= d) {
            rem -= d;
            const int bit_pos = shift - i;
            quote.limbs[static_cast<std::size_t>(bit_pos / 64)] |= (1ULL << (bit_pos % 64));
        }
        d = (d >> 1);
    }
    return quote;
}

bool mul_small_in_place(BigInt& value, std::uint32_t multiplier) {
    unsigned __int128 carry = 0;
    for (std::size_t i = 0; i < value.limbs.size(); ++i) {
        const unsigned __int128 prod =
            static_cast<unsigned __int128>(value.limbs[i]) * multiplier + carry;
        value.limbs[i] = static_cast<std::uint64_t>(prod);
        carry = prod >> 64u;
    }
    return carry != 0;
}

BigInt mod_add(const BigInt& a, const BigInt& b, const BigInt& p) {
    return add_mod_exact(a, b, p);
}

BigInt mod_sub(const BigInt& a, const BigInt& b, const BigInt& p) {
    return sub_mod_exact(a, b, p);
}

// Single-pass 256-bit Crandall reduction for P = 2^256 - 0x1000003D1 (2^32 + 977)
inline void reduce_p256_64_inline(std::uint64_t* res, const std::uint64_t* wide) {
    constexpr std::uint64_t kC = 0x1000003D1ULL;
    unsigned __int128 acc = static_cast<unsigned __int128>(wide[4]) * kC + wide[0];
    const std::uint64_t r0 = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + static_cast<unsigned __int128>(wide[5]) * kC + wide[1];
    const std::uint64_t r1 = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + static_cast<unsigned __int128>(wide[6]) * kC + wide[2];
    const std::uint64_t r2 = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + static_cast<unsigned __int128>(wide[7]) * kC + wide[3];
    const std::uint64_t r3 = static_cast<std::uint64_t>(acc);
    const std::uint64_t h = static_cast<std::uint64_t>(acc >> 64u);

    acc = static_cast<unsigned __int128>(h) * kC + r0;
    res[0] = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + r1;
    res[1] = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + r2;
    res[2] = static_cast<std::uint64_t>(acc);
    acc = (acc >> 64u) + r3;
    res[3] = static_cast<std::uint64_t>(acc);

    const std::uint64_t c = static_cast<std::uint64_t>(acc >> 64u);
    if (c) {
        acc = static_cast<unsigned __int128>(c) * kC + res[0];
        res[0] = static_cast<std::uint64_t>(acc);
        acc = (acc >> 64u) + res[1];
        res[1] = static_cast<std::uint64_t>(acc);
        acc = (acc >> 64u) + res[2];
        res[2] = static_cast<std::uint64_t>(acc);
        res[3] += static_cast<std::uint64_t>(acc >> 64u);
    }
}

void reduce_p256_64(std::uint64_t* res, const std::uint64_t* wide) {
    reduce_p256_64_inline(res, wide);
}

inline void mul_wide_256_k1_portable(const BigInt& a, const BigInt& b, std::uint64_t wide[8]) {
    const unsigned __int128 p00 = static_cast<unsigned __int128>(a.limbs[0]) * b.limbs[0];
    wide[0] = static_cast<std::uint64_t>(p00);
    const unsigned __int128 p01 = static_cast<unsigned __int128>(a.limbs[0]) * b.limbs[1] + (p00 >> 64u);
    wide[1] = static_cast<std::uint64_t>(p01);
    const unsigned __int128 p02 = static_cast<unsigned __int128>(a.limbs[0]) * b.limbs[2] + (p01 >> 64u);
    wide[2] = static_cast<std::uint64_t>(p02);
    const unsigned __int128 p03 = static_cast<unsigned __int128>(a.limbs[0]) * b.limbs[3] + (p02 >> 64u);
    wide[3] = static_cast<std::uint64_t>(p03);
    wide[4] = static_cast<std::uint64_t>(p03 >> 64u);

    const unsigned __int128 p10 = static_cast<unsigned __int128>(a.limbs[1]) * b.limbs[0] + wide[1];
    wide[1] = static_cast<std::uint64_t>(p10);
    const unsigned __int128 p11 = static_cast<unsigned __int128>(a.limbs[1]) * b.limbs[1] + wide[2] + (p10 >> 64u);
    wide[2] = static_cast<std::uint64_t>(p11);
    const unsigned __int128 p12 = static_cast<unsigned __int128>(a.limbs[1]) * b.limbs[2] + wide[3] + (p11 >> 64u);
    wide[3] = static_cast<std::uint64_t>(p12);
    const unsigned __int128 p13 = static_cast<unsigned __int128>(a.limbs[1]) * b.limbs[3] + wide[4] + (p12 >> 64u);
    wide[4] = static_cast<std::uint64_t>(p13);
    wide[5] = static_cast<std::uint64_t>(p13 >> 64u);

    const unsigned __int128 p20 = static_cast<unsigned __int128>(a.limbs[2]) * b.limbs[0] + wide[2];
    wide[2] = static_cast<std::uint64_t>(p20);
    const unsigned __int128 p21 = static_cast<unsigned __int128>(a.limbs[2]) * b.limbs[1] + wide[3] + (p20 >> 64u);
    wide[3] = static_cast<std::uint64_t>(p21);
    const unsigned __int128 p22 = static_cast<unsigned __int128>(a.limbs[2]) * b.limbs[2] + wide[4] + (p21 >> 64u);
    wide[4] = static_cast<std::uint64_t>(p22);
    const unsigned __int128 p23 = static_cast<unsigned __int128>(a.limbs[2]) * b.limbs[3] + wide[5] + (p22 >> 64u);
    wide[5] = static_cast<std::uint64_t>(p23);
    wide[6] = static_cast<std::uint64_t>(p23 >> 64u);

    const unsigned __int128 p30 = static_cast<unsigned __int128>(a.limbs[3]) * b.limbs[0] + wide[3];
    wide[3] = static_cast<std::uint64_t>(p30);
    const unsigned __int128 p31 = static_cast<unsigned __int128>(a.limbs[3]) * b.limbs[1] + wide[4] + (p30 >> 64u);
    wide[4] = static_cast<std::uint64_t>(p31);
    const unsigned __int128 p32 = static_cast<unsigned __int128>(a.limbs[3]) * b.limbs[2] + wide[5] + (p31 >> 64u);
    wide[5] = static_cast<std::uint64_t>(p32);
    const unsigned __int128 p33 = static_cast<unsigned __int128>(a.limbs[3]) * b.limbs[3] + wide[6] + (p32 >> 64u);
    wide[6] = static_cast<std::uint64_t>(p33);
    wide[7] = static_cast<std::uint64_t>(p33 >> 64u);
}

inline void sqr_wide_256_k1_portable(const BigInt& a, std::uint64_t wide[8]) {
    wide[0] = 0;
    unsigned __int128 prod = static_cast<unsigned __int128>(a.limbs[0]) * a.limbs[1];
    wide[1] = static_cast<std::uint64_t>(prod);
    unsigned __int128 carry = prod >> 64u;

    prod = static_cast<unsigned __int128>(a.limbs[0]) * a.limbs[2] + carry;
    wide[2] = static_cast<std::uint64_t>(prod);
    carry = prod >> 64u;

    prod = static_cast<unsigned __int128>(a.limbs[0]) * a.limbs[3] + carry;
    wide[3] = static_cast<std::uint64_t>(prod);
    wide[4] = static_cast<std::uint64_t>(prod >> 64u);

    prod = static_cast<unsigned __int128>(a.limbs[1]) * a.limbs[2] + wide[3];
    wide[3] = static_cast<std::uint64_t>(prod);
    carry = prod >> 64u;

    prod = static_cast<unsigned __int128>(a.limbs[1]) * a.limbs[3] + wide[4] + carry;
    wide[4] = static_cast<std::uint64_t>(prod);
    wide[5] = static_cast<std::uint64_t>(prod >> 64u);

    prod = static_cast<unsigned __int128>(a.limbs[2]) * a.limbs[3] + wide[5];
    wide[5] = static_cast<std::uint64_t>(prod);
    wide[6] = static_cast<std::uint64_t>(prod >> 64u);

    std::uint64_t shift_carry = 0;
    for (int i = 1; i < 7; ++i) {
        const std::uint64_t value = wide[i];
        wide[i] = (value << 1u) | shift_carry;
        shift_carry = value >> 63u;
    }
    wide[7] = shift_carry;

    unsigned __int128 p = static_cast<unsigned __int128>(a.limbs[0]) * a.limbs[0];
    unsigned __int128 c = static_cast<unsigned __int128>(wide[0]) + static_cast<std::uint64_t>(p);
    wide[0] = static_cast<std::uint64_t>(c);
    c >>= 64;
    c += static_cast<unsigned __int128>(wide[1]) + (p >> 64);
    wide[1] = static_cast<std::uint64_t>(c);
    c >>= 64;

    p = static_cast<unsigned __int128>(a.limbs[1]) * a.limbs[1];
    c += static_cast<unsigned __int128>(wide[2]) + static_cast<std::uint64_t>(p);
    wide[2] = static_cast<std::uint64_t>(c);
    c >>= 64;
    c += static_cast<unsigned __int128>(wide[3]) + (p >> 64);
    wide[3] = static_cast<std::uint64_t>(c);
    c >>= 64;

    p = static_cast<unsigned __int128>(a.limbs[2]) * a.limbs[2];
    c += static_cast<unsigned __int128>(wide[4]) + static_cast<std::uint64_t>(p);
    wide[4] = static_cast<std::uint64_t>(c);
    c >>= 64;
    c += static_cast<unsigned __int128>(wide[5]) + (p >> 64);
    wide[5] = static_cast<std::uint64_t>(c);
    c >>= 64;

    p = static_cast<unsigned __int128>(a.limbs[3]) * a.limbs[3];
    c += static_cast<unsigned __int128>(wide[6]) + static_cast<std::uint64_t>(p);
    wide[6] = static_cast<std::uint64_t>(c);
    c >>= 64;
    c += static_cast<unsigned __int128>(wide[7]) + (p >> 64);
    wide[7] = static_cast<std::uint64_t>(c);
}

inline BigInt mod_mul_k1_portable(const BigInt& a, const BigInt& b) {
    std::uint64_t wide[8];
    mul_wide_256_k1_portable(a, b, wide);
    BigInt out;
    reduce_p256_64_inline(out.limbs.data(), wide);
    for (int i = 0; i < 2; ++i) {
        if (out >= kFieldPrime) out -= kFieldPrime;
    }
    return out;
}

inline BigInt mod_square_k1_portable(const BigInt& a) {
    std::uint64_t wide[8];
    sqr_wide_256_k1_portable(a, wide);
    BigInt out;
    reduce_p256_64_inline(out.limbs.data(), wide);
    for (int i = 0; i < 2; ++i) {
        if (out >= kFieldPrime) out -= kFieldPrime;
    }
    return out;
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#if defined(__BMI2__) && defined(__ADX__)
#define BCHAVES_BMI2_ADX_FN inline
#else
#define BCHAVES_BMI2_ADX_FN __attribute__((target("bmi2,adx"))) inline
#endif

BCHAVES_BMI2_ADX_FN void mul_wide_256_k1_bmi2_adx(
    const BigInt& a, const BigInt& b, std::uint64_t wide[8]) {
    const std::uint64_t* ap = a.limbs.data();
    const std::uint64_t* bp = b.limbs.data();
    std::uint64_t* rp = wide;
    std::uint64_t t0, t1, t2, t3, t4, lo, hi;
    __asm__ __volatile__(
        // Row 0: rdx = a[0]
        "movq   0(%[ap]), %%rdx\n\t"
        "mulx   0(%[bp]), %[t0], %[hi]\n\t"
        "movq   %[t0], 0(%[rp])\n\t"
        "mulx   8(%[bp]), %[t1], %[t2]\n\t"
        "addq   %[hi], %[t1]\n\t"
        "mulx   16(%[bp]), %[lo], %[t3]\n\t"
        "adcq   %[lo], %[t2]\n\t"
        "mulx   24(%[bp]), %[lo], %[t4]\n\t"
        "adcq   %[lo], %[t3]\n\t"
        "adcq   $0, %[t4]\n\t"
        // Row 1: rdx = a[1] -> accum into (t1, t2, t3, t4, t0=0)
        "xorl   %k[t0], %k[t0]\n\t"
        "movq   8(%[ap]), %%rdx\n\t"
        "mulx   0(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t1]\n\t"
        "adoxq  %[hi], %[t2]\n\t"
        "movq   %[t1], 8(%[rp])\n\t"
        "mulx   8(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t2]\n\t"
        "adoxq  %[hi], %[t3]\n\t"
        "mulx   16(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t3]\n\t"
        "adoxq  %[hi], %[t4]\n\t"
        "mulx   24(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t4]\n\t"
        "adoxq  %[hi], %[t0]\n\t"
        "movl   $0, %k[lo]\n\t"
        "adcxq  %[lo], %[t0]\n\t"
        // Row 2: rdx = a[2] -> accum into (t2, t3, t4, t0, t1=0)
        "xorl   %k[t1], %k[t1]\n\t"
        "movq   16(%[ap]), %%rdx\n\t"
        "mulx   0(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t2]\n\t"
        "adoxq  %[hi], %[t3]\n\t"
        "movq   %[t2], 16(%[rp])\n\t"
        "mulx   8(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t3]\n\t"
        "adoxq  %[hi], %[t4]\n\t"
        "mulx   16(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t4]\n\t"
        "adoxq  %[hi], %[t0]\n\t"
        "mulx   24(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t0]\n\t"
        "adoxq  %[hi], %[t1]\n\t"
        "movl   $0, %k[lo]\n\t"
        "adcxq  %[lo], %[t1]\n\t"
        // Row 3: rdx = a[3] -> accum into (t3, t4, t0, t1, t2=0)
        "xorl   %k[t2], %k[t2]\n\t"
        "movq   24(%[ap]), %%rdx\n\t"
        "mulx   0(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t3]\n\t"
        "adoxq  %[hi], %[t4]\n\t"
        "movq   %[t3], 24(%[rp])\n\t"
        "mulx   8(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t4]\n\t"
        "adoxq  %[hi], %[t0]\n\t"
        "mulx   16(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t0]\n\t"
        "adoxq  %[hi], %[t1]\n\t"
        "mulx   24(%[bp]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t1]\n\t"
        "adoxq  %[hi], %[t2]\n\t"
        "movl   $0, %k[lo]\n\t"
        "adcxq  %[lo], %[t2]\n\t"
        "movq   %[t4], 32(%[rp])\n\t"
        "movq   %[t0], 40(%[rp])\n\t"
        "movq   %[t1], 48(%[rp])\n\t"
        "movq   %[t2], 56(%[rp])\n\t"
        : [t0] "=&r"(t0), [t1] "=&r"(t1), [t2] "=&r"(t2), [t3] "=&r"(t3),
          [t4] "=&r"(t4), [lo] "=&r"(lo), [hi] "=&r"(hi),
          "=m"(*reinterpret_cast<std::uint64_t(*)[8]>(rp))
        : [ap] "r"(ap), [bp] "r"(bp), [rp] "r"(rp)
        : "rdx", "cc", "memory");
}

BCHAVES_BMI2_ADX_FN void sqr_wide_256_k1_bmi2_adx(const BigInt& a, std::uint64_t wide[8]) {
    const std::uint64_t* ap = a.limbs.data();
    std::uint64_t* rp = wide;
    std::uint64_t t1, t2, t3, t4, t5, t6, t7, lo, hi;
    __asm__ __volatile__(
        "xorl   %k[t7], %k[t7]\n\t"
        // a[0] * a[1..3]
        "movq   0(%[ap]), %%rdx\n\t"
        "mulx   8(%[ap]), %[t1], %[t2]\n\t"
        "mulx   16(%[ap]), %[lo], %[t3]\n\t"
        "addq   %[lo], %[t2]\n\t"
        "mulx   24(%[ap]), %[lo], %[t4]\n\t"
        "adcq   %[lo], %[t3]\n\t"
        "adcq   $0, %[t4]\n\t"
        // a[1] * a[2..3] -> accum into (t3, t4, t5=0) using dual carry
        "xorl   %k[t5], %k[t5]\n\t"
        "movq   8(%[ap]), %%rdx\n\t"
        "mulx   16(%[ap]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t3]\n\t"
        "adoxq  %[hi], %[t4]\n\t"
        "mulx   24(%[ap]), %[lo], %[hi]\n\t"
        "adcxq  %[lo], %[t4]\n\t"
        "adoxq  %[hi], %[t5]\n\t"
        "adcxq  %[t7], %[t5]\n\t"
        // a[2] * a[3] -> accum into (t5, t6)
        "movq   16(%[ap]), %%rdx\n\t"
        "mulx   24(%[ap]), %[lo], %[t6]\n\t"
        "addq   %[lo], %[t5]\n\t"
        "adcq   $0, %[t6]\n\t"
        // Double off-diagonals (t1..t6) into (t7:t6..t1)
        "addq   %[t1], %[t1]\n\t"
        "adcq   %[t2], %[t2]\n\t"
        "adcq   %[t3], %[t3]\n\t"
        "adcq   %[t4], %[t4]\n\t"
        "adcq   %[t5], %[t5]\n\t"
        "adcq   %[t6], %[t6]\n\t"
        "adcq   $0, %[t7]\n\t"
        // Add diagonal squares a[i]^2
        "movq   0(%[ap]), %%rdx\n\t"
        "mulx   %%rdx, %[lo], %[hi]\n\t"
        "movq   %[lo], 0(%[rp])\n\t"
        "addq   %[hi], %[t1]\n\t"
        "movq   %[t1], 8(%[rp])\n\t"
        "movq   8(%[ap]), %%rdx\n\t"
        "mulx   %%rdx, %[lo], %[hi]\n\t"
        "adcq   %[lo], %[t2]\n\t"
        "movq   %[t2], 16(%[rp])\n\t"
        "adcq   %[hi], %[t3]\n\t"
        "movq   %[t3], 24(%[rp])\n\t"
        "movq   16(%[ap]), %%rdx\n\t"
        "mulx   %%rdx, %[lo], %[hi]\n\t"
        "adcq   %[lo], %[t4]\n\t"
        "movq   %[t4], 32(%[rp])\n\t"
        "adcq   %[hi], %[t5]\n\t"
        "movq   %[t5], 40(%[rp])\n\t"
        "movq   24(%[ap]), %%rdx\n\t"
        "mulx   %%rdx, %[lo], %[hi]\n\t"
        "adcq   %[lo], %[t6]\n\t"
        "movq   %[t6], 48(%[rp])\n\t"
        "adcq   %[hi], %[t7]\n\t"
        "movq   %[t7], 56(%[rp])\n\t"
        : [t1] "=&r"(t1), [t2] "=&r"(t2), [t3] "=&r"(t3), [t4] "=&r"(t4),
          [t5] "=&r"(t5), [t6] "=&r"(t6), [t7] "=&r"(t7), [lo] "=&r"(lo),
          [hi] "=&r"(hi), "=m"(*reinterpret_cast<std::uint64_t(*)[8]>(rp))
        : [ap] "r"(ap), [rp] "r"(rp)
        : "rdx", "cc", "memory");
}

BCHAVES_BMI2_ADX_FN BigInt mod_mul_k1_bmi2_adx(const BigInt& a, const BigInt& b) {
    std::uint64_t wide[8];
    mul_wide_256_k1_bmi2_adx(a, b, wide);
    BigInt out;
    reduce_p256_64_inline(out.limbs.data(), wide);
    for (int i = 0; i < 2; ++i) {
        if (out >= kFieldPrime) out -= kFieldPrime;
    }
    return out;
}

BCHAVES_BMI2_ADX_FN BigInt mod_square_k1_bmi2_adx(const BigInt& a) {
    std::uint64_t wide[8];
    sqr_wide_256_k1_bmi2_adx(a, wide);
    BigInt out;
    reduce_p256_64_inline(out.limbs.data(), wide);
    for (int i = 0; i < 2; ++i) {
        if (out >= kFieldPrime) out -= kFieldPrime;
    }
    return out;
}
#endif

BigInt mod_mul_k1(const BigInt& a, const BigInt& b) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && defined(__BMI2__) && defined(__ADX__)
    return mod_mul_k1_bmi2_adx(a, b);
#else
    return mod_mul_k1_portable(a, b);
#endif
}

BigInt mod_square_k1(const BigInt& a) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && defined(__BMI2__) && defined(__ADX__)
    return mod_square_k1_bmi2_adx(a);
#else
    return mod_square_k1_portable(a);
#endif
}

// Optimized mod_mul
BigInt mod_mul(const BigInt& a, const BigInt& b, const BigInt& p) {
    std::uint64_t wide[8]{};
    mul_wide_256(a, b, wide);
    return reduce_wide_mod(wide, p);
}

// to_bytes32 is now inline in secp256k1.hpp

static BigInt parse_hex(const char* text) {
    BigInt out;
    parse_big_int(text, out);
    return out;
}

const BigInt kFieldPrime = parse_hex("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFC2F");
const BigInt kCurveOrder = parse_hex("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141");
const BigInt kGeneratorX = parse_hex("79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798");
const BigInt kGeneratorY = parse_hex("483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8");

// GLV Constants
const BigInt kGLV_Beta = parse_hex("7AE96A2B657C07106E64479EAC3434E99CF0497512F58995C1396C28719501EE");
const BigInt kGLV_Beta2 = parse_hex("851695D49A83F8EF919BB86153CBCB16630FB68AED0A766A3EC693D68E6AFA40");
const BigInt kGLV_Lambda = parse_hex("5363AD4CC05C30E0A5261C028812645A122E22EA20816678DF02967C1B23BD72");
const BigInt kGLV_Lambda2 = parse_hex("AC9C52B33FA3CF1F5AD9E3FD77ED9BA4A880B9FC8EC739C2E0CFC810B51283CE");

std::string to_hex(const std::vector<std::uint8_t>& data) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (auto b : data) {
        out.push_back(kDigits[(b >> 4) & 0xf]);
        out.push_back(kDigits[b & 0xf]);
    }
    return out;
}

BigInt mod_pow_k1(BigInt base, BigInt exponent) {
    BigInt result(1);
    while (!exponent.is_zero()) {
        if (exponent.is_odd()) {
            result = mod_mul_k1(result, base);
        }
        exponent = exponent >> 1;
        if (!exponent.is_zero()) {
            base = mod_square_k1(base);
        }
    }
    return result;
}

bool is_point_on_curve(const BigInt& x, const BigInt& y) {
    if (x >= kFieldPrime || y >= kFieldPrime) {
        return false;
    }
    const BigInt lhs = mod_square_k1(y);
    const BigInt rhs = mod_add_k1(mod_mul_k1(mod_square_k1(x), x), BigInt(7));
    return lhs == rhs;
}

template <BigInt (*MulFn)(const BigInt&, const BigInt&), BigInt (*SqrFn)(const BigInt&)>
static inline BigInt mod_inv_k1_chain_impl(const BigInt& a) {
    auto sq_mul = [](const BigInt& base, int squarings, const BigInt& mul_val) {
        BigInt r = base;
        for (int i = 0; i < squarings; ++i) r = SqrFn(r);
        return MulFn(r, mul_val);
    };
    const BigInt x2 = sq_mul(a, 1, a);
    const BigInt x3 = sq_mul(x2, 1, a);
    const BigInt x6 = sq_mul(x3, 3, x3);
    const BigInt x9 = sq_mul(x6, 3, x3);
    const BigInt x11 = sq_mul(x9, 2, x2);
    const BigInt x22 = sq_mul(x11, 11, x11);
    const BigInt x44 = sq_mul(x22, 22, x22);
    const BigInt x88 = sq_mul(x44, 44, x44);
    const BigInt x176 = sq_mul(x88, 88, x88);
    const BigInt x220 = sq_mul(x176, 44, x44);
    const BigInt x223 = sq_mul(x220, 3, x3);
    BigInt t = sq_mul(x223, 23, x22);
    t = sq_mul(t, 5, a);
    t = sq_mul(t, 3, x2);
    return sq_mul(t, 2, a);
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !(defined(__BMI2__) && defined(__ADX__))
[[gnu::noinline]] __attribute__((target("bmi2,adx")))
static BigInt mod_inv_k1_chain_bmi2_adx(const BigInt& a) {
    return mod_inv_k1_chain_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx>(a);
}
#endif

static BigInt mod_inv_k1_chain(const BigInt& a) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && defined(__BMI2__) && defined(__ADX__)
    return mod_inv_k1_chain_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx>(a);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    using InvFn = BigInt (*)(const BigInt&);
    static std::once_flag once;
    static InvFn chosen = nullptr;
    std::call_once(once, []() {
        const auto& hw = bchaves::system::detect_hardware();
        const std::uint32_t need = bchaves::system::cpu_bmi2 | bchaves::system::cpu_adx;
        chosen = ((hw.features & need) == need)
                     ? &mod_inv_k1_chain_bmi2_adx
                     : &mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>;
    });
    return chosen(a);
#else
    return mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>(a);
#endif
}

// Modular Inversion using Extended Euclidean Algorithm
BigInt mod_inv(const BigInt& a, const BigInt& p) {
    if (a.is_zero()) return BigInt(0);
    if (p == kFieldPrime) {
        return mod_inv_k1_chain(a);
    }

    BigInt exponent = p - BigInt(2);
    BigInt result(1);
    BigInt base = a % p;
    while (!exponent.is_zero()) {
        if (exponent.is_odd()) {
            result = mod_mul(result, base, p);
        }
        exponent = exponent >> 1;
        if (!exponent.is_zero()) {
            base = mod_mul(base, base, p);
        }
    }
    return result;
}

PointJacobian to_jacobian(const BigInt& x, const BigInt& y) {
    return {x, y, 1};
}

Secp256k1Point from_jacobian(const PointJacobian& p) {
    if (p.z.is_zero()) return {0, 0, true};
    BigInt z_inv = mod_inv(p.z, kFieldPrime);
    BigInt z_inv2 = mod_square_k1(z_inv);
    BigInt z_inv3 = mod_mul_k1(z_inv2, z_inv);
    return {mod_mul_k1(p.x, z_inv2), mod_mul_k1(p.y, z_inv3), false};
}

PointJacobian double_point(const PointJacobian& p) {
    if (p.z.is_zero()) return p;
    const BigInt x2 = mod_square_k1(p.x);
    const BigInt m = mod_add_k1(x2, mod_add_k1(x2, x2));
    const BigInt y2 = mod_square_k1(p.y);
    const BigInt xy2 = mod_mul_k1(p.x, y2);
    const BigInt xy2_2 = mod_add_k1(xy2, xy2);
    const BigInt s = mod_add_k1(xy2_2, xy2_2);
    const BigInt s2 = mod_add_k1(s, s);
    const BigInt x_res = mod_sub_k1(mod_square_k1(m), s2);
    const BigInt y4 = mod_square_k1(y2);
    const BigInt y4_2 = mod_add_k1(y4, y4);
    const BigInt y4_4 = mod_add_k1(y4_2, y4_2);
    const BigInt y4_8 = mod_add_k1(y4_4, y4_4);
    const BigInt y_res = mod_sub_k1(mod_mul_k1(m, mod_sub_k1(s, x_res)), y4_8);
    const BigInt yz = mod_mul_k1(p.y, p.z);
    const BigInt z_res = mod_add_k1(yz, yz);
    return {x_res, y_res, z_res};
}

PointJacobian add_points(const PointJacobian& p1, const PointJacobian& p2) {
    if (p1.z.is_zero()) return p2;
    if (p2.z.is_zero()) return p1;
    BigInt z1_2 = mod_square_k1(p1.z);
    BigInt z2_2 = mod_square_k1(p2.z);
    BigInt u1 = mod_mul_k1(p1.x, z2_2);
    BigInt u2 = mod_mul_k1(p2.x, z1_2);
    BigInt s1 = mod_mul_k1(p1.y, mod_mul_k1(p2.z, z2_2));
    BigInt s2 = mod_mul_k1(p2.y, mod_mul_k1(p1.z, z1_2));
    if (u1 == u2) return (s1 == s2) ? double_point(p1) : PointJacobian{0, 0, 0};
    BigInt h = mod_sub_k1(u2, u1);
    BigInt r = mod_sub_k1(s2, s1);
    BigInt h2 = mod_square_k1(h);
    BigInt h3 = mod_mul_k1(h, h2);
    BigInt v = mod_mul_k1(u1, h2);
    BigInt x_res = mod_sub_k1(mod_sub_k1(mod_square_k1(r), h3), mod_add_k1(v, v));
    BigInt y_res = mod_sub_k1(mod_mul_k1(r, mod_sub_k1(v, x_res)), mod_mul_k1(s1, h3));
    BigInt z_res = mod_mul_k1(mod_mul_k1(p1.z, p2.z), h);
    return {x_res, y_res, z_res};
}

PointJacobian add_points_mixed(const PointJacobian& p1, const Secp256k1Point& p2) {
    if (p2.infinity) return p1;
    if (p1.z.is_zero()) return to_jacobian(p2.x, p2.y);
    BigInt z1_2 = mod_square_k1(p1.z);
    BigInt u2 = mod_mul_k1(p2.x, z1_2);
    BigInt s2 = mod_mul_k1(p2.y, mod_mul_k1(p1.z, z1_2));
    if (p1.x == u2) return (p1.y == s2) ? double_point(p1) : PointJacobian{0, 0, 0};
    BigInt h = mod_sub_k1(u2, p1.x);
    BigInt r = mod_sub_k1(s2, p1.y);
    BigInt h2 = mod_square_k1(h);
    BigInt h3 = mod_mul_k1(h, h2);
    BigInt v = mod_mul_k1(p1.x, h2);
    BigInt x_res = mod_sub_k1(mod_sub_k1(mod_square_k1(r), h3), mod_add_k1(v, v));
    BigInt y_res = mod_sub_k1(mod_mul_k1(r, mod_sub_k1(v, x_res)), mod_mul_k1(p1.y, h3));
    BigInt z_res = mod_mul_k1(p1.z, h);
    return {x_res, y_res, z_res};
}

template <BigInt (*MulFn)(const BigInt&, const BigInt&), BigInt (*SqrFn)(const BigInt&),
          BigInt (*InvFn)(const BigInt&)>
static inline void batch_normalize_impl(PointJacobian* points, Secp256k1Point* outputs, std::size_t count) {
    if (count == 0) return;
    constexpr std::size_t MAX_STACK = 4096;
    alignas(32) BigInt prod_storage[MAX_STACK];
    std::vector<BigInt> dynamic_prods;
    BigInt* prods = nullptr;
    if (count <= MAX_STACK) {
        prods = prod_storage;
    } else {
        dynamic_prods.resize(count);
        prods = dynamic_prods.data();
    }
    prods[0] = points[0].z;
    if (prods[0].is_zero()) prods[0] = 1;
    for (std::size_t i = 1; i < count; ++i) {
        BigInt z = points[i].z;
        if (z.is_zero()) z = 1;
        prods[i] = MulFn(prods[i - 1], z);
    }
    BigInt inv = InvFn(prods[count - 1]);
    for (std::size_t i = count - 1; i > 0; --i) {
        BigInt z = points[i].z;
        if (z.is_zero()) {
            outputs[i] = {0, 0, true};
            continue;
        }
        BigInt z_inv = MulFn(inv, prods[i - 1]);
        inv = MulFn(inv, z);
        BigInt z_inv2 = SqrFn(z_inv);
        BigInt z_inv3 = MulFn(z_inv2, z_inv);
        outputs[i] = {MulFn(points[i].x, z_inv2), MulFn(points[i].y, z_inv3), false};
    }
    BigInt z_inv = inv;
    BigInt z_inv2 = SqrFn(z_inv);
    BigInt z_inv3 = MulFn(z_inv2, z_inv);
    outputs[0] = {MulFn(points[0].x, z_inv2), MulFn(points[0].y, z_inv3), points[0].z.is_zero()};
}

template <BigInt (*MulFn)(const BigInt&, const BigInt&), BigInt (*InvFn)(const BigInt&)>
static inline void batch_mod_inv_k1_impl(BigInt* values, size_t count, BigInt* scratch) {
    if (count == 0) return;
    scratch[0] = values[0];
    if (scratch[0].is_zero()) scratch[0] = 1;
    for (size_t i = 1; i < count; ++i) {
        BigInt v = values[i];
        if (v.is_zero()) v = 1;
        scratch[i] = MulFn(scratch[i - 1], v);
    }
    BigInt inv = InvFn(scratch[count - 1]);
    for (size_t i = count - 1; i > 0; --i) {
        BigInt v = values[i];
        if (v.is_zero()) continue;
        values[i] = MulFn(inv, scratch[i - 1]);
        inv = MulFn(inv, v);
    }
    if (!values[0].is_zero()) {
        values[0] = inv;
    }
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && !(defined(__BMI2__) && defined(__ADX__))
[[gnu::noinline]] __attribute__((target("bmi2,adx")))
static void batch_normalize_bmi2_adx(PointJacobian* points, Secp256k1Point* outputs, std::size_t count) {
    batch_normalize_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx, mod_inv_k1_chain_bmi2_adx>(
        points, outputs, count);
}

[[gnu::noinline]] __attribute__((target("bmi2,adx")))
static void batch_mod_inv_k1_bmi2_adx(BigInt* values, size_t count, BigInt* scratch) {
    batch_mod_inv_k1_impl<mod_mul_k1_bmi2_adx, mod_inv_k1_chain_bmi2_adx>(values, count, scratch);
}
#endif

void batch_normalize(PointJacobian* points, Secp256k1Point* outputs, std::size_t count) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && defined(__BMI2__) && defined(__ADX__)
    batch_normalize_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx,
                         mod_inv_k1_chain_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx>>(
        points, outputs, count);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    using Fn = void (*)(PointJacobian*, Secp256k1Point*, std::size_t);
    static std::once_flag once;
    static Fn chosen = nullptr;
    std::call_once(once, []() {
        const auto& hw = bchaves::system::detect_hardware();
        const std::uint32_t need = bchaves::system::cpu_bmi2 | bchaves::system::cpu_adx;
        chosen = ((hw.features & need) == need)
                     ? &batch_normalize_bmi2_adx
                     : &batch_normalize_impl<
                           mod_mul_k1_portable, mod_square_k1_portable,
                           mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>>;
    });
    chosen(points, outputs, count);
#else
    batch_normalize_impl<mod_mul_k1_portable, mod_square_k1_portable,
                         mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>>(
        points, outputs, count);
#endif
}

void batch_mod_inv_k1(BigInt* values, size_t count, BigInt* scratch) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)) && defined(__BMI2__) && defined(__ADX__)
    batch_mod_inv_k1_impl<mod_mul_k1_bmi2_adx,
                          mod_inv_k1_chain_impl<mod_mul_k1_bmi2_adx, mod_square_k1_bmi2_adx>>(
        values, count, scratch);
#elif defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    using Fn = void (*)(BigInt*, size_t, BigInt*);
    static std::once_flag once;
    static Fn chosen = nullptr;
    std::call_once(once, []() {
        const auto& hw = bchaves::system::detect_hardware();
        const std::uint32_t need = bchaves::system::cpu_bmi2 | bchaves::system::cpu_adx;
        chosen = ((hw.features & need) == need)
                     ? &batch_mod_inv_k1_bmi2_adx
                     : &batch_mod_inv_k1_impl<
                           mod_mul_k1_portable,
                           mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>>;
    });
    chosen(values, count, scratch);
#else
    batch_mod_inv_k1_impl<mod_mul_k1_portable,
                          mod_inv_k1_chain_impl<mod_mul_k1_portable, mod_square_k1_portable>>(
        values, count, scratch);
#endif
}

Secp256k1Point secp256k1_add(const Secp256k1Point& a, const Secp256k1Point& b) {
    if (a.infinity) return b;
    if (b.infinity) return a;
    PointJacobian p1 = to_jacobian(a.x, a.y);
    PointJacobian res = add_points_mixed(p1, b);
    return from_jacobian(res);
}

namespace {
Secp256k1BackendKind g_selected_backend = Secp256k1BackendKind::portable;
const Secp256k1BackendInfo kInfoPort{"portable-64bit", true, false};
const Secp256k1BackendInfo kInfoBmi2Adx{"x86_64-bmi2-adx", true, false};

}  // anonymous namespace

Secp256k1BackendKind active_secp256k1_backend() {
    return g_selected_backend;
}

const Secp256k1BackendInfo& secp256k1_backend_info() {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#if defined(__BMI2__) && defined(__ADX__)
    return kInfoBmi2Adx;
#else
    const auto& hw = bchaves::system::detect_hardware();
    const std::uint32_t need = bchaves::system::cpu_bmi2 | bchaves::system::cpu_adx;
    return ((hw.features & need) == need) ? kInfoBmi2Adx : kInfoPort;
#endif
#else
    return kInfoPort;
#endif
}

// Refatorado - usando versões globais acima

Secp256k1Point secp256k1_multiply(const BigInt& scalar) {
    if (scalar.is_zero()) return {};

    // Windowed Scalar Multiplication (4-bit window with pre-normalized affine base points)
    static std::once_flag precomputed_once;
    static Secp256k1Point window_aff[16];
    std::call_once(precomputed_once, []() {
        PointJacobian window_jac[16];
        window_jac[0] = {0, 0, 0};
        window_jac[1] = to_jacobian(kGeneratorX, kGeneratorY);
        window_aff[0] = {};
        window_aff[1] = {kGeneratorX, kGeneratorY, false};
        for (int i = 2; i < 16; ++i) {
            if (i % 2 == 0) window_jac[i] = double_point(window_jac[i / 2]);
            else window_jac[i] = add_points_mixed(window_jac[i - 1], window_aff[1]);
            window_aff[i] = from_jacobian(window_jac[i]);
        }
    });

    PointJacobian res = {0, 0, 0};
    bool started = false;
    for (int i = 252; i >= 0; i -= 4) {
        if (started) {
            res = double_point(res);
            res = double_point(res);
            res = double_point(res);
            res = double_point(res);
        }

        const uint32_t limb_idx = static_cast<uint32_t>(i) >> 6;
        const uint32_t bit_shift = static_cast<uint32_t>(i) & 63u;
        const uint32_t chunk = static_cast<uint32_t>((scalar.limbs[limb_idx] >> bit_shift) & 0xFu);
        if (chunk > 0) {
            if (!started) {
                res = to_jacobian(window_aff[chunk].x, window_aff[chunk].y);
                started = true;
            } else {
                res = add_points_mixed(res, window_aff[chunk]);
            }
        }
    }
    return started ? from_jacobian(res) : Secp256k1Point{};
}

std::size_t serialize_pubkey(const Secp256k1Point& point, bool compressed, std::uint8_t* out) {
    if (point.infinity) return 0;
    if (compressed) {
        out[0] = point.y.is_odd() ? 0x03u : 0x02u;
        write_big_endian_32(point.x, out + 1);
        return 33;
    } else {
        out[0] = 0x04u;
        write_big_endian_32(point.x, out + 1);
        write_big_endian_32(point.y, out + 33);
        return 65;
    }
}

// Removido - movido para o namespace público acima

Secp256k1Point deserialize_pubkey(const std::uint8_t* data, std::size_t length) {
    if (!data || length == 0) return {};
    if (data[0] == 0x04 && length == 65) {
        Secp256k1Point p;
        p.infinity = false;
        p.x = bytes32_to_bigint(data + 1);
        p.y = bytes32_to_bigint(data + 33);
        if (p.x >= kFieldPrime || p.y >= kFieldPrime || !is_point_on_curve(p.x, p.y)) {
            return {};
        }
        return p;
    }
    if ((data[0] == 0x02 || data[0] == 0x03) && length == 33) {
        Secp256k1Point p;
        p.infinity = false;
        p.x = bytes32_to_bigint(data + 1);
        if (p.x >= kFieldPrime) {
            return {};
        }

        const BigInt x3 = mod_mul_k1(mod_square_k1(p.x), p.x);
        const BigInt rhs = mod_add(x3, BigInt(7), kFieldPrime);
        static const BigInt sqrt_exp = parse_hex("3fffffffffffffffffffffffffffffffffffffffffffffffffffffffbfffff0c");
        BigInt y = mod_pow_k1(rhs, sqrt_exp);
        if (mod_square_k1(y) != rhs) {
            return {};
        }

        const bool expected_odd = data[0] == 0x03;
        if (y.is_odd() != expected_odd) {
            y = mod_sub(kFieldPrime, y, kFieldPrime);
        }
        p.y = y;
        return p; 
    }
    return {};
}

Secp256k1Point phi(const Secp256k1Point& p) {
    if (p.infinity) return p;
    return {mod_mul_k1(p.x, kGLV_Beta), p.y, false};
}

Secp256k1Point multi_multiply_128(const Secp256k1Point& p1, const BigInt& s1, const Secp256k1Point& p2, const BigInt& s2) {
    PointJacobian res = {0, 0, 0};
    PointJacobian b1 = to_jacobian(p1.x, p1.y);
    PointJacobian b2 = to_jacobian(p2.x, p2.y);
    PointJacobian combined = add_points(b1, b2);

    // Shamir's Trick: Busca combinada 4-way
    for (int i = 127; i >= 0; --i) {
        res = double_point(res);
        bool bit1 = s1.bit(i);
        bool bit2 = s2.bit(i);
        if (bit1 && bit2) res = add_points(res, combined);
        else if (bit1) res = add_points(res, b1);
        else if (bit2) res = add_points(res, b2);
    }
    return from_jacobian(res);
}

static void mul_256_by_128(const BigInt& k, const BigInt& b, std::uint64_t out[8]) {
    std::fill(out, out + 8, 0ULL);
    for (std::size_t i = 0; i < 4; ++i) {
        unsigned __int128 carry = 0;
        for (std::size_t j = 0; j < 2; ++j) {
            unsigned __int128 prod = static_cast<unsigned __int128>(k.limbs[i]) * b.limbs[j] + out[i + j] + carry;
            out[i + j] = static_cast<std::uint64_t>(prod);
            carry = prod >> 64u;
        }
        std::size_t idx = i + 2;
        while (carry > 0 && idx < 8) {
            unsigned __int128 sum = static_cast<unsigned __int128>(out[idx]) + carry;
            out[idx] = static_cast<std::uint64_t>(sum);
            carry = sum >> 64u;
            idx++;
        }
    }
}

static void add_256_to_wide(std::uint64_t wide[8], const BigInt& val) {
    unsigned __int128 carry = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        unsigned __int128 sum = static_cast<unsigned __int128>(wide[i]) + val.limbs[i] + carry;
        wide[i] = static_cast<std::uint64_t>(sum);
        carry = sum >> 64u;
    }
    std::size_t idx = 4;
    while (carry > 0 && idx < 8) {
        unsigned __int128 sum = static_cast<unsigned __int128>(wide[idx]) + carry;
        wide[idx] = static_cast<std::uint64_t>(sum);
        carry = sum >> 64u;
        idx++;
    }
}

static BigInt divide_wide_by_256(const std::uint64_t wide[8], const BigInt& div) {
    std::array<std::uint64_t, 5> rem{};
    BigInt quote;
    for (int bit = 511; bit >= 0; --bit) {
        std::uint64_t carry = 0;
        for (std::size_t limb = 0; limb < rem.size(); ++limb) {
            const std::uint64_t next_carry = rem[limb] >> 63u;
            rem[limb] = (rem[limb] << 1u) | carry;
            carry = next_carry;
        }
        const std::size_t word = static_cast<std::size_t>(bit / 64);
        const std::size_t shift = static_cast<std::size_t>(bit % 64);
        rem[0] |= (wide[word] >> shift) & 1ULL;

        if (compare_5_to_4(rem, div) >= 0) {
            sub_5_by_4(rem, div);
            const int bit_pos = bit;
            if (bit_pos < 256) {
                quote.limbs[static_cast<std::size_t>(bit_pos / 64)] |= (1ULL << (bit_pos % 64));
            }
        }
    }
    return quote;
}

void decompose_glv(const BigInt& k, BigInt& k1, BigInt& k2, bool& k1_neg, bool& k2_neg) {
    static const BigInt n = kCurveOrder;
    static const BigInt half_n = n >> 1;
    static const BigInt a1 = parse_hex("3086D221A7D46BCDE86C90E49284EB15");
    static const BigInt b1_abs = parse_hex("E4437ED6010E88286F547FA90ABFE4C3");
    static const BigInt a2 = parse_hex("114CA50F7A8E2F3F657C1108D9D44CFD8");
    static const BigInt b2 = parse_hex("3086D221A7D46BCDE86C90E49284EB15");

    // c1 = round(k * b2 / n) = (k * b2 + half_n) / n
    std::uint64_t wide_c1[8];
    mul_256_by_128(k, b2, wide_c1);
    add_256_to_wide(wide_c1, half_n);
    BigInt c1 = divide_wide_by_256(wide_c1, n);

    // c2 = round(k * b1_abs / n) = (k * b1_abs + half_n) / n
    std::uint64_t wide_c2[8];
    mul_256_by_128(k, b1_abs, wide_c2);
    add_256_to_wide(wide_c2, half_n);
    BigInt c2 = divide_wide_by_256(wide_c2, n);

    // k1 = k - c1 * a1 - c2 * a2
    BigInt term11 = c1 * a1;
    BigInt term21 = c2 * a2;
    BigInt sum_k1 = term11 + term21;
    if (k >= sum_k1) {
        k1 = k - sum_k1;
        k1_neg = false;
    } else {
        k1 = sum_k1 - k;
        k1_neg = true;
    }

    // k2 = - c1 * b1 - c2 * b2 = c1 * b1_abs - c2 * b2
    BigInt term12 = c1 * b1_abs;
    BigInt term22 = c2 * b2;
    if (term12 >= term22) {
        k2 = term12 - term22;
        k2_neg = false;
    } else {
        k2 = term22 - term12;
        k2_neg = true;
    }
}


Secp256k1Point secp256k1_multiply_glv(const BigInt& scalar) {
    if (scalar.is_zero()) return {};
    
    BigInt k1, k2;
    bool k1_neg, k2_neg;
    decompose_glv(scalar, k1, k2, k1_neg, k2_neg);
    
    if (k2.is_zero()) {
        Secp256k1Point res = secp256k1_multiply(k1);
        if (k1_neg && !res.infinity) {
            res.y = mod_sub_k1(BigInt(0), res.y);
        }
        return res;
    }
    
    Secp256k1Point P1 = {kGeneratorX, kGeneratorY, false};
    Secp256k1Point P2 = phi(P1);
    
    if (k1_neg) P1.y = mod_sub_k1(BigInt(0), P1.y);
    if (k2_neg) P2.y = mod_sub_k1(BigInt(0), P2.y);
    
    return multi_multiply_128(P1, k1, P2, k2);
}

bool parse_big_int(const std::string& text, BigInt& out) {
    if (text.empty()) return false;

    std::string value = text;
    int base = 10;
    if (value.size() > 2u && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
        base = 16;
        value = value.substr(2);
    } else {
        // Treat unprefixed strings as hex when exactly 64 chars (256-bit padded hex) or containing [a-fA-F]
        if (value.size() == 64) {
             base = 16;
        } else {
            bool has_hex = false;
            for (char ch : value) {
                if ((ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) { has_hex = true; break; }
            }
            if (has_hex) base = 16;
        }
    }

    out = {};
    for (char ch : value) {
        std::uint64_t digit = 0;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (base == 16 && ch >= 'a' && ch <= 'f') digit = 10 + ch - 'a';
        else if (base == 16 && ch >= 'A' && ch <= 'F') digit = 10 + ch - 'A';
        else return false;
        if (digit >= static_cast<std::uint64_t>(base)) return false;
        
        unsigned __int128 carry = digit;
        for (int i = 0; i < 4; ++i) {
            carry += (unsigned __int128)out.limbs[i] * base;
            out.limbs[i] = (uint64_t)carry;
            carry >>= 64;
        }
        if (carry) return false; // overflow
    }
    return true;
}

const BigInt& secp256k1_curve_order() {
    return kCurveOrder;
}

bool is_valid_private_key(const BigInt& value) {
    return !value.is_zero() && value < kCurveOrder;
}

bool bigint_to_u64(const BigInt& value, std::uint64_t& out) {
    if (!value.fits_u64()) return false;
    out = value.to_u64();
    return true;
}

std::string bigint_to_hex(const BigInt& value, std::size_t width) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    auto bytes = to_bytes32(value);
    std::size_t start = 32 - std::min((std::size_t)32, width);
    for (std::size_t i = start; i < 32; ++i) {
        out.push_back(kDigits[(bytes[i] >> 4) & 0xf]);
        out.push_back(kDigits[bytes[i] & 0xf]);
    }
    return out;
}

std::string bigint_to_decimal(const BigInt& value) {
    if (value.is_zero()) return "0";
    BigInt temp = value;
    std::string out;
    while (!temp.is_zero()) {
        std::uint64_t rem = 0;
        for (int i = 3; i >= 0; --i) {
            unsigned __int128 cur = ((unsigned __int128)rem << 64) | temp.limbs[i];
            temp.limbs[i] = static_cast<uint64_t>(cur / 10);
            rem = static_cast<uint64_t>(cur % 10);
        }
        out.push_back('0' + (uint8_t)rem);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

bool select_secp256k1_backend(Secp256k1BackendKind backend, std::string& error) {
    if (backend == Secp256k1BackendKind::auto_select) {
        g_selected_backend = Secp256k1BackendKind::portable;
        return true;
    }
    if (backend == Secp256k1BackendKind::portable) {
        g_selected_backend = Secp256k1BackendKind::portable;
        return true;
    }
    error = "backend externo nao disponivel";
    return false;
}

}  // namespace bchaves::core
