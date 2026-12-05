# THPS sandbox engine: SDL3 + GLES 3.0 viewer, deterministic skater physics, collision, sound and HUD.
find_package(SDL3 CONFIG REQUIRED)
if(ANDROID)
  set(GLES3_LIBRARY GLESv3)  # the NDK's libGLESv3 holds the ES 3.0 entry points (libGLESv2 only has ES 2.0)
elseif(WIN32)
  # Windows has no GLES library to link against (opengl32.dll exports GL 1.1 only). Every GL ES 3.0 function the engine calls is defined as a
  # trampoline resolved at run time through SDL_GL_GetProcAddress (scripts/gen_gl_shim.py), so one exe runs on any driver that offers an ES 3.0
  # context. The Khronos headers come from THPS_GLES_HEADERS (a folder holding GLES3/gl3.h, GLES3/gl3platform.h, GLES2/gl2platform.h, KHR/khrplatform.h).
  set(THPS_GLES_HEADERS "" CACHE PATH "folder with the Khronos GLES3 headers (Windows builds)")
  find_path(GLES3_INCLUDE_DIR GLES3/gl3.h HINTS ${THPS_GLES_HEADERS} REQUIRED)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(GL_SHIM ${CMAKE_CURRENT_BINARY_DIR}/generated/gl_shim.c)
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/generated)
  execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/gen_gl_shim.py ${GLES3_INCLUDE_DIR}/GLES3/gl3.h ${CMAKE_CURRENT_SOURCE_DIR}/src
                  OUTPUT_FILE ${GL_SHIM} RESULT_VARIABLE GL_SHIM_RC)
  if(NOT GL_SHIM_RC EQUAL 0)
    message(FATAL_ERROR "gen_gl_shim.py failed")
  endif()
  add_compile_definitions(GL_APICALL=)  # the gl* prototypes are plain functions (the shim defines them), never dllimport
  add_library(thps_gl_shim STATIC ${GL_SHIM})
  target_include_directories(thps_gl_shim PRIVATE ${GLES3_INCLUDE_DIR})
  target_link_libraries(thps_gl_shim PRIVATE SDL3::SDL3)
  set(GLES3_LIBRARY thps_gl_shim)
else()
  find_library(GLES3_LIBRARY NAMES GLESv2 GLESv3 REQUIRED)
endif()

# Some toolchains do not search the host /usr/include. Append it as a last resort (-idirafter) so GLES3 headers resolve without
# shadowing the toolchain's own headers.
include(CheckIncludeFileCXX)
check_include_file_cxx("GLES3/gl3.h" HAVE_GLES3_HEADERS)
set(GLES3_EXTRA_FLAGS "")
if(WIN32)
  set(GLES3_EXTRA_FLAGS "SHELL:-I${GLES3_INCLUDE_DIR}")
elseif(NOT HAVE_GLES3_HEADERS)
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
  src/setup_flow.cpp
  src/menu_flow.cpp
  src/menu_screen.cpp
  src/setup_screen.cpp
  src/audio/mixer.cpp
  src/audio/audio_out.cpp
  src/renderer.cpp)
target_include_directories(thps_engine_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(thps_engine_core PUBLIC thps_engine thps_physics SDL3::SDL3 ${GLES3_LIBRARY})
target_compile_options(thps_engine_core PUBLIC ${GLES3_EXTRA_FLAGS})
target_compile_options(thps_engine_core PRIVATE -Wall -Wextra -Werror)

# Experiments: one folder per experiment, src/experiments/<name>/. Every .cpp directly in that folder is compiled into an object library
# `exp_<name>` that the viewer links, so its THPS_REGISTER_EXPERIMENT registration is never dropped by the linker (see
# src/experiments/experiment_hook.h). Every tests/*_headless.cpp inside the folder becomes a ctest executable `exp_<name>_<test>` that links
# the same objects. Core engine files never need to change.
set(THPS_EXPERIMENT_OBJECTS "")
file(GLOB THPS_EXPERIMENT_DIRS CONFIGURE_DEPENDS LIST_DIRECTORIES true ${CMAKE_CURRENT_SOURCE_DIR}/src/experiments/*)
foreach(exp_dir ${THPS_EXPERIMENT_DIRS})
  if(IS_DIRECTORY ${exp_dir})
    get_filename_component(exp_name ${exp_dir} NAME)
    file(GLOB exp_srcs CONFIGURE_DEPENDS ${exp_dir}/*.cpp)
    if(exp_srcs)
      add_library(exp_${exp_name} OBJECT ${exp_srcs})
      target_link_libraries(exp_${exp_name} PUBLIC thps_engine_core)
      target_compile_options(exp_${exp_name} PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
      list(APPEND THPS_EXPERIMENT_OBJECTS $<TARGET_OBJECTS:exp_${exp_name}>)
      file(GLOB exp_tests CONFIGURE_DEPENDS ${exp_dir}/tests/*_headless.cpp)
      foreach(exp_test ${exp_tests})
        get_filename_component(exp_test_name ${exp_test} NAME_WE)
        add_executable(exp_${exp_name}_${exp_test_name} ${exp_test} $<TARGET_OBJECTS:exp_${exp_name}>)
        target_link_libraries(exp_${exp_name}_${exp_test_name} PRIVATE thps_engine_core)
        target_compile_options(exp_${exp_name}_${exp_test_name} PRIVATE -Wall -Wextra -Werror -ffp-contract=off)
        add_test(NAME exp_${exp_name}_${exp_test_name} COMMAND exp_${exp_name}_${exp_test_name})
      endforeach()
    endif()
  endif()
endforeach()
if(ANDROID)
  # SDL's Android activity loads libmain.so and calls SDL_main.
  add_library(thps_viewer SHARED src/main.cpp ${THPS_EXPERIMENT_OBJECTS})
  set_target_properties(thps_viewer PROPERTIES OUTPUT_NAME main)
  target_link_libraries(thps_viewer PRIVATE thps_engine_core log android)
else()
  add_executable(thps_viewer src/main.cpp ${THPS_EXPERIMENT_OBJECTS})
  target_link_libraries(thps_viewer PRIVATE thps_engine_core)
endif()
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
foreach(t hud_headless mixer_headless gamepad_headless vert_headless setup_flow_headless menu_flow_headless)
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
