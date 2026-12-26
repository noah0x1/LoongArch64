BN_APP     ?= /Applications/Binary Ninja.app
BN_API     ?= third_party
LLVM_MC    ?= llvm-mc
PLUGIN_DIR ?= $(HOME)/Library/Application Support/Binary Ninja/plugins
ARCHS      ?= -arch arm64 -arch x86_64

CXXFLAGS    ?= -O2
LA_CXXFLAGS := -std=c++20 -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -Wall -Wextra \
               -mmacosx-version-min=11.0 $(ARCHS) -Iinclude -isystem $(BN_API)
LA_LDFLAGS  := -dynamiclib -mmacosx-version-min=11.0 $(ARCHS) -undefined dynamic_lookup

SRC    := $(wildcard src/*.cpp)
OBJ    := $(patsubst src/%.cpp,build/%.o,$(SRC))
TARGET := build/libarch_la64.dylib
HDRS   := include/la64.hpp include/la64_bn.hpp $(BN_API)/binaryninjacore.h

.PHONY: all install uninstall header prebuilt test test-lift clean distclean

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(LA_LDFLAGS) $(LDFLAGS) -o $@ $(OBJ)
	@echo "built: $@"

build/%.o: src/%.cpp $(HDRS) | build
	$(CXX) $(LA_CXXFLAGS) $(CXXFLAGS) -c $< -o $@

build:
	mkdir -p build

third_party/binaryninjacore.h:
	$(MAKE) header

header:
	@rev=$$(grep -oE '[0-9a-f]{40}' "$(BN_APP)/Contents/Resources/api_REVISION.txt" 2>/dev/null | head -n 1); \
	if [ -z "$$rev" ]; then \
		echo "No commit hash found in $(BN_APP)/Contents/Resources/api_REVISION.txt."; \
		echo "Set BN_APP=/path/to/Binary Ninja.app or BN_API=/path/to/binaryninja-api."; \
		exit 1; \
	fi; \
	mkdir -p third_party; \
	curl -fsSL -o third_party/binaryninjacore.h \
		"https://raw.githubusercontent.com/Vector35/binaryninja-api/$$rev/binaryninjacore.h" && \
	echo "fetched binaryninjacore.h for binaryninja-api@$$rev, ABI version:" && \
	grep -m1 'define BN_CURRENT_CORE_ABI_VERSION' third_party/binaryninjacore.h

install: $(TARGET)
	mkdir -p "$(PLUGIN_DIR)"
	install -m 755 $(TARGET) "$(PLUGIN_DIR)/"
	@echo "installed to $(PLUGIN_DIR). Remove or disable the Python version of the plugin first!"

uninstall:
	rm -f "$(PLUGIN_DIR)/libarch_la64.dylib"

prebuilt:
	sh tools/build_prebuilt.sh

# Checks the disassembler against LLVM, needs llvm-mc but no Binary Ninja
test: | build
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Iinclude -o build/dump tests/dump.cpp src/decode.cpp src/ladis.cpp src/opcodes.cpp
	build/dump > build/dump.txt
	python3 tests/compare_llvm.py "$(LLVM_MC)" < build/dump.txt

# Calculates the lifted code and compares it with the expected results
test-lift: $(BN_API)/binaryninjacore.h | build
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Iinclude -isystem $(BN_API) -o build/lift_test tests/lift_test.cpp src/lift.cpp src/decode.cpp src/ladis.cpp src/opcodes.cpp
	build/lift_test

clean:
	rm -rf build

distclean: clean
	rm -rf third_party
