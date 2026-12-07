/*
 * Bchaves: Bitcoin Performance Engine
 * 
 * Descrição: Detecção de hardware e lógica de Auto-Tune (CPU, RAM, Cache).
 * 
 * Repository: https://github.com/carlosatec/Bchaves
 * Author:     Carlos
 * License:    MIT (c) 2026
 */
#include "system/hardware.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <thread>
#include <fstream>
#include <sstream>
#include <cctype>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#include <processthreadsapi.h>
#include <winreg.h>
#elif defined(__linux__)
#include <sys/sysinfo.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <unistd.h>
#endif

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
#include <intrin.h>
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
#include <cpuid.h>
#elif defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#ifndef HWCAP_ASIMD
#define HWCAP_ASIMD (1 << 1)
#endif
#ifndef HWCAP_SHA2
#define HWCAP_SHA2 (1 << 6)
#endif
#ifndef HWCAP_AES
#define HWCAP_AES (1 << 2)
#endif
#ifndef HWCAP_PMULL
#define HWCAP_PMULL (1 << 4)
#endif
#endif

namespace bchaves::system {
namespace {

// CPU feature bits for x86 (from CPUID)
#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
#ifndef bit_SSSE3
#define bit_SSSE3 (1 << 9)
#endif
#ifndef bit_SSE4_1
#define bit_SSE4_1 (1 << 19)
#endif
#ifndef bit_SSE4_2
#define bit_SSE4_2 (1 << 20)
#endif
#ifndef bit_AVX
#define bit_AVX (1 << 28)
#endif
#ifndef bit_AVX2
#define bit_AVX2 (1 << 5)
#endif
#ifndef bit_AVX512F
#define bit_AVX512F (1 << 16)
#endif
#ifndef bit_SHA
#define bit_SHA (1 << 29)
#endif
#ifndef bit_BMI2
#define bit_BMI2 (1 << 8)
#endif
#ifndef bit_ADX
#define bit_ADX (1 << 19)
#endif
#endif

std::string detect_cpu_brand() {
    std::string brand;
#if defined(_WIN32)
    HKEY hKey;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
        "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        char buffer[256];
        DWORD size = sizeof(buffer);
        DWORD type;
        if (RegQueryValueExA(hKey, "ProcessorNameString", nullptr, &type,
            reinterpret_cast<LPBYTE>(buffer), &size) == ERROR_SUCCESS) {
            brand = buffer;
        }
        RegCloseKey(hKey);
    }
#elif defined(__linux__)
    std::ifstream cpuinfo("/proc/cpuinfo");
    if (cpuinfo.is_open()) {
        std::string line;
        while (std::getline(cpuinfo, line)) {
            if (line.rfind("model name", 0) == 0) {
                std::size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    brand = line.substr(colon + 1);
                    // Trim whitespace
                    std::size_t start = brand.find_first_not_of(" \t");
                    std::size_t end = brand.find_last_not_of(" \t");
                    if (start != std::string::npos) {
                        brand = brand.substr(start, end - start + 1);
                    }
                    break;
                }
            }
        }
    }
#elif defined(__APPLE__)
    char buf[256]{};
    size_t size = sizeof(buf);
    if (sysctlbyname("machdep.cpu.brand_string", buf, &size, nullptr, 0) == 0 && buf[0] != '\0') {
        brand = buf;
    }
#endif
    return brand;
}

std::string parse_cpu_vendor(const std::string& brand) {
    std::string lower;
    lower.reserve(brand.size());
    for (char c : brand) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower.find("intel") != std::string::npos || lower.find("genuineintel") != std::string::npos) {
        return "GenuineIntel";
    }
    if (lower.find("amd") != std::string::npos || lower.find("authenticamd") != std::string::npos) {
        return "AuthenticAMD";
    }
    if (lower.find("apple") != std::string::npos) {
        return "Apple";
    }
    if (lower.find("arm") != std::string::npos || lower.find("cortex") != std::string::npos ||
        lower.find("neoverse") != std::string::npos) {
        return "ARM";
    }
    return "Unknown";
}

