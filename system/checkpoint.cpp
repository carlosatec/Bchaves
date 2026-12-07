/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Sistema de persistência e recuperação de progresso (Checkpoints).
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "system/checkpoint.hpp"

#include "core/hash.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>

namespace bchaves::system {
namespace {

constexpr char kMagic[] = {'B', 'C', 'H', 'V'};
constexpr std::uint32_t kVersion = 6u;

void append_u32(std::vector<std::uint8_t>& buffer, std::uint32_t value) {
    buffer.push_back(static_cast<std::uint8_t>(value & 0xffu));
    buffer.push_back(static_cast<std::uint8_t>((value >> 8u) & 0xffu));
    buffer.push_back(static_cast<std::uint8_t>((value >> 16u) & 0xffu));
    buffer.push_back(static_cast<std::uint8_t>((value >> 24u) & 0xffu));
}

void append_u64(std::vector<std::uint8_t>& buffer, std::uint64_t value) {
    for (std::size_t i = 0; i < 8; ++i) {
        buffer.push_back(static_cast<std::uint8_t>((value >> (8u * i)) & 0xffu));
    }
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& buffer, std::size_t& offset) {
    const std::uint32_t value = static_cast<std::uint32_t>(buffer[offset]) |
                                (static_cast<std::uint32_t>(buffer[offset + 1]) << 8u) |
                                (static_cast<std::uint32_t>(buffer[offset + 2]) << 16u) |
                                (static_cast<std::uint32_t>(buffer[offset + 3]) << 24u);
    offset += 4;
    return value;
}

std::uint64_t read_u64(const std::vector<std::uint8_t>& buffer, std::size_t& offset) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(buffer[offset + i]) << (8u * i);
    }
    offset += 8;
    return value;
}

void append_string(std::vector<std::uint8_t>& buffer, const std::string& value) {
    append_u32(buffer, static_cast<std::uint32_t>(value.size()));
    buffer.insert(buffer.end(), value.begin(), value.end());
}

bool read_string(const std::vector<std::uint8_t>& buffer, std::size_t& offset, std::string& value) {
    if (offset > buffer.size() || buffer.size() - offset < 4u) {
        return false;
    }
    const std::uint32_t length = read_u32(buffer, offset);
    if (static_cast<std::size_t>(length) > buffer.size() - offset) {
        return false;
    }
    value.assign(reinterpret_cast<const char*>(buffer.data() + offset), length);
    offset += length;
    return true;
}

void append_worker_currents(std::vector<std::uint8_t>& buffer,
                            const std::vector<std::array<std::uint8_t, 32>>& worker_currents) {
    append_u32(buffer, static_cast<std::uint32_t>(worker_currents.size()));
    for (const auto& current : worker_currents) {
        buffer.insert(buffer.end(), current.begin(), current.end());
    }
}

bool read_worker_currents(const std::vector<std::uint8_t>& buffer,
                          std::size_t& offset,
                          std::vector<std::array<std::uint8_t, 32>>& worker_currents) {
    if (offset > buffer.size() || buffer.size() - offset < 4u) {
        return false;
    }
    const std::uint32_t count = read_u32(buffer, offset);
    if (static_cast<std::size_t>(count) > (buffer.size() - offset) / 32u) {
        return false;
    }
    worker_currents.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        std::memcpy(worker_currents[i].data(), buffer.data() + offset, worker_currents[i].size());
        offset += worker_currents[i].size();
    }
    return true;
}

}  // namespace

std::filesystem::path default_checkpoint_path(const std::string& algorithm, const std::optional<std::uint32_t>& bits) {
    if (bits.has_value()) {
        return std::filesystem::path(algorithm + "_bit" + std::to_string(bits.value()) + ".ckp");
    }
    return std::filesystem::path(algorithm + "_default.ckp");
}

