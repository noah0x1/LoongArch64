#!/bin/sh
# Builds native/abi*/libarch_la64.dylib as universal binaries (arm64 + x86_64).
# On a Mac this uses clang++. Elsewhere it cross-compiles with zig and llvm-lipo:
#   ZIG="python3 -m ziglang" LIPO=llvm-lipo sh tools/build_prebuilt.sh
set -eu
cd "$(dirname "$0")/.."
TAGS=${TAGS:-"stable/5.2.8722 stable/5.3.9757 stable/6.0.10601"}
ZIG=${ZIG:-}
LIPO=${LIPO:-lipo}
FLAGS="-std=c++20 -O2 -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -Wall -Wextra -Iinclude"

for tag in $TAGS; do
	w=build/prebuilt/$(echo "$tag" | tr / _)
	rm -rf "$w"
	mkdir -p "$w/api"
	curl -fsSL -o "$w/api/binaryninjacore.h" \
		"https://raw.githubusercontent.com/Vector35/binaryninja-api/refs/tags/$tag/binaryninjacore.h"
	abi=$(awk '/define BN_CURRENT_CORE_ABI_VERSION/ {print $3; exit}' "$w/api/binaryninjacore.h")
	for arch in arm64 x86_64; do
		if [ -n "$ZIG" ]; then
			cpu=$arch
			[ "$arch" = arm64 ] && cpu=aarch64
			cxx="$ZIG c++ -target $cpu-macos.11.0"
		else
			cxx="${CXX:-clang++} -arch $arch -mmacosx-version-min=11.0"
		fi
		mkdir -p "$w/$arch"
		$cxx $FLAGS -isystem "$w/api" -dynamiclib -undefined dynamic_lookup -Wl,-x \
			-Wl,-install_name,@rpath/libarch_la64.dylib -o "$w/$arch/libarch_la64.dylib" src/*.cpp
	done
	mkdir -p "native/abi$abi"
	$LIPO -create "$w/arm64/libarch_la64.dylib" "$w/x86_64/libarch_la64.dylib" -output "native/abi$abi/libarch_la64.dylib"
	echo "native/abi$abi/libarch_la64.dylib ($tag)"
done
