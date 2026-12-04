# THPS sandbox engine: SDL3 + GLES 3.0 viewer, deterministic skater physics, collision, sound and HUD.
find_package(SDL3 CONFIG REQUIRED)
find_library(GLES3_LIBRARY NAMES GLESv2 GLESv3 REQUIRED)

# Some toolchains do not search the host /usr/include. Append it as a last resort (-idirafter) so GLES3 headers resolve without
# shadowing the toolchain's own headers.
include(CheckIncludeFileCXX)
check_include_file_cxx("GLES3/gl3.h" HAVE_GLES3_HEADERS)
set(GLES3_EXTRA_FLAGS "")
if(NOT HAVE_GLES3_HEADERS)
  find_path(GLES3_INCLUDE_DIR GLES3/gl3.h PATHS /usr/include /usr/local/include REQUIRED)
  set(GLES3_EXTRA_FLAGS "SHELL:-idirafter ${GLES3_INCLUDE_DIR}")
endif()

# Embed shaders/*.vert|frag into a generated header so the viewer has no runtime file dependency.
set(SHADER_DIR ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/shaders_embedded.h)
file(READ ${SHADER_DIR}/level.vert SHADER_LEVEL_VERT)
file(READ ${SHADER_DIR}/level.frag SHADER_LEVEL_FRAG)
file(READ ${SHADER_DIR}/debug.vert SHADER_DEBUG_VERT)
file(READ ${SHADER_DIR}/debug.frag SHADER_DEBUG_FRAG)
file(READ ${SHADER_DIR}/text.vert SHADER_TEXT_VERT)
file(READ ${SHADER_DIR}/text.frag SHADER_TEXT_FRAG)
file(WRITE ${SHADER_HEADER}
"// Generated from shaders/*. DO NOT EDIT.\n#pragma once\nnamespace thps::shaders {\n"
"inline constexpr const char* kLevelVert = R\"GLSL(${SHADER_LEVEL_VERT})GLSL\";\n"
"inline constexpr const char* kLevelFrag = R\"GLSL(${SHADER_LEVEL_FRAG})GLSL\";\n"
"inline constexpr const char* kDebugVert = R\"GLSL(${SHADER_DEBUG_VERT})GLSL\";\n"
"inline constexpr const char* kDebugFrag = R\"GLSL(${SHADER_DEBUG_FRAG})GLSL\";\n"
"inline constexpr const char* kTextVert = R\"GLSL(${SHADER_TEXT_VERT})GLSL\";\n"
"inline constexpr const char* kTextFrag = R\"GLSL(${SHADER_TEXT_FRAG})GLSL\";\n}\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SHADER_DIR}/level.vert ${SHADER_DIR}/level.frag
  ${SHADER_DIR}/debug.vert ${SHADER_DIR}/debug.frag ${SHADER_DIR}/text.vert ${SHADER_DIR}/text.frag)

# Deterministic skater physics (no GL, no SDL). Compiled without FMA contraction so the few floating-point steps (rail query only)
# are identical across compilers.
add_library(thps_physics STATIC
  src/physics/fixed.cpp
  src/physics/collision.cpp
  src/physics/skater.cpp
  src/physics/props.cpp
  src/physics/pose.cpp
  src/physics/scoring.cpp
  src/physics/particles.cpp
  src/physics/hud.cpp
  src/physics/sfx_events.cpp
  src/physics/camera.cpp)
target_include_directories(thps_physics PUBLIC src)
target_compile_options(thps_physics PRIVATE -Wall -Wextra -Werror -ffp-contract=off)

add_library(thps_engine_core STATIC
  src/png.cpp
  src/scene.cpp
  src/character.cpp
  src/skate_session.cpp
  src/hud_draw.cpp
  src/gamepad.cpp
  src/scene_objects.cpp
  src/audio/mixer.cpp
  src/audio/audio_out.cpp
  src/renderer.cpp)
target_include_directories(thps_engine_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(thps_engine_core PUBLIC thps_engine thps_physics SDL3::SDL3 ${GLES3_LIBRARY})
target_compile_options(thps_engine_core PUBLIC ${GLES3_EXTRA_FLAGS})
target_compile_options(thps_engine_core PRIVATE -Wall -Wextra -Werror)

# Experiments (src/experiments/): every .cpp dropped in that folder is compiled into the viewer and registers itself with
# THPS_REGISTER_EXPERIMENT (see src/experiments/experiment_hook.h). Core engine files never need to change.
file(GLOB THPS_EXPERIMENT_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/experiments/*.cpp)
add_executable(thps_viewer src/main.cpp ${THPS_EXPERIMENT_SOURCES})
target_link_libraries(thps_viewer PRIVATE thps_engine_core)
target_compile_options(thps_viewer PRIVATE -Wall -Wextra -Werror)

# ---- tests ----
function(thps_test name)
  add_executable(${name} tests/${name}.cpp)
  target_link_libraries(${name} PRIVATE ${ARGN})
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
endfunction()

# Pure physics and logic (no disc, no renderer): worked examples of the clean-room format specs.
foreach(t camera_headless physics_headless feel_headless grind_headless props_headless pose_headless particles_headless sfx_headless)
  thps_test(${t} thps_physics)
  add_test(NAME physics_${t} COMMAND ${t})
endforeach()
foreach(t hud_headless mixer_headless gamepad_headless vert_headless)
  thps_test(${t} thps_engine_core)
  add_test(NAME ${t} COMMAND ${t})
endforeach()

# The experiment hook interface (header only, no disc, no GL).
thps_test(experiment_hook_headless thps_physics)
target_include_directories(experiment_hook_headless PRIVATE src)
add_test(NAME experiment_hook_headless COMMAND experiment_hook_headless)

# Real-disc tests: run by hand with a user-built package (`thps-extract pack`), not part of ctest.
foreach(t phys_warehouse vert_warehouse_headless session_headless trigger_spawn_headless)
  thps_test(${t} thps_physics thps_engine_core)
endforeach()

# FFI round-trip of the Rust scene pipeline using a synthetic package generated by the Rust CLI (no disc).
add_executable(ffi_scene tests/ffi_scene.cpp)
target_link_libraries(ffi_scene PRIVATE thps_engine)
target_compile_options(ffi_scene PRIVATE -Wall -Wextra -Werror)
add_test(NAME ffi_make_fixture COMMAND thps-extract make-fixture ${CMAKE_CURRENT_BINARY_DIR}/fixture.thpkg)
add_test(NAME ffi_scene COMMAND ffi_scene ${CMAKE_CURRENT_BINARY_DIR}/fixture.thpkg)
set_tests_properties(ffi_make_fixture PROPERTIES FIXTURES_SETUP thps_fixture)
set_tests_properties(ffi_scene PROPERTIES FIXTURES_REQUIRED thps_fixture)

# GLES 3.0 shader lint (needs a GLES 3.0 context: exit code 2 = none available, treated as a skip by scripts/verify_slice.sh).
add_executable(shader_check tests/shader_check.cpp)
target_link_libraries(shader_check PRIVATE thps_engine_core)
target_compile_options(shader_check PRIVATE -Wall -Wextra -Werror)