std::string parse_cpu_family(const std::string& brand) {
    std::string lower;
    lower.reserve(brand.size());
    for (char c : brand) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower.find("core ultra") != std::string::npos) return "Core Ultra";
    if (lower.find("core i9") != std::string::npos) return "Core i9";
    if (lower.find("core i7") != std::string::npos) return "Core i7";
    if (lower.find("core i5") != std::string::npos) return "Core i5";
    if (lower.find("core i3") != std::string::npos) return "Core i3";
    if (lower.find("xeon") != std::string::npos) return "Xeon";
    if (lower.find("epyc") != std::string::npos) return "EPYC";
    if (lower.find("threadripper") != std::string::npos) return "Threadripper";
    if (lower.find("ryzen 9") != std::string::npos) return "Ryzen 9";
    if (lower.find("ryzen 7") != std::string::npos) return "Ryzen 7";
    if (lower.find("ryzen 5") != std::string::npos) return "Ryzen 5";
    if (lower.find("ryzen 3") != std::string::npos) return "Ryzen 3";
    if (lower.find("neoverse") != std::string::npos) return "Neoverse";
    if (lower.find("cortex-a") != std::string::npos) {
        std::size_t pos = lower.find("cortex-a");
        if (pos != std::string::npos && pos + 8 < lower.size()) {
            std::string num = lower.substr(pos + 8, 2);
            if (std::isdigit(static_cast<unsigned char>(num[0]))) {
                if (num.size() == 2 && !std::isdigit(static_cast<unsigned char>(num[1]))) {
                    num.pop_back();
                }
                return "Cortex-A" + num;
            }
        }
        return "Cortex-A";
    }
    if (lower.find("apple") != std::string::npos) {
        if (lower.find("m4") != std::string::npos) return "Apple M4";
        if (lower.find("m3") != std::string::npos) return "Apple M3";
        if (lower.find("m2") != std::string::npos) return "Apple M2";
        if (lower.find("m1 pro") != std::string::npos) return "Apple M1 Pro";
        if (lower.find("m1 max") != std::string::npos) return "Apple M1 Max";
        if (lower.find("m1") != std::string::npos) return "Apple M1";
        return "Apple Silicon";
    }
    return "Unknown";
}

std::string parse_cpu_model(const std::string& brand) {
    // Extract model number (e.g., 9700K, 5800X3D, 12700K)
    std::string result;
    bool capturing = false;
    for (std::size_t i = 0; i < brand.size(); ++i) {
        char c = brand[i];
        if (std::isdigit(static_cast<unsigned char>(c))) {
            capturing = true;
            result.push_back(c);
        } else if (capturing && (c == 'K' || c == 'X' || c == 'G' || c == 'H' || c == 'U')) {
            result.push_back(c);
        } else if (capturing && !std::isdigit(static_cast<unsigned char>(c))) {
            if (result.size() >= 2) break;
            result.clear();
            capturing = false;
        }
    }
    return result.empty() ? "Unknown" : result;
}

#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
static std::uint64_t read_xcr0() {
    std::uint32_t eax = 0, edx = 0;
    asm volatile("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<std::uint64_t>(edx) << 32) | eax;
}
#endif

std::uint32_t detect_cpu_features() {
    std::uint32_t features = cpu_none;
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    int regs[4] = {0, 0, 0, 0};
    __cpuidex(regs, 1, 0);
    if (regs[2] & (1 << 9)) features |= cpu_ssse3;
    if ((regs[2] & (1 << 19)) && (regs[2] & (1 << 20))) features |= cpu_sse4;
    else if (regs[2] & (1 << 19)) features |= cpu_sse4;
    const bool osxsave = (regs[2] & (1 << 27)) != 0;
    const std::uint64_t xcr0 = osxsave ? _xgetbv(0) : 0;
    const bool avx_os_ok = osxsave && ((xcr0 & 0x6u) == 0x6u);
    const bool avx512_os_ok = osxsave && ((xcr0 & 0xE6u) == 0xE6u);
    if ((regs[2] & (1 << 28)) && avx_os_ok) features |= cpu_avx;

    __cpuidex(regs, 7, 0);
    if ((regs[1] & (1 << 5)) && avx_os_ok) features |= cpu_avx2;
    if ((regs[1] & (1 << 16)) && (regs[1] & (1 << 30)) && (regs[1] & (1 << 31)) && avx512_os_ok) {
        features |= cpu_avx512;
    }
    if (regs[1] & (1 << 29)) features |= cpu_sha_ni;
    if (regs[1] & (1 << 8)) features |= cpu_bmi2;
    if (regs[1] & (1 << 19)) features |= cpu_adx;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    bool avx_os_ok = false;
    bool avx512_os_ok = false;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        if (ecx & bit_SSSE3) features |= cpu_ssse3;
        if (ecx & bit_SSE4_1) features |= cpu_sse4;
        const bool osxsave = (ecx & (1u << 27)) != 0;
        const std::uint64_t xcr0 = osxsave ? read_xcr0() : 0;
        avx_os_ok = osxsave && ((xcr0 & 0x6u) == 0x6u);
        avx512_os_ok = osxsave && ((xcr0 & 0xE6u) == 0xE6u);
        if ((ecx & bit_AVX) && avx_os_ok) features |= cpu_avx;
    }
    if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        if ((ebx & bit_AVX2) && avx_os_ok) features |= cpu_avx2;
        if ((ebx & bit_AVX512F) && (ebx & (1u << 30)) && (ebx & (1u << 31)) && avx512_os_ok) {
            features |= cpu_avx512;
        }
#ifdef bit_SHA
        if (ebx & bit_SHA) features |= cpu_sha_ni;
#endif
#ifdef bit_BMI2
        if (ebx & bit_BMI2) features |= cpu_bmi2;
#endif
#ifdef bit_ADX
        if (ebx & bit_ADX) features |= cpu_adx;
#endif
    }
