#!/usr/bin/env bash
# Build the static dependencies libuuu needs for Android (arm64-v8a):
# zstd, tinyxml2, libusb and bzip2.
#
# Usage: tools/android/deps.sh [--force]
# Output: $ANDROID_DEPS_PREFIX (default ~/android-tools/prefix-arm64-v8a)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ANDROID_TOOLS="${ANDROID_TOOLS:-$HOME/android-tools}"
NDK="${ANDROID_NDK_ROOT:-$ANDROID_TOOLS/android-ndk-r26b}"
TOOLCHAIN="$NDK/build/cmake/android.toolchain.cmake"
ABI="${ANDROID_ABI:-arm64-v8a}"
API="${ANDROID_PLATFORM:-24}"
PREFIX="${ANDROID_DEPS_PREFIX:-$ANDROID_TOOLS/prefix-$ABI}"
SRC="$ANDROID_TOOLS/src"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
FORCE=0
[[ "${1:-}" == "--force" ]] && FORCE=1

mkdir -p "$SRC" "$PREFIX"

need_build() { [[ $FORCE -eq 1 || ! -f "$PREFIX/lib/$1" ]]; }

cmake_build() {
    local name="$1" src="$2"
    shift 2
    cmake -S "$src" -B "$src/build-android" -G "Unix Makefiles" \
        -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
        -DANDROID_ABI="$ABI" -DANDROID_PLATFORM="android-$API" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" "$@"
    cmake --build "$src/build-android" -j "$JOBS"
    cmake --install "$src/build-android"
}

fetch() {
    local url="$1" out="$2"
    [[ -f "$out" ]] || curl -fL "$url" -o "$out"
}

# --- zstd ---
if need_build libzstd.a; then
    [[ -d "$SRC/zstd-1.5.6" ]] || {
        fetch https://github.com/facebook/zstd/releases/download/v1.5.6/zstd-1.5.6.tar.gz "$SRC/zstd.tgz"
        tar -xzf "$SRC/zstd.tgz" -C "$SRC"
    }
    cmake -S "$SRC/zstd-1.5.6/build/cmake" -B "$SRC/zstd-1.5.6/build-android" -G "Unix Makefiles" \
        -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
        -DANDROID_ABI="$ABI" -DANDROID_PLATFORM="android-$API" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_BUILD_SHARED=OFF
    cmake --build "$SRC/zstd-1.5.6/build-android" -j "$JOBS"
    cmake --install "$SRC/zstd-1.5.6/build-android"
fi

# --- tinyxml2 ---
if need_build libtinyxml2.a; then
    [[ -d "$SRC/tinyxml2-10.0.0" ]] || {
        fetch https://github.com/leethomason/tinyxml2/archive/refs/tags/10.0.0.tar.gz "$SRC/tinyxml2.tgz"
        tar -xzf "$SRC/tinyxml2.tgz" -C "$SRC"
    }
    cmake_build tinyxml2 "$SRC/tinyxml2-10.0.0" \
        -DBUILD_SHARED_LIBS=OFF -Dtinyxml2_BUILD_TESTING=OFF
fi

# --- libusb ---
if need_build libusb-1.0.a; then
    if [[ ! -d "$SRC/libusb-1.0.27" ]]; then
        fetch https://github.com/libusb/libusb/releases/download/v1.0.27/libusb-1.0.27.tar.bz2 "$SRC/libusb.tar.bz2"
        tar -xjf "$SRC/libusb.tar.bz2" -C "$SRC"
    fi
    cmake_build libusb "$SRC/libusb-1.0.27" \
        -DBUILD_SHARED_LIBS=OFF -DLIBUSB_BUILD_EXAMPLES=OFF \
        -DLIBUSB_BUILD_TESTS=OFF -DLIBUSB_BUILD_TESTING=OFF
fi

# --- bzip2 (no CMake build) ---
if need_build libbz2.a; then
    [[ -d "$SRC/bzip2-1.0.8" ]] || {
        fetch https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz "$SRC/bzip2.tgz"
        tar -xzf "$SRC/bzip2.tgz" -C "$SRC"
    }
    CC="$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android$API-clang"
    mkdir -p "$SRC/bzip2-build"
    for f in blocksort huffman crctable randtable compress decompress bzlib; do
        "$CC" -O2 -fPIC -D_FILE_OFFSET_BITS=64 -c "$SRC/bzip2-1.0.8/$f.c" -o "$SRC/bzip2-build/$f.o"
    done
    "$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-ar" rcs "$PREFIX/lib/libbz2.a" \
        "$SRC"/bzip2-build/{blocksort,huffman,crctable,randtable,compress,decompress,bzlib}.o
    cp "$SRC/bzip2-1.0.8/bzlib.h" "$PREFIX/include/"
fi

echo "Android deps ready in $PREFIX"
