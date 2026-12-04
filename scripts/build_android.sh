#!/usr/bin/env bash
# build_android.sh [--release] [--install] [--make-key]
# Builds the Android APK with the shared toolchain in ~/android-toolchain (JDK 17, SDK 35, NDK 27, CMake 3.31.6, Gradle 8.13, SDL3 aar)
# and copies it to release/THPS-Portal-android-arm64.apk (release) or dist/THPS-Portal-debug.apk (debug). .
#   --release   a release build, signed with the key described in ~/android/thps-portal-signing.properties (unsigned without it)
#   --make-key  creates that key (once; refuses to overwrite). BACK IT UP: updates must be signed with the same key forever.
#   --install   adb install -r the result
set -euo pipefail
cd "$(dirname "$0")/.."
TC="${ANDROID_TOOLCHAIN:-$HOME/android-toolchain}"
VARIANT=debug; INSTALL=0; MAKEKEY=0
for a in "$@"; do case "$a" in --release) VARIANT=release;; --install) INSTALL=1;; --make-key) MAKEKEY=1;; *) echo "unknown argument $a" >&2; exit 2;; esac; done
export JAVA_HOME="$TC/jdk17" ANDROID_HOME="$TC/android-sdk" ANDROID_SDK_ROOT="$TC/android-sdk" GRADLE_USER_HOME="$TC/gradle-home"
export PATH="$JAVA_HOME/bin:$HOME/.cargo/bin:$PATH"
KEYDIR="$HOME/android"; KS="$KEYDIR/thps-portal-release.keystore"; PROPS="$KEYDIR/thps-portal-signing.properties"
if [ "$MAKEKEY" = 1 ]; then
  [ -e "$KS" ] || [ -e "$PROPS" ] && { echo "a key already exists ($KS): not overwriting" >&2; exit 1; }
  mkdir -p "$KEYDIR"; pass="$(head -c 24 /dev/urandom | base64 | tr -d '/+=' | head -c 24)"
  keytool -genkeypair -keystore "$KS" -alias thps-portal -keyalg RSA -keysize 4096 -validity 36500 -storepass "$pass" -keypass "$pass" -dname "CN=THPS-Portal"
  printf 'storeFile=%s\nstorePassword=%s\nkeyAlias=thps-portal\nkeyPassword=%s\n' "$KS" "$pass" "$pass" > "$PROPS"; chmod 600 "$PROPS" "$KS"
  echo "key created: $KS (settings in $PROPS). Back both up."; exit 0
fi
mkdir -p android/app/libs
[ -f android/app/libs/SDL3-3.4.16.aar ] || unzip -q -o -j "$TC/downloads/SDL3-devel-3.4.16-android.zip" SDL3-3.4.16.aar -d android/app/libs
printf 'sdk.dir=%s\n' "$ANDROID_HOME" > android/local.properties
rustup target add aarch64-linux-android >/dev/null
# the Rust FFI (ring, for TLS) is compiled by cargo through Corrosion: give cargo the NDK's clang for the target
NDKBIN="$ANDROID_HOME/ndk/27.0.12077973/toolchains/llvm/prebuilt/linux-x86_64/bin"
export CC_aarch64_linux_android="$NDKBIN/aarch64-linux-android29-clang" AR_aarch64_linux_android="$NDKBIN/llvm-ar"
export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$NDKBIN/aarch64-linux-android29-clang"
task=assembleDebug; [ "$VARIANT" = release ] && task=assembleRelease
(cd android && "$TC/gradle-8.13/bin/gradle" --no-daemon ":app:$task")
out=android/app/build/outputs/apk/$VARIANT
apk="$(ls "$out"/*.apk | head -1)"
if [ "$VARIANT" = release ]; then
  mkdir -p release
  if [[ "$apk" == *unsigned* ]]; then echo "WARNING: unsigned release (run --make-key first); the updater cannot install an unsigned APK" >&2; fi
  cp "$apk" release/THPS-Portal-android-arm64.apk; apk=release/THPS-Portal-android-arm64.apk
else mkdir -p dist; cp "$apk" dist/THPS-Portal-debug.apk; apk=dist/THPS-Portal-debug.apk; fi
echo "built $apk"
[ "$INSTALL" = 1 ] && "$ANDROID_HOME/platform-tools/adb" install -r "$apk"
true
