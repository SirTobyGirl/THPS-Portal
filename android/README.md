# Android (THPS-Portal)

An SDL3 activity around the same engine (`libmain.so` is `engine/src/main.cpp`; the Rust FFI is cross-built by Corrosion for `aarch64-linux-android`).

Build: `scripts/build_android.sh` (debug) or `--release` (signed). It uses the toolchain in `~/android-toolchain` (JDK 17, SDK 35, NDK 27, CMake 3.31.6,
Gradle 8.13, SDL3 aar). Output: `release/THPS-Portal-android-arm64.apk`. `--install` pushes it over adb. Needs Android 10 (API 29) or newer, arm64.

**Game data:** the app has no disc reader. Build `thps1.thpkg` on a computer from your own THPS 1 disc (the Windows launcher or `thps-extract pack`), then copy it to
`Android/data/org.thpsportal/files/` on the device (the folder appears after the first launch). The app starts straight into the Warehouse.

**Controls:** a gamepad (Bluetooth, USB, or a handheld's built-in controls): d-pad or left stick steer, Cross ollie, Square flip, Circle grab, Triangle grind,
L1 / R1 spin, **R2 fires a portal** (Orange first, then Blue). Tapping the screen also fires a portal. There are no on-screen skating controls yet.

**Signing:** Android refuses an update signed with a different key. `scripts/build_android.sh --make-key` creates `~/android/thps-portal-release.keystore` and its
settings file (outside the repository; back both up). `versionName` / `versionCode` come from the workspace version in the root `Cargo.toml`.
