cmake_minimum_required(VERSION 3.22)
project(thps_sandbox_base LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Corrosion 0.5.0 cannot parse the newer `rustup toolchain list --verbose` ("(active, default)") and then finds no rustc: use the rustup
# proxies as they are (they pick the right toolchain themselves).
set(Rust_RESOLVE_RUSTUP_TOOLCHAINS OFF CACHE BOOL "")

include(FetchContent)
FetchContent_Declare(
  Corrosion
  GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
  GIT_TAG v0.5.0)
FetchContent_MakeAvailable(Corrosion)

# Builds rust/thps-ffi (static lib exporting the thpkg-core + scene C ABI; cbindgen emits
# engine/include/thpkg_core.h and thps_ffi.h) and the thps-extract CLI.
corrosion_import_crate(MANIFEST_PATH Cargo.toml CRATES thps-ffi thps-extract)

add_library(thps_engine INTERFACE)
target_include_directories(thps_engine INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/engine/include)
# Corrosion normalises crate names: thps-ffi -> thps_ffi.
target_link_libraries(thps_engine INTERFACE thps_ffi)
# The cbindgen header is produced by the cargo build; make sure it exists before C++ compiles.
add_dependencies(thps_engine cargo-build_thps_ffi)

# 64-bit cleanliness guard for the whole tree.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "64-bit target required")
endif()

if(WIN32)
  # One self-contained exe: the C and C++ runtimes and winpthread are linked in (SDL3.dll stays beside it).
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static")
endif()

enable_testing()
add_executable(ffi_roundtrip tests/ffi/ffi_roundtrip.cpp)
target_link_libraries(ffi_roundtrip PRIVATE thps_engine)
target_compile_options(ffi_roundtrip PRIVATE -Wall -Wextra -Werror)
add_test(NAME ffi_roundtrip COMMAND ffi_roundtrip)

add_subdirectory(engine)