bool save_checkpoint(const std::filesystem::path& file, const CheckpointState& state, std::string& error) {
    std::vector<std::uint8_t> buffer;
    buffer.insert(buffer.end(), std::begin(kMagic), std::end(kMagic));
    append_u32(buffer, kVersion);
    append_string(buffer, state.algorithm);
    append_u32(buffer, static_cast<std::uint32_t>(state.mode));
    append_u32(buffer, static_cast<std::uint32_t>(state.type));
    append_u32(buffer, state.threads);
    append_u32(buffer, state.batch_size);
    append_u64(buffer, state.timestamp);
    buffer.insert(buffer.end(), state.range_start.begin(), state.range_start.end());
    buffer.insert(buffer.end(), state.range_end.begin(), state.range_end.end());
    buffer.insert(buffer.end(), state.current.begin(), state.current.end());
    buffer.insert(buffer.end(), state.current_aux.begin(), state.current_aux.end());
    append_u64(buffer, state.progress_primary);
    append_u64(buffer, state.progress_secondary);
    append_u64(buffer, state.hybrid_chunk_counter);
    append_u64(buffer, state.hybrid_chunk_step);
    append_u64(buffer, state.hybrid_chunk_size);
    append_u64(buffer, state.hybrid_total_chunks);
    append_worker_currents(buffer, state.worker_currents);
    append_u32(buffer, bchaves::core::crc32(buffer));

    std::filesystem::path tmp_file = file;
    tmp_file += ".tmp";
    {
        std::ofstream out(tmp_file, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "nao foi possivel abrir arquivo temporario de checkpoint para escrita";
            return false;
        }
        out.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        out.flush();
        if (!out) {
            error = "falha ao gravar checkpoint";
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp_file, file, ec);
    if (ec) {
        std::filesystem::remove(tmp_file, ec);
        error = "falha ao substituir checkpoint de forma atomica";
        return false;
    }
    return true;
}

bool load_checkpoint(const std::filesystem::path& file, CheckpointState& state, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "nao foi possivel abrir checkpoint";
        return false;
    }

    std::vector<std::uint8_t> buffer((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (buffer.size() < 12u) {
        error = "checkpoint muito pequeno";
        return false;
    }

    // Validate buffer has enough space for CRC at the end
    if (buffer.size() > std::numeric_limits<std::size_t>::max() - 4) {
        error = "checkpoint tamanho invalido (overflow)";
        return false;
    }

    const std::size_t payload_size = buffer.size() - 4;
    const std::uint32_t stored_crc = static_cast<std::uint32_t>(buffer[payload_size]) |
                                     (static_cast<std::uint32_t>(buffer[payload_size + 1]) << 8u) |
                                     (static_cast<std::uint32_t>(buffer[payload_size + 2]) << 16u) |
                                     (static_cast<std::uint32_t>(buffer[payload_size + 3]) << 24u);
    const std::vector<std::uint8_t> payload(buffer.begin(), buffer.begin() + payload_size);
    if (bchaves::core::crc32(payload) != stored_crc) {
        error = "checkpoint com CRC invalido";
        return false;
    }
    if (!std::equal(std::begin(kMagic), std::end(kMagic), payload.begin())) {
        error = "magic invalido";
        return false;
    }

    std::size_t offset = 4;
    const std::uint32_t version = read_u32(payload, offset);
    if (version != 5u && version != 6u) {
        error = "versao de checkpoint nao suportada (requer v5 ou v6)";
        return false;
    }
    state = {};
    state.format_version = version;
    if (!read_string(payload, offset, state.algorithm)) {
        error = "checkpoint truncado ao ler algoritmo";
        return false;
    }
    if (offset + 24u > payload.size()) {
        error = "checkpoint truncado ao ler parametros";
        return false;
    }
    const std::uint32_t raw_mode = read_u32(payload, offset);
    const std::uint32_t raw_type = read_u32(payload, offset);
    if (raw_mode > static_cast<std::uint32_t>(SearchMode::hybrid) ||
        raw_type > static_cast<std::uint32_t>(SearchType::both)) {
        error = "checkpoint com mode/type invalidos";
        return false;
    }
    state.mode = static_cast<SearchMode>(raw_mode);
    state.type = static_cast<SearchType>(raw_type);
    state.threads = read_u32(payload, offset);
    state.batch_size = read_u32(payload, offset);

    // Validate loaded values to prevent corrupt data issues
    if (state.threads == 0 || state.threads > 256) {
        error = "checkpoint com numero invalido de threads (1..256)";
        return false;
    }
    if (state.batch_size == 0 || state.batch_size > 1048576u) {
        error = "checkpoint com batch_size invalido (1..1048576)";
        return false;
    }

    state.timestamp = read_u64(payload, offset);
    if (offset + 96 > payload.size()) {
        error = "checkpoint truncado ao ler ranges";
        return false;
    }
    std::memcpy(state.range_start.data(), payload.data() + offset, state.range_start.size());
    offset += state.range_start.size();
    std::memcpy(state.range_end.data(), payload.data() + offset, state.range_end.size());
    offset += state.range_end.size();
    std::memcpy(state.current.data(), payload.data() + offset, state.current.size());
    offset += state.current.size();
    if (version >= 5u) {
        if (offset + state.current_aux.size() + 48u > payload.size()) {
            error = "checkpoint truncado ao ler estado extendido";
            return false;
        }
        std::memcpy(state.current_aux.data(), payload.data() + offset, state.current_aux.size());
        offset += state.current_aux.size();
        state.progress_primary = read_u64(payload, offset);
        state.progress_secondary = read_u64(payload, offset);
        state.hybrid_chunk_counter = read_u64(payload, offset);
        state.hybrid_chunk_step = read_u64(payload, offset);
        state.hybrid_chunk_size = read_u64(payload, offset);
        state.hybrid_total_chunks = read_u64(payload, offset);
    }
    if (version >= 6u) {
        if (!read_worker_currents(payload, offset, state.worker_currents)) {
            error = "checkpoint truncado ao ler estado dos workers";
            return false;
        }
    }
    return true;
}

}  // namespace bchaves::system
