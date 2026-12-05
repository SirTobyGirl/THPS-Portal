# Android (THPS-Portal)

An SDL3 activity around the same engine (`libmain.so` is `engine/src/main.cpp`; the Rust FFI is cross-built by Corrosion for `aarch64-linux-android`).

Build: `scripts/build_android.sh` (debug) or `--release` (signed). It uses the toolchain in `~/android-toolchain` (JDK 17, SDK 35, NDK 27, CMake 3.31.6,
Gradle 8.13, SDL3 aar). Output: `release/THPS-Portal-android-arm64.apk`. `--install` pushes it over adb. Needs Android 10 (API 29) or newer, arm64.

**Game data, first start:** the app builds the game from your own disc. It opens a setup screen: press A (or tap) and choose the disc image of the first
Tony Hawk's Pro Skater, the **.bin** file, with the system file picker (not the .cue: the picker cannot reach the .bin beside it). The app reads the file in
place (no copy, no storage permission), builds the game package (`thps1.thpkg`, about 26 MB, in `Android/data/org.thpsportal/files/`) and starts the
start menu. It only accepts a THPS 1 disc and says so otherwise; `.chd` images are not supported. Keep the screen on while it builds. If a package is already
in that folder (built on a computer, with the Windows launcher or `thps-extract pack`) the setup screen is skipped.

Developer option (any platform): `thps_viewer out.thpkg --setup-disc <image> --skate` shows the same setup screen and builds from that path.

**Controls:** a gamepad (Bluetooth, USB, or a handheld's built-in controls): d-pad or left stick steer, Cross ollie, Square flip, Circle grab, Triangle grind,
L1 / R1 spin, **R2 fires a portal** (Orange first, then Blue). Tapping the screen also fires a portal while playing. Menus: d-pad or stick and Cross, Circle to go back, Start opens the pause menu; touch works too (tap the top third of the screen for up, the bottom third for down, the middle to select). There are no on-screen skating controls yet.

**Signing:** Android refuses an update signed with a different key. `scripts/build_android.sh --make-key` creates `~/android/thps-portal-release.keystore` and its
settings file (outside the repository; back both up). `versionName` / `versionCode` come from the workspace version in the root `Cargo.toml`.