#elif defined(__aarch64__) && defined(__linux__)
    unsigned long hwcap = getauxval(AT_HWCAP);
    if (hwcap & HWCAP_ASIMD) {
        features |= cpu_neon;
    }
    if (hwcap & HWCAP_SHA2) {
        features |= cpu_sha_ni;
    }
    if (hwcap & HWCAP_AES) {
        features |= cpu_aes;
    }
    if (hwcap & HWCAP_PMULL) {
        features |= cpu_pmull;
    }
#elif defined(__APPLE__) && defined(__aarch64__)
    int val = 0;
    size_t len = sizeof(val);
    features |= cpu_neon; // Todos Apple Silicon possuem NEON
    if (sysctlbyname("hw.optional.arm.FEAT_SHA256", &val, &len, NULL, 0) == 0 && val) {
        features |= cpu_sha_ni;
    }
    if (sysctlbyname("hw.optional.arm.FEAT_AES", &val, &len, NULL, 0) == 0 && val) {
        features |= cpu_aes;
    }
    if (sysctlbyname("hw.optional.arm.FEAT_PMULL", &val, &len, NULL, 0) == 0 && val) {
        features |= cpu_pmull;
    }
#endif
    return features;
}

std::string detect_isa_level(std::uint32_t features) {
    if (features & cpu_avx512) return "AVX512";
    if (features & cpu_avx2) return "AVX2";
    if (features & cpu_avx) return "AVX";
    if (features & cpu_sse4) return "SSE4";
    if (features & cpu_ssse3) return "SSSE3";
    if (features & cpu_neon) return "NEON";
    return "None";
}

#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
void query_cpuid_caches(unsigned int leaf, std::uint32_t& l1, std::uint32_t& l2, std::uint32_t& l3,
                        bool& got_l1, bool& got_l2, bool& got_l3) {
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    for (unsigned int sub = 0; sub < 16; ++sub) {
        if (!__get_cpuid_count(leaf, sub, &eax, &ebx, &ecx, &edx)) break;
        const unsigned int cache_type = eax & 0x1Fu;
        if (cache_type == 0u) break;
        const unsigned int cache_level = (eax >> 5) & 0x7u;
        const unsigned int ways = ((ebx >> 22) & 0x3FFu) + 1u;
        const unsigned int partitions = ((ebx >> 12) & 0x3FFu) + 1u;
        const unsigned int line_size = (ebx & 0xFFFu) + 1u;
        const unsigned int sets = ecx + 1u;
        const std::uint64_t sz64 = static_cast<std::uint64_t>(ways) * partitions * line_size * sets;
        const std::uint32_t sz = sz64 > 0xFFFFFFFFULL ? 0xFFFFFFFFu : static_cast<std::uint32_t>(sz64);
        if (cache_level == 1u && (cache_type == 1u || cache_type == 3u) && !got_l1) {
            l1 = sz; got_l1 = true;
        } else if (cache_level == 2u && !got_l2) {
            l2 = sz; got_l2 = true;
        } else if (cache_level == 3u && !got_l3) {
            l3 = sz; got_l3 = true;
        }
    }
}
#endif

