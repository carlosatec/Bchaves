# Bchaves: Bitcoin Performance Engine
# 
# Descrição: Sistema de build multi-alvo para Windows e Linux.
# 
# Repository: https://github.com/carlosatec/Bchaves
# Author:     Carlos
# License:    MIT (c) 2026

CXX ?= g++
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)
ifeq ($(OS),Windows_NT)
  EXE := .exe
else
  EXE :=
endif

ARCH_FLAGS :=
ifeq ($(ARCH),sse2)
  ARCH_FLAGS += -march=x86-64 -msse2 -mno-avx
else
  ifneq (,$(filter aarch64 arm64,$(UNAME_M)))
    ARCH_FLAGS += -march=armv8.2-a+crypto
  else
    ARCH_FLAGS += -march=native
  endif
endif

IS_CLANG := $(findstring clang,$(shell $(CXX) --version 2>/dev/null))
ifneq ($(IS_CLANG),)
  LTO_FLAGS := -flto=thin
else ifeq ($(UNAME_S),Darwin)
  LTO_FLAGS := -flto=thin
else
  LTO_FLAGS := -flto=auto
endif

RELEASE_CXXFLAGS = -std=c++17 -O3 $(LTO_FLAGS) -pthread -funroll-loops -fomit-frame-pointer -Wall -Wextra $(ARCH_FLAGS)
CXXFLAGS ?= $(RELEASE_CXXFLAGS)
OBJ_MODE ?= release

ROOT := $(shell pwd)
BUILD_DIR := $(ROOT)/build
OBJ_DIR := $(BUILD_DIR)/obj/$(OBJ_MODE)$(if $(ARCH),-$(ARCH),)

ENGINE_SOURCES = \
	engine/address.cpp \
	engine/bsgs.cpp \
	engine/kangaroo.cpp \
	engine/app.cpp

SIMD_SOURCES :=
ifneq (,$(filter aarch64 arm64,$(UNAME_M)))
  SIMD_SOURCES += core/adaptive_filter_neon.cpp core/sha256-arm64.cpp core/ripemd160-neon.cpp
else ifneq (,$(findstring arm,$(UNAME_M)))
  SIMD_SOURCES += core/adaptive_filter_neon.cpp core/ripemd160-neon.cpp
else
  SIMD_SOURCES += core/adaptive_filter_avx2.cpp core/adaptive_filter_avx512.cpp core/adaptive_filter_sse4.cpp
endif

COMMON_SOURCES = \
	core/bitcoin_format.cpp \
	core/base58.cpp \
	core/hash.cpp \
	core/secp256k1.cpp \
	core/adaptive_filter.cpp \
	$(SIMD_SOURCES) \
	system/checkpoint.cpp \
	system/cli.cpp \
	system/format.cpp \
	system/hardware.cpp \
	system/targets.cpp \
	system/io.cpp

COMMON_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(COMMON_SOURCES))
ENGINE_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(ENGINE_SOURCES))
ALL_SRCS := modulos/address.cpp modulos/bsgs.cpp modulos/kangaroo.cpp \
            tests/crypto_test.cpp tests/simd_test.cpp tests/test_cuckoo_adaptive.cpp \
            tests/stress_test.cpp tests/e2e_test.cpp tests/test_crypto_arm64.cpp \
            $(ENGINE_SOURCES) $(COMMON_SOURCES)
DEPS := $(patsubst %.cpp,$(OBJ_DIR)/%.d,$(ALL_SRCS))

COMMON_FLAGS = -I$(ROOT)

.PHONY: all address bsgs kangaroo test debug asan pgo-gen pgo-use verify-formal clean

all: address bsgs kangaroo

address: $(BUILD_DIR)/address$(EXE)
bsgs: $(BUILD_DIR)/bsgs$(EXE)
kangaroo: $(BUILD_DIR)/kangaroo$(EXE)
test: $(BUILD_DIR)/crypto_test$(EXE) $(BUILD_DIR)/simd_test$(EXE) $(BUILD_DIR)/cuckoo_test$(EXE) $(BUILD_DIR)/stress_test$(EXE) $(BUILD_DIR)/e2e_test$(EXE) $(BUILD_DIR)/test_crypto_arm64$(EXE)
	$(BUILD_DIR)/crypto_test$(EXE)
	$(BUILD_DIR)/simd_test$(EXE)
	$(BUILD_DIR)/cuckoo_test$(EXE)
	$(BUILD_DIR)/stress_test$(EXE)
	$(BUILD_DIR)/e2e_test$(EXE)
	$(BUILD_DIR)/test_crypto_arm64$(EXE)

