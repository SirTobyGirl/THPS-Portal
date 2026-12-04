#!/usr/bin/env bash
# Slim gate for the sandbox base: Rust tests, the C++ / Rust FFI round trip, the headless skater and logic tests, and the GLES 3.0
# shader lint. No game data is needed. Exits non-zero if any step fails.
#   ./scripts/verify_slice.sh
# Optional (uses your own disc, never committed): THPS_TEST_PKG=/path/to/thps1.thpkg also runs the Warehouse physics, vert and session tests.
# THPS_SKIP_GL=1 skips the shader lint on a machine with no GLES 3.0 context at all (the lint otherwise runs on SDL's offscreen driver).
set -euo pipefail
cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"

echo "=== [1/4] Rust: tests and clippy ==="
cargo test
cargo clippy --all-targets -- -D warnings
# the launcher's logic (disc selection, build session, viewer arguments) without compiling its egui front end
cargo test -p thps-launcher --no-default-features
cargo clippy -p thps-launcher --no-default-features --all-targets -- -D warnings

echo "=== [2/4] C++ build (engine + FFI) ==="
GEN=(); command -v ninja >/dev/null 2>&1 && GEN=(-G Ninja)
RUSTARGS=()
# Corrosion v0.5.0 cannot parse newer rustup output: pass explicit tool paths.
if command -v rustup >/dev/null 2>&1; then RUSTARGS=(-DRust_COMPILER="$(rustup which rustc)" -DRust_CARGO="$(rustup which cargo)"); fi
cmake -S . -B "$BUILD_DIR" "${GEN[@]}" "${RUSTARGS[@]}" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --parallel

echo "=== [3/4] FFI round trip, headless skater / physics / HUD / sound / experiment-hook tests ==="
ctest --test-dir "$BUILD_DIR" --no-tests=error --output-on-failure
if [[ -n "${THPS_TEST_PKG:-}" ]]; then
  echo "--- real-package tests ($THPS_TEST_PKG) ---"
  for t in phys_warehouse vert_warehouse_headless session_headless trigger_spawn_headless; do
    echo "- $t"; "$BUILD_DIR/engine/$t" "$THPS_TEST_PKG"
  done
fi

echo "=== [4/4] GLES 3.0 shader lint ==="
if [[ "${THPS_SKIP_GL:-0}" == 1 ]]; then
  echo "skipped (THPS_SKIP_GL=1)"
else
  set +e
  SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-offscreen}" "$BUILD_DIR/engine/shader_check"
  rc=$?
  set -e
  if [[ $rc -eq 2 ]]; then echo "FAIL: no GLES 3.0 context here (set THPS_SKIP_GL=1 to skip the lint)"; exit 1; fi
  [[ $rc -eq 0 ]] || { echo "FAIL: shader lint"; exit 1; }
fi
echo "=== slice verified ==="
