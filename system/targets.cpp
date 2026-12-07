/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Carregador de alvos polimórfico (Addresses e Pubkeys).
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "system/targets.hpp"

#include "core/base58.hpp"
#include "core/hash.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <utility>

namespace bchaves::system {
namespace {

std::string trim(std::string value) {
    std::size_t start = 0;
    while (start < value.size() && (value[start] == ' ' || value[start] == '\t' || value[start] == '\r' || value[start] == '\n')) {
        ++start;
    }
    std::size_t end = value.size();
    while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' || value[end - 1] == '\n')) {
        --end;
    }
    return value.substr(start, end - start);
}

bool validate_address_payload(const std::vector<std::uint8_t>& decoded) {
    if (decoded.size() != 25u || decoded[0] != 0x00u) {
        return false;
    }
    bchaves::core::ByteVector body(decoded.begin(), decoded.begin() + 21);
    const auto digest = bchaves::core::double_sha256(body);
    return digest[0] == decoded[21] && digest[1] == decoded[22] && digest[2] == decoded[23] && digest[3] == decoded[24];
}

bool validate_address_p2sh(const std::vector<std::uint8_t>& decoded) {
    if (decoded.size() != 25u || decoded[0] != 0x05u) return false;
    bchaves::core::ByteVector body(decoded.begin(), decoded.begin() + 21);
    const auto digest = bchaves::core::double_sha256(body);
    return digest[0] == decoded[21] && digest[1] == decoded[22] && digest[2] == decoded[23] && digest[3] == decoded[24];
}

std::uint32_t bech32_polymod(const std::vector<std::uint8_t>& values) {
    static constexpr std::uint32_t kGen[5] = {
        0x3b6a57b2u, 0x26508e6du, 0x1ea119fau, 0x3d4233ddu, 0x2a1462b3u
    };
    std::uint32_t chk = 1u;
    for (std::uint8_t v : values) {
        const std::uint32_t top = chk >> 25u;
        chk = ((chk & 0x1ffffffu) << 5u) ^ v;
        for (int i = 0; i < 5; ++i) {
            if ((top >> i) & 1u) chk ^= kGen[i];
        }
    }
    return chk;
}

std::vector<uint8_t> decode_bech32_hash(const std::string& addr) {
    static constexpr const char* kCharset = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
    if (addr.size() < 42u || addr.size() > 90u) return {};

    bool has_lower = false, has_upper = false;
    std::string lower;
    lower.reserve(addr.size());
    for (unsigned char ch : addr) {
        if (ch >= 'a' && ch <= 'z') has_lower = true;
        if (ch >= 'A' && ch <= 'Z') has_upper = true;
        lower.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (has_lower && has_upper) return {};

    const std::size_t sep = lower.rfind('1');
    if (sep == std::string::npos || sep == 0u || sep + 7u > lower.size()) return {};
    const std::string hrp = lower.substr(0, sep);
    if (hrp != "bc" && hrp != "tb") return {};

    std::vector<uint8_t> data_values;
    data_values.reserve(lower.size() - sep - 1u);
    for (std::size_t i = sep + 1u; i < lower.size(); ++i) {
        if (lower[i] == '\0') return {};
        const char* p = std::strchr(kCharset, lower[i]);
        if (!p) return {};
        data_values.push_back(static_cast<uint8_t>(p - kCharset));
    }

    // Verify BIP-173 Bech32 checksum (polymod == 1 for witness v0)
    std::vector<uint8_t> chk_input;
    chk_input.reserve(hrp.size() * 2u + 1u + data_values.size());
    for (unsigned char c : hrp) chk_input.push_back(static_cast<uint8_t>(c >> 5u));
    chk_input.push_back(0u);
    for (unsigned char c : hrp) chk_input.push_back(static_cast<uint8_t>(c & 0x1fu));
    chk_input.insert(chk_input.end(), data_values.begin(), data_values.end());
    if (bech32_polymod(chk_input) != 1u) return {};

    // Witness version must be 0 ('q'); strip 6-char checksum before 5->8 conversion
    if (data_values.size() < 8u || data_values[0] != 0u) return {};
    std::vector<uint8_t> program;
    uint32_t acc = 0;
    int bits = 0;
    for (std::size_t i = 1u; i + 6u < data_values.size(); ++i) {
        acc = (acc << 5u) | data_values[i];
        bits += 5;
        while (bits >= 8) {
            bits -= 8;
            program.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
        }
    }
    // Reject non-zero or >=5 padding bits per BIP-173
    if (bits >= 5 || ((acc << (8 - bits)) & 0xFFu) != 0u) return {};
    if (program.size() != 20u) return {};
    return program;
}

bool is_valid_pubkey(TargetType type, const std::string& line) {
    if (!bchaves::core::is_hex(line)) {
        return false;
    }
    if (type == TargetType::pubkey_compress) {
        return line.size() == 66u && (line.rfind("02", 0) == 0 || line.rfind("03", 0) == 0);
    }
    if (type == TargetType::pubkey_uncompress) {
        return line.size() == 130u && line.rfind("04", 0) == 0;
    }
    return false;
}

bool looks_like_file_reference(const std::filesystem::path& input) {
    const std::string raw = input.string();
    if (raw.size() <= 1) return false;
    if (raw.find('/') != std::string::npos || raw.find('\\') != std::string::npos) return true;
    if (input.has_extension()) return true;
    if (raw.size() >= 26 && raw.size() <= 35 && raw.find('.') == std::string::npos) return false;
    return false;
}

}  // namespace

TargetType detect_type(const std::string& line) {
    if (line.size() == 66u && bchaves::core::is_hex(line) && (line.rfind("02", 0) == 0 || line.rfind("03", 0) == 0)) {
        return TargetType::pubkey_compress;
    }
    if (line.size() == 130u && bchaves::core::is_hex(line) && line.rfind("04", 0) == 0) {
        return TargetType::pubkey_uncompress;
    }
    if (line.size() == 40u && bchaves::core::is_hex(line)) {
        return TargetType::hash160;
    }
    if (line.size() >= 26u && line.size() <= 35u && bchaves::core::is_base58_string(line)) {
        if (line[0] == '1') return TargetType::address_btc;
        if (line[0] == '3') return TargetType::address_p2sh;
    }
    if (line.size() >= 42u &&
        (line.rfind("bc1", 0) == 0 || line.rfind("BC1", 0) == 0 ||
         line.rfind("tb1", 0) == 0 || line.rfind("TB1", 0) == 0)) {
        return TargetType::address_bech32;
    }
    return TargetType::invalid;
}

TargetLoadResult load_target_inline(const std::string& input, bool require_pubkeys_only) {
    TargetLoadResult result;
    const std::string cleaned = trim(input);
    if (cleaned.empty()) {
        result.warnings.push_back({0, "alvo inline vazio"});
        return result;
    }

    const TargetType type = detect_type(cleaned);
    if (type == TargetType::invalid) {
        result.warnings.push_back({0, "alvo inline invalido"});
        return result;
    }
    if (require_pubkeys_only && type != TargetType::pubkey_compress && type != TargetType::pubkey_uncompress) {
        result.warnings.push_back({0, "modo exige public keys, alvo ignorado"});
        return result;
    }

    TargetEntry entry;
    entry.line_number = 1;
    entry.raw = cleaned;
    entry.type = type;

    if (type == TargetType::address_btc || type == TargetType::address_p2sh) {
        bool ok = false;
        const auto decoded = bchaves::core::base58_decode(cleaned, &ok);
        if (!ok || (type == TargetType::address_btc && !validate_address_payload(decoded)) || 
            (type == TargetType::address_p2sh && !validate_address_p2sh(decoded))) {
            result.warnings.push_back({0, "checksum ou versao invalida em alvo inline"});
            return result;
        }
        // O payload para busca é o Hash160 (bytes 1 a 21)
        entry.payload.assign(decoded.begin() + 1, decoded.begin() + 21);
    } else if (type == TargetType::address_bech32) {
        auto hash = decode_bech32_hash(cleaned);
        if (hash.empty()) {
            result.warnings.push_back({0, "bech32 invalido ou nao suportado"});
            return result;
        }
        entry.payload = std::move(hash);
    } else if (type == TargetType::hash160) {
        entry.payload = bchaves::core::from_hex(cleaned);
    } else {
        if (!is_valid_pubkey(type, cleaned)) {
            result.warnings.push_back({0, "public key inline invalida"});
            return result;
        }
        entry.payload = bchaves::core::from_hex(cleaned);
    }

    result.entries.push_back(std::move(entry));
    return result;
}

TargetLoadResult load_targets(const std::filesystem::path& file, bool require_pubkeys_only) {
    TargetLoadResult result;
    std::ifstream in(file);
    if (!in) {
        if (looks_like_file_reference(file)) {
            result.warnings.push_back({0, "arquivo nao encontrado: " + file.string()});
            return result;
        }
        return load_target_inline(file.string(), require_pubkeys_only);
    }

    std::string line;
    std::size_t line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        const std::string cleaned = trim(line);
        if (cleaned.empty()) {
            continue;
        }
        const TargetType type = detect_type(cleaned);
        if (type == TargetType::invalid) {
            result.warnings.push_back({line_number, "formato invalido (nao e base58 nem pubkey hex)"});
            continue;
        }
        if (require_pubkeys_only && type != TargetType::pubkey_compress && type != TargetType::pubkey_uncompress) {
            result.warnings.push_back({line_number, "modo exige public keys, alvo ignorado"});
            continue;
        }

        TargetEntry entry;
        entry.line_number = line_number;
        entry.raw = cleaned;
        entry.type = type;

        if (type == TargetType::address_btc || type == TargetType::address_p2sh) {
            bool ok = false;
            const auto decoded = bchaves::core::base58_decode(cleaned, &ok);
            if (!ok || (type == TargetType::address_btc && !validate_address_payload(decoded)) || 
                (type == TargetType::address_p2sh && !validate_address_p2sh(decoded))) {
                result.warnings.push_back({line_number, "checksum ou versao invalida"});
                continue;
            }
            entry.payload.assign(decoded.begin() + 1, decoded.begin() + 21);
        } else if (type == TargetType::address_bech32) {
            auto hash = decode_bech32_hash(cleaned);
            if (hash.empty()) {
                result.warnings.push_back({line_number, "bech32 invalido ou nao suportado"});
                continue;
            }
            entry.payload = std::move(hash);
        } else if (type == TargetType::hash160) {
            entry.payload = bchaves::core::from_hex(cleaned);
        } else {
            if (!is_valid_pubkey(type, cleaned)) {
                result.warnings.push_back({line_number, "public key invalida"});
                continue;
            }
            entry.payload = bchaves::core::from_hex(cleaned);
        }

        result.entries.push_back(std::move(entry));
    }
    return result;
}

}  // namespace bchaves::system