#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
void query_cpuid_caches_msvc(int leaf, std::uint32_t& l1, std::uint32_t& l2, std::uint32_t& l3,
                             bool& got_l1, bool& got_l2, bool& got_l3) {
    for (int sub = 0; sub < 16; ++sub) {
        int regs[4] = {0, 0, 0, 0};
        __cpuidex(regs, leaf, sub);
        const unsigned int eax = static_cast<unsigned int>(regs[0]);
        const unsigned int ebx = static_cast<unsigned int>(regs[1]);
        const unsigned int ecx = static_cast<unsigned int>(regs[2]);
        const unsigned int cache_type = eax & 0x1Fu;
        if (cache_type == 0u) break;
        const unsigned int cache_level = (eax >> 5) & 0x7u;
        const unsigned int ways = ((ebx >> 22) & 0x3FFu) + 1u;
        const unsigned int partitions = ((ebx >> 12) & 0x3FFu) + 1u;
        const unsigned int line_size = (ebx & 0xFFFu) + 1u;
        const unsigned int sets = ecx + 1u;
        const std::uint64_t sz64 = static_cast<std::uint64_t>(ways) * partitions * line_size * sets;
        const std::uint32_t sz = sz64 > 0xFFFFFFFFULL ? 0xFFFFFFFFu : static_cast<std::uint32_t>(sz64);
        if (cache_level == 1u && (cache_type == 1u || cache_type == 3u) && !got_l1) {
            l1 = sz; got_l1 = true;
        } else if (cache_level == 2u && !got_l2) {
            l2 = sz; got_l2 = true;
        } else if (cache_level == 3u && !got_l3) {
            l3 = sz; got_l3 = true;
        }
    }
}
#endif

void detect_all_caches(std::uint32_t& l1, std::uint32_t& l2, std::uint32_t& l3) {
    l1 = 32 * 1024;
    l2 = 256 * 1024;
    l3 = 8 * 1024 * 1024;
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
    bool got_l1 = false, got_l2 = false, got_l3 = false;
    query_cpuid_caches_msvc(4, l1, l2, l3, got_l1, got_l2, got_l3);
    if (!got_l1 || !got_l2 || !got_l3) {
        int regs[4] = {0, 0, 0, 0};
        __cpuid(regs, static_cast<int>(0x80000000u));
        if (static_cast<unsigned int>(regs[0]) >= 0x8000001Du) {
            query_cpuid_caches_msvc(static_cast<int>(0x8000001Du), l1, l2, l3, got_l1, got_l2, got_l3);
        }
    }
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    bool got_l1 = false, got_l2 = false, got_l3 = false;
    query_cpuid_caches(4u, l1, l2, l3, got_l1, got_l2, got_l3);
    if (!got_l1 || !got_l2 || !got_l3) {
        unsigned int max_ext = __get_cpuid_max(0x80000000u, nullptr);
        if (max_ext >= 0x8000001Du) {
            query_cpuid_caches(0x8000001Du, l1, l2, l3, got_l1, got_l2, got_l3);
        }
    }
#elif defined(__APPLE__)
    std::uint64_t val = 0;
    size_t sz = sizeof(val);
    if (sysctlbyname("hw.l1dcachesize", &val, &sz, nullptr, 0) == 0 && val > 0) l1 = static_cast<std::uint32_t>(val);
    sz = sizeof(val);
    if (sysctlbyname("hw.l2cachesize", &val, &sz, nullptr, 0) == 0 && val > 0) l2 = static_cast<std::uint32_t>(val);
    sz = sizeof(val);
    if (sysctlbyname("hw.l3cachesize", &val, &sz, nullptr, 0) == 0 && val > 0) l3 = static_cast<std::uint32_t>(val);
#endif
}

std::pair<std::uint32_t, std::uint32_t> detect_cache_sizes() {
    std::uint32_t l1 = 0, l2 = 0, l3 = 0;
    detect_all_caches(l1, l2, l3);
    return {l1, l2};
}

std::uint32_t detect_l3_cache() {
    std::uint32_t l1 = 0, l2 = 0, l3 = 0;
    detect_all_caches(l1, l2, l3);
    return l3;
}