debug:
	rm -f $(BUILD_DIR)/address$(EXE) $(BUILD_DIR)/bsgs$(EXE) $(BUILD_DIR)/kangaroo$(EXE)
	$(MAKE) OBJ_MODE=debug CXXFLAGS="-std=c++17 -g -O0 -pthread -Wall -Wextra -DDEBUG $(ARCH_FLAGS)" all

asan:
	rm -f $(BUILD_DIR)/crypto_test$(EXE) $(BUILD_DIR)/simd_test$(EXE) $(BUILD_DIR)/cuckoo_test$(EXE) $(BUILD_DIR)/stress_test$(EXE) $(BUILD_DIR)/e2e_test$(EXE) $(BUILD_DIR)/test_crypto_arm64$(EXE)
	$(MAKE) OBJ_MODE=asan CXXFLAGS="-std=c++17 -g -O1 -pthread -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra $(ARCH_FLAGS)" test

pgo-gen:
	rm -rf $(BUILD_DIR)/pgo-data $(BUILD_DIR)/obj/pgo$(if $(ARCH),-$(ARCH),)
	rm -f $(BUILD_DIR)/address$(EXE) $(BUILD_DIR)/bsgs$(EXE) $(BUILD_DIR)/kangaroo$(EXE) $(BUILD_DIR)/crypto_test$(EXE) $(BUILD_DIR)/cuckoo_test$(EXE)
	mkdir -p $(BUILD_DIR)/pgo-data
	$(MAKE) OBJ_MODE=pgo CXXFLAGS="$(RELEASE_CXXFLAGS) -fprofile-generate=$(BUILD_DIR)/pgo-data" all $(BUILD_DIR)/crypto_test$(EXE) $(BUILD_DIR)/cuckoo_test$(EXE)
	$(BUILD_DIR)/crypto_test$(EXE)
	$(BUILD_DIR)/cuckoo_test$(EXE)
	printf '1BgGZ9tcN4rm9KBzDn7KprQz87SZ26SAMH\n' > $(BUILD_DIR)/pgo-data/addr.txt
	printf '0279BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798\n' > $(BUILD_DIR)/pgo-data/pk.txt
	$(BUILD_DIR)/address$(EXE) $(BUILD_DIR)/pgo-data/addr.txt -b 18 -t 2 --benchmark >/dev/null
	$(BUILD_DIR)/bsgs$(EXE) $(BUILD_DIR)/pgo-data/pk.txt -b 18 -t 2 --benchmark >/dev/null
	$(BUILD_DIR)/kangaroo$(EXE) $(BUILD_DIR)/pgo-data/pk.txt -b 26 -t 2 --max-ram 64MB --benchmark >/dev/null
	rm -f $(BUILD_DIR)/pgo-data/addr.txt $(BUILD_DIR)/pgo-data/pk.txt

pgo-use:
	rm -rf $(BUILD_DIR)/obj/pgo$(if $(ARCH),-$(ARCH),)
	rm -f $(BUILD_DIR)/address$(EXE) $(BUILD_DIR)/bsgs$(EXE) $(BUILD_DIR)/kangaroo$(EXE)
	$(MAKE) OBJ_MODE=pgo CXXFLAGS="$(RELEASE_CXXFLAGS) -fprofile-use=$(BUILD_DIR)/pgo-data -fprofile-correction" all

verify-formal:
	@if command -v lake >/dev/null 2>&1; then \
		cd formal && lake build; \
	else \
		echo "[INFO] Lean 4 / lake nao encontrado no PATH; instale elan/lean4 para validar formal/."; \
	fi

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) -MMD -MP -c $< -o $@

-include $(DEPS)

$(BUILD_DIR)/address$(EXE): $(OBJ_DIR)/modulos/address.o $(ENGINE_OBJS) $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/bsgs$(EXE): $(OBJ_DIR)/modulos/bsgs.o $(ENGINE_OBJS) $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/kangaroo$(EXE): $(OBJ_DIR)/modulos/kangaroo.o $(ENGINE_OBJS) $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/crypto_test$(EXE): $(OBJ_DIR)/tests/crypto_test.o $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/simd_test$(EXE): $(OBJ_DIR)/tests/simd_test.o $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/cuckoo_test$(EXE): $(OBJ_DIR)/tests/test_cuckoo_adaptive.o $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/stress_test$(EXE): $(OBJ_DIR)/tests/stress_test.o $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/e2e_test$(EXE): $(OBJ_DIR)/tests/e2e_test.o $(ENGINE_OBJS) $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR)/test_crypto_arm64$(EXE): $(OBJ_DIR)/tests/test_crypto_arm64.o $(COMMON_OBJS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(COMMON_FLAGS) $^ -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR)
