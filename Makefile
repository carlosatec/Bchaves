# Bchaves: Bitcoin Performance Engine
# 
# Descrição: Sistema de build multi-alvo para Windows e Linux.
# 
# Repository: https://github.com/carlosatec/Bchaves
# Author:     Carlos
# License:    MIT (c) 2026

CXX ?= g++
ARCH_FLAGS :=
ifeq ($(ARCH),sse2)
  ARCH_FLAGS += -march=westmere -msse2 -mno-avx
else
  UNAME_M := $(shell uname -m)
  ifeq ($(UNAME_M),aarch64)
    ARCH_FLAGS += -march=armv8.2-a+crypto
  else
    ARCH_FLAGS += -march=native
  endif
endif
CXXFLAGS = -std=c++17 -O3 -flto -Wall -Wextra $(ARCH_FLAGS)
ROOT := $(shell pwd)
BUILD_DIR := $(ROOT)/build

ENGINE_SOURCES = \
	engine/address.cpp \
	engine/bsgs.cpp \
	engine/kangaroo.cpp \
	engine/app.cpp

COMMON_SOURCES = \
	core/bitcoin_format.cpp \
	core/base58.cpp \
	core/hash.cpp \
	core/secp256k1.cpp \
	core/adaptive_filter.cpp \
	core/adaptive_filter_avx2.cpp \
	core/adaptive_filter_avx512.cpp \
	core/adaptive_filter_sse4.cpp \
	core/adaptive_filter_neon.cpp \
	core/sha256-arm64.cpp \
	core/ripemd160-neon.cpp \
	system/checkpoint.cpp \
	system/cli.cpp \
	system/format.cpp \
	system/hardware.cpp \
	system/targets.cpp \
	system/io.cpp

COMMON_FLAGS = -I$(ROOT)

# modulos/ - empty templates for address, bsgs, kangaroo (to be implemented)

.PHONY: all address bsgs kangaroo test debug asan verify-formal clean

all: address bsgs kangaroo

address: $(BUILD_DIR)/address
bsgs: $(BUILD_DIR)/bsgs
kangaroo: $(BUILD_DIR)/kangaroo
test: $(BUILD_DIR)/crypto_test $(BUILD_DIR)/simd_test $(BUILD_DIR)/cuckoo_test $(BUILD_DIR)/stress_test $(BUILD_DIR)/e2e_test
	$(BUILD_DIR)/crypto_test
	$(BUILD_DIR)/simd_test
	$(BUILD_DIR)/cuckoo_test
	$(BUILD_DIR)/stress_test
	$(BUILD_DIR)/e2e_test

debug:
	rm -f $(BUILD_DIR)/address $(BUILD_DIR)/bsgs $(BUILD_DIR)/kangaroo
	$(MAKE) CXXFLAGS="-std=c++17 -g -O0 -Wall -Wextra -DDEBUG $(ARCH_FLAGS)" all

asan:
	rm -f $(BUILD_DIR)/crypto_test $(BUILD_DIR)/simd_test $(BUILD_DIR)/cuckoo_test $(BUILD_DIR)/stress_test $(BUILD_DIR)/e2e_test
	$(MAKE) CXXFLAGS="-std=c++17 -g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra $(ARCH_FLAGS)" test

verify-formal:
	@if command -v lake >/dev/null 2>&1; then \
		cd formal && lake build; \
	else \
		echo "[INFO] Lean 4 / lake nao encontrado no PATH; instale elan/lean4 para validar formal/."; \
	fi

$(BUILD_DIR)/address: modulos/address.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) modulos/address.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/bsgs: modulos/bsgs.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) modulos/bsgs.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/kangaroo: modulos/kangaroo.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) modulos/kangaroo.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/crypto_test: tests/crypto_test.cpp $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) tests/crypto_test.cpp $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/simd_test: tests/simd_test.cpp $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) tests/simd_test.cpp $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/cuckoo_test: tests/test_cuckoo_adaptive.cpp $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) tests/test_cuckoo_adaptive.cpp $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/stress_test: tests/stress_test.cpp $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) tests/stress_test.cpp $(COMMON_SOURCES) -o $@

$(BUILD_DIR)/e2e_test: tests/e2e_test.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) tests/e2e_test.cpp $(ENGINE_SOURCES) $(COMMON_SOURCES) -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR)