std::uint32_t detect_physical_cores() {
    std::uint32_t physical = 1;
    std::uint32_t logical = std::thread::hardware_concurrency();
#if defined(_WIN32)
    DWORD bufferSize = 0;
    GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_INFORMATION_RELATIONSHIP::RelationProcessorCore, nullptr, &bufferSize);
    if (bufferSize > 0) {
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX* buffer =
            reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(new char[bufferSize]);
        BOOL success = GetLogicalProcessorInformationEx(LOGICAL_PROCESSOR_INFORMATION_RELATIONSHIP::RelationProcessorCore,
            buffer, &bufferSize);
        if (success) {
            std::uint32_t count = 0;
            std::size_t offset = 0;
            while (offset < bufferSize) {
                SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX* info =
                    reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
                        reinterpret_cast<char*>(buffer) + offset);
                if (info->Relationship == LOGICAL_PROCESSOR_INFORMATION_RELATIONSHIP::RelationProcessorCore) {
                    count++;
                }
                offset += info->Size;
            }
            physical = count > 0 ? count : logical;
        }
        delete[] reinterpret_cast<char*>(buffer);  // Always delete
    }
#elif defined(__linux__)
    std::ifstream cpuinfo("/proc/cpuinfo");
    if (cpuinfo.is_open()) {
        std::string line;
        std::set<std::pair<std::uint32_t, std::uint32_t>> unique_cores;
        std::uint32_t cur_phys = 0;
        std::uint32_t cur_core = 0;
        bool has_phys = false;
        bool has_core = false;
        while (std::getline(cpuinfo, line)) {
            if (line.empty()) {
                if (has_phys || has_core) {
                    unique_cores.emplace(cur_phys, cur_core);
                    cur_phys = 0; cur_core = 0;
                    has_phys = false; has_core = false;
                }
                continue;
            }
            if (line.rfind("physical id", 0) == 0) {
                std::size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    try {
                        cur_phys = static_cast<std::uint32_t>(std::stoul(line.substr(colon + 1)));
                        has_phys = true;
                    } catch (...) {}
                }
            } else if (line.rfind("core id", 0) == 0) {
                std::size_t colon = line.find(':');
                if (colon != std::string::npos) {
                    try {
                        cur_core = static_cast<std::uint32_t>(std::stoul(line.substr(colon + 1)));
                        has_core = true;
                    } catch (...) {}
                }
            }
        }
        if (has_phys || has_core) {
            unique_cores.emplace(cur_phys, cur_core);
        }
        physical = unique_cores.empty() ? logical : static_cast<std::uint32_t>(unique_cores.size());
    }
#elif defined(__APPLE__)
    int phys = 0;
    size_t sz = sizeof(phys);
    if (sysctlbyname("hw.physicalcpu", &phys, &sz, nullptr, 0) == 0 && phys > 0) {
        physical = static_cast<std::uint32_t>(phys);
    } else {
        physical = logical;
    }
#else
    physical = logical;
#endif
    // On ARM, physical = logical (no SMT)
#if defined(__aarch64__)
    physical = logical;
#endif
    return std::max(1u, physical);
}

std::uint32_t detect_numa_nodes() {
    std::uint32_t nodes = 1;
#if defined(_WIN32)
    ULONG highestNode;
    if (GetNumaHighestNodeNumber(&highestNode)) {
        nodes = highestNode + 1;
    }
#elif defined(__linux__)
    struct stat st {};
    for (std::uint32_t i = 0; i < 256u; ++i) {
        std::string path = "/sys/devices/system/node/node" + std::to_string(i);
        if (stat(path.c_str(), &st) == 0) {
            nodes = i + 1u;
        } else {
            break;
        }
    }
#endif
    return nodes;
}

std::uint32_t detect_memory_channels() {
    return 0; // Unknown without SMBIOS/DMI privileges
}

std::uint32_t detect_memory_gen() {
    return 0; // Unknown without SMBIOS/DMI privileges
}

std::uint64_t get_linux_cgroup_limit() {
    // Cgroup v2
    std::ifstream v2("/sys/fs/cgroup/memory.max");
    if (v2.is_open()) {
        std::string val;
        v2 >> val;
        if (val != "max") {
            try { return std::stoull(val); } catch(...) {}
        }
    }
    // Cgroup v1
    std::ifstream v1("/sys/fs/cgroup/memory/memory.limit_in_bytes");
    if (v1.is_open()) {
        std::uint64_t limit = 0;
        if ((v1 >> limit) && limit < 0x7FFFFFFFFFFFF000ULL) return limit;
    }
    return 0;
}

std::uint64_t detect_total_ram() {
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<std::uint64_t>(status.ullTotalPhys);
    }
