#!/usr/bin/env bash
# Build and sign the Android APK (arm64-v8a).
#
# Usage: tools/android/build.sh [--install] [--run]
#   --install  install the signed APK on the connected device/emulator
#   --run      --install + launch the main activity
#
# Requirements: Qt for Android in $QT_ANDROID, NDK in $ANDROID_NDK_ROOT,
# dependencies from tools/android/deps.sh, a debug keystore at
# ~/.android/uuu-gui-debug.keystore (alias "uuugui").
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

ANDROID_TOOLS="${ANDROID_TOOLS:-$HOME/android-tools}"
QT_ANDROID="${QT_ANDROID:-$ANDROID_TOOLS/Qt/6.10.1/android_arm64_v8a}"
QT_HOST_PATH="${QT_HOST_PATH:-/opt/homebrew/opt/qt}"   # same Qt version, host tools
ANDROID_NDK_ROOT="${ANDROID_NDK_ROOT:-$ANDROID_TOOLS/android-ndk-r26b}"
ANDROID_SDK_ROOT="${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}"
ANDROID_DEPS_PREFIX="${ANDROID_DEPS_PREFIX:-$ANDROID_TOOLS/prefix-arm64-v8a}"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-android}"
SDK_TOOLS="$ANDROID_SDK_ROOT/build-tools/36.1.0"
SYSROOT="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/darwin-x86_64/sysroot"
KEYSTORE="${KEYSTORE:-$HOME/.android/uuu-gui-debug.keystore}"
KEYSTORE_PASS="${KEYSTORE_PASS:-uuugui}"
KEY_ALIAS="${KEY_ALIAS:-uuugui}"
APK_OUT="$BUILD_DIR/uuu-gui-android-arm64.apk"
PACKAGE="org.uuu.flashtool"

# Java is needed by Gradle/androiddeployqt; Android Studio's JBR works fine.
if [[ -z "${JAVA_HOME:-}" && -d "/Applications/Android Studio.app/Contents/jbr/Contents/Home" ]]; then
    export JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
fi
[[ -n "${JAVA_HOME:-}" ]] && export PATH="$JAVA_HOME/bin:$PATH"

export ANDROID_SDK_ROOT ANDROID_NDK_ROOT ANDROID_HOME="$ANDROID_SDK_ROOT"
export ANDROID_DEPS_PREFIX
# Cross pkg-config: only the Android prefix, never host libraries.
export PKG_CONFIG_LIBDIR="$ANDROID_DEPS_PREFIX/lib/pkgconfig"
unset PKG_CONFIG_PATH

cmake -S "$ROOT" -B "$BUILD_DIR" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$QT_ANDROID/lib/cmake/Qt6/qt.toolchain.cmake" \
    -DQT_HOST_PATH="$QT_HOST_PATH" \
    -DQT_ANDROID_ABIS=arm64-v8a \
    -DQT_ANDROID_BUILD_ALL_ABIS=OFF \
    -DCMAKE_BUILD_TYPE=Release \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-24 \
    -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" \
    -DANDROID_NDK_ROOT="$ANDROID_NDK_ROOT" \
    -DANDROID_DEPS_PREFIX="$ANDROID_DEPS_PREFIX" \
    -DCMAKE_PREFIX_PATH="$QT_ANDROID;$ANDROID_DEPS_PREFIX" \
    -DBZIP2_INCLUDE_DIR="$ANDROID_DEPS_PREFIX/include" \
    -DBZIP2_LIBRARY_RELEASE="$ANDROID_DEPS_PREFIX/lib/libbz2.a" \
    -DZLIB_INCLUDE_DIR="$SYSROOT/usr/include" \
    -DZLIB_LIBRARY="$SYSROOT/usr/lib/aarch64-linux-android/24/libz.so"

cmake --build "$BUILD_DIR" --target apk -j "$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"

UNSIGNED="$BUILD_DIR/android-build/build/outputs/apk/release/android-build-release-unsigned.apk"
[[ -f "$UNSIGNED" ]] || { echo "APK not found: $UNSIGNED" >&2; exit 1; }

"$SDK_TOOLS/zipalign" -p -f 4 "$UNSIGNED" "$BUILD_DIR/aligned.apk"
"$SDK_TOOLS/apksigner" sign \
    --ks "$KEYSTORE" --ks-pass "pass:$KEYSTORE_PASS" --ks-key-alias "$KEY_ALIAS" \
    --out "$APK_OUT" "$BUILD_DIR/aligned.apk"
"$SDK_TOOLS/apksigner" verify "$APK_OUT"
rm -f "$BUILD_DIR/aligned.apk"

echo "Signed APK: $APK_OUT"

ADB="$ANDROID_SDK_ROOT/platform-tools/adb"
if [[ " $* " == *" --install "* || " $* " == *" --run "* ]]; then
    "$ADB" install -r "$APK_OUT"
fi
if [[ " $* " == *" --run "* ]]; then
    "$ADB" shell am force-stop "$PACKAGE"
    "$ADB" shell monkey -p "$PACKAGE" -c android.intent.category.LAUNCHER 1 >/dev/null
    echo "Launched $PACKAGE"
fi