#elif defined(__linux__)
    uint64_t total = 0;
    std::ifstream meminfo("/proc/meminfo");
    if (meminfo.is_open()) {
        std::string line;
        while (std::getline(meminfo, line)) {
            if (line.find("MemTotal:") != std::string::npos) {
                std::stringstream ss(line.substr(line.find(':') + 1));
                uint64_t total_kb = 0;
                ss >> total_kb;
                total = total_kb * 1024ULL;
                break;
            }
        }
    }
    if (total == 0) {
        struct sysinfo info {};
        if (sysinfo(&info) == 0) {
            total = static_cast<std::uint64_t>(info.totalram) * info.mem_unit;
        }
    }
    uint64_t cgroup = get_linux_cgroup_limit();
    if (cgroup > 0 && (total == 0 || cgroup < total)) total = cgroup;
    return total;
#elif defined(__APPLE__)
    std::uint64_t memsize = 0;
    std::size_t sz = sizeof(memsize);
    if (sysctlbyname("hw.memsize", &memsize, &sz, nullptr, 0) == 0) {
        return memsize;
    }
#endif
    return 0;
}

std::uint64_t detect_available_ram() {
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) != 0) {
        return static_cast<std::uint64_t>(status.ullAvailPhys);
    }
#elif defined(__linux__)
    uint64_t available = 0;
    std::ifstream meminfo("/proc/meminfo");
    if (meminfo.is_open()) {
        std::string line;
        uint64_t free_kb = 0, buffers_kb = 0, cached_kb = 0;
        while (std::getline(meminfo, line)) {
            if (line.find("MemAvailable:") != std::string::npos) {
                std::stringstream ss(line.substr(line.find(':') + 1));
                uint64_t available_kb = 0;
                ss >> available_kb;
                available = available_kb * 1024ULL;
                break;
            }
            if (line.find("MemFree:") != std::string::npos) {
                std::stringstream ss(line.substr(line.find(':') + 1));
                ss >> free_kb;
            } else if (line.find("Buffers:") != std::string::npos) {
                std::stringstream ss(line.substr(line.find(':') + 1));
                ss >> buffers_kb;
            } else if (line.find("Cached:") != std::string::npos) {
                std::stringstream ss(line.substr(line.find(':') + 1));
                ss >> cached_kb;
            }
        }
        if (available == 0 && free_kb > 0) {
            available = (free_kb + buffers_kb + cached_kb) * 1024ULL;
        }
    }
    if (available == 0) {
        struct sysinfo info {};
        if (sysinfo(&info) == 0) {
            available = static_cast<std::uint64_t>(info.freeram + info.bufferram) * info.mem_unit;
        }
    }
    // Ajustar pelo cgroup se necessario
    uint64_t total = detect_total_ram();
    if (available > total) available = total;

    return available;
#elif defined(__APPLE__)
    vm_statistics64_data_t vmstat{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page_size = 4096;
    host_page_size(mach_host_self(), &page_size);
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vmstat), &count) == KERN_SUCCESS) {
        return static_cast<std::uint64_t>(vmstat.free_count + vmstat.inactive_count) * static_cast<std::uint64_t>(page_size);
    }
#endif
    return 0;
}

}  // namespace

HardwareInfo detect_hardware() {
    static std::once_flag init_once;
    static HardwareInfo cached;
    std::call_once(init_once, []() {
        const std::string brand = detect_cpu_brand();
        cached.cpu_vendor = parse_cpu_vendor(brand);
        cached.cpu_family = parse_cpu_family(brand);
        cached.cpu_model = parse_cpu_model(brand);

        cached.num_logical_cores = std::thread::hardware_concurrency();
        if (cached.num_logical_cores == 0) cached.num_logical_cores = 1;
#if defined(__linux__)
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        if (sched_getaffinity(0, sizeof(cpuset), &cpuset) == 0) {
            const int avail = CPU_COUNT(&cpuset);
            if (avail > 0 && static_cast<std::uint32_t>(avail) < cached.num_logical_cores) {
                cached.num_logical_cores = static_cast<std::uint32_t>(avail);
            }
        }
#endif
        cached.num_physical_cores = std::min(detect_physical_cores(), cached.num_logical_cores);
        cached.num_cores = cached.num_logical_cores;
        cached.is_smt_enabled = cached.num_logical_cores > cached.num_physical_cores;

        cached.ram_total = detect_total_ram();
        cached.memory_channels = detect_memory_channels();
        cached.memory_gen = detect_memory_gen();

        cached.features = detect_cpu_features();
        cached.isa_level = detect_isa_level(cached.features);

        auto cache = detect_cache_sizes();
        cached.l1_cache = cache.first;
        cached.l2_cache = cache.second;
        cached.l3_cache = detect_l3_cache();

        cached.is_numa = detect_numa_nodes() > 1;
    });

    HardwareInfo info = cached;
    info.ram_available = detect_available_ram();
    return info;
}

TuneProfile tune_for(const HardwareInfo& hardware, AutoTuneProfile profile, std::uint32_t requested_threads, std::uint32_t requested_table_k) {
    TuneProfile tune;
    
    // Base batch size by ISA level
    std::uint32_t base_batch = 256u;
    std::uint32_t isa_multiplier = 1u;
    
    if (hardware.features & cpu_ssse3) {
        base_batch = 256u;
        isa_multiplier = 1u;
    }
    if (hardware.features & cpu_sse4) {
        base_batch = 256u;
        isa_multiplier = 2u;
    }
    if (hardware.features & cpu_avx) {
        base_batch = 256u;
        isa_multiplier = 2u;
    }
    if (hardware.features & cpu_avx2) {
        base_batch = 512u;
        isa_multiplier = 4u;
    }
    if (hardware.features & cpu_avx512) {
        base_batch = 512u;
        isa_multiplier = 8u;
    }
    if (hardware.features & cpu_neon) {
        base_batch = 256u;
        isa_multiplier = 2u;
    }
    
    // Scale by L3 cache
    if (hardware.l3_cache >= (8u * 1024u * 1024u)) {
        base_batch = std::max(base_batch, 1024u);
    }
    
    // CPU-specific tuning adjustments
    float cpu_multiplier = 1.0f;
    if (hardware.cpu_family.find("Xeon") != std::string::npos ||
        hardware.cpu_family.find("EPYC") != std::string::npos ||
        hardware.cpu_family.find("Threadripper") != std::string::npos ||
        hardware.cpu_family.find("Neoverse") != std::string::npos ||
        hardware.cpu_family.find("Apple") != std::string::npos) {
        cpu_multiplier = 2.0f;
    } else if (hardware.cpu_family.find("Core i7") != std::string::npos ||
               hardware.cpu_family.find("Core i9") != std::string::npos ||
               hardware.cpu_family.find("Core Ultra") != std::string::npos ||
               hardware.cpu_family.find("Ryzen") != std::string::npos) {
        cpu_multiplier = 1.5f;
    }
    
    // Apply profile
    switch (profile) {
        case AutoTuneProfile::safe:
            tune.threads = std::max(1u, hardware.num_physical_cores / 2u);
            if (hardware.is_smt_enabled && hardware.cpu_vendor == "AuthenticAMD") {
                tune.threads = std::max(1u, hardware.num_physical_cores / 4u);
            }
            tune.batch_size = base_batch * isa_multiplier;
            break;
        case AutoTuneProfile::balanced:
            tune.threads = std::max(1u, hardware.num_physical_cores);
            tune.batch_size = base_batch * isa_multiplier * 2u;
            break;
        case AutoTuneProfile::max:
            tune.threads = std::max(1u, hardware.num_logical_cores);
            tune.batch_size = base_batch * isa_multiplier * 4u;
            break;
    }
    
    // Apply CPU-specific multiplier
    tune.batch_size = static_cast<std::uint32_t>(tune.batch_size * cpu_multiplier);
    
    if (requested_threads > 0) {
        tune.threads = requested_threads;
    }
    
    // Table size based on available RAM
    const std::uint64_t ram_gb = hardware.ram_available == 0 ? 0 : 
        hardware.ram_available / (1024ull * 1024ull * 1024ull);
    if (requested_table_k > 0) {
        tune.table_k = requested_table_k;
    } else if (ram_gb >= 64) {
        tune.table_k = 8192u;
    } else if (ram_gb >= 32) {
        tune.table_k = 4096u;
    } else if (ram_gb >= 16) {
        tune.table_k = 2048u;
    } else if (ram_gb >= 8) {
        tune.table_k = 1024u;
    } else {
        tune.table_k = 512u;
    }
    
    return tune;
}

bool pin_thread_to_core(std::uint32_t core_id) {
#if defined(_WIN32)
    if (core_id >= sizeof(DWORD_PTR) * 8u) return false;
    DWORD_PTR mask = static_cast<DWORD_PTR>(1) << core_id;
    return SetThreadAffinityMask(GetCurrentThread(), mask) != 0;
#elif defined(__linux__)
    if (core_id >= static_cast<std::uint32_t>(CPU_SETSIZE)) return false;
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(core_id, &cpuset);
    return pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset) == 0;
#else
    (void)core_id;
    return false;
#endif
}

bool pin_thread_to_node(std::uint32_t node_id) {
#if defined(_WIN32)
    GROUP_AFFINITY groupAffinity{};
    if (!GetNumaNodeProcessorMaskEx(static_cast<USHORT>(node_id), &groupAffinity) || groupAffinity.Mask == 0) {
        return false;
    }
    return SetThreadGroupAffinity(GetCurrentThread(), &groupAffinity, nullptr) != 0;
#elif defined(__linux__)
    std::ifstream cpulist("/sys/devices/system/node/node" + std::to_string(node_id) + "/cpulist");
    if (!cpulist.is_open()) return false;
    std::string spec;
    std::getline(cpulist, spec);
    if (spec.empty()) return false;
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    std::stringstream ss(spec);
    std::string token;
    bool any = false;
    while (std::getline(ss, token, ',')) {
        std::size_t dash = token.find('-');
        try {
            if (dash == std::string::npos) {
                std::uint32_t c = static_cast<std::uint32_t>(std::stoul(token));
                if (c < static_cast<std::uint32_t>(CPU_SETSIZE)) { CPU_SET(c, &cpuset); any = true; }
            } else {
                std::uint32_t a = static_cast<std::uint32_t>(std::stoul(token.substr(0, dash)));
                std::uint32_t b = static_cast<std::uint32_t>(std::stoul(token.substr(dash + 1)));
                for (std::uint32_t c = a; c <= b && c < static_cast<std::uint32_t>(CPU_SETSIZE); ++c) {
                    CPU_SET(c, &cpuset); any = true;
                }
            }
        } catch (...) {}
    }
    if (!any) return false;
    return pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset) == 0;
#else
    (void)node_id;
    return false;
#endif
}

void pin_all_threads(std::uint32_t num_threads) {
    for (std::uint32_t i = 0; i < num_threads; ++i) {
        pin_thread_to_core(i);
    }
}

// ============================================================
// HugePages Allocation
// ============================================================

void* allocate_huge_pages(std::size_t size_bytes) {
#if defined(__linux__)
    // Round up to 2MB boundary
    constexpr std::size_t kHugePageSize = 2 * 1024 * 1024;
    std::size_t aligned = (size_bytes + kHugePageSize - 1) & ~(kHugePageSize - 1);
    
    // Tentativa 1: MAP_HUGETLB (requer hugepages pré-alocadas no kernel)
    void* ptr = mmap(nullptr, aligned, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB, -1, 0);
    if (ptr != MAP_FAILED) return ptr;
    
    // Tentativa 2: mmap normal + madvise HUGEPAGE hint (Transparent Huge Pages)
    ptr = mmap(nullptr, aligned, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ptr != MAP_FAILED) {
        madvise(ptr, aligned, MADV_HUGEPAGE);
        return ptr;
    }
    
    return nullptr;
#elif defined(_WIN32)
    // Tentativa 1: MEM_LARGE_PAGES (requer SeLockMemoryPrivilege e tamanho múltiplo de GetLargePageMinimum())
    const SIZE_T lp_min = GetLargePageMinimum();
    if (lp_min > 0 && size_bytes >= 1024u * 1024u) {
        const SIZE_T lp_aligned = (size_bytes + lp_min - 1) & ~(lp_min - 1);
        void* ptr = VirtualAlloc(nullptr, lp_aligned,
                                 MEM_COMMIT | MEM_RESERVE | MEM_LARGE_PAGES, PAGE_READWRITE);
        if (ptr) return ptr;
    }

    // Tentativa 2: Alocação normal
    void* ptr = VirtualAlloc(nullptr, size_bytes,
                             MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    return ptr;
#else
    // Fallback: alocação alinhada padrão
    return std::aligned_alloc(64, ((size_bytes + 63) & ~std::size_t(63)));
#endif
}

void free_huge_pages(void* ptr, std::size_t size_bytes) {
    if (!ptr) return;
#if defined(__linux__)
    constexpr std::size_t kHugePageSize = 2 * 1024 * 1024;
    std::size_t aligned = (size_bytes + kHugePageSize - 1) & ~(kHugePageSize - 1);
    munmap(ptr, aligned);
#elif defined(_WIN32)
    (void)size_bytes;
    VirtualFree(ptr, 0, MEM_RELEASE);
#else
    (void)size_bytes;
    std::free(ptr);
#endif
}

}  // namespace bchaves::system