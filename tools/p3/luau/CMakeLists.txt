cmake_minimum_required(VERSION 3.20)
# The restricted deterministic Luau profile (lane the interpreter work, B1 + E1): docs/p3/MODAPI-SCRIPT.md.
# Standalone, retail-free: cmake -S tools/p3/luau -B <dir>; tools/p3/luau/build.sh builds and checks one target.
# Two VMs from the same vendored Luau 0.744: the profile (LUAU_P3_PROFILE, third_party/luau_patches/0002) and, for the
# metering overhead measurement only, the unmodified upstream VM. Neither is linked into the game.
project(p3luau LANGUAGES C CXX)

get_filename_component(P3L_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(P3L_VENDOR "${P3L_ROOT}/third_party/luau")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "p3luau: clang/clang++ required (the qualified toolchains are clang 19 / llvm-mingw / NDK r27)")
endif()

# The number contract of the profile (N1): IEEE basic operations only. No FMA contraction, no fast-math, no x87
# (the i386 targets add -msse2 -mfpmath=sse through CMAKE_<LANG>_FLAGS; p3num.c refuses FLT_EVAL_METHOD != 0).
set(P3L_FP_FLAGS -ffp-contract=off -fno-fast-math -fno-associative-math -fno-reciprocal-math)
set(P3L_FLAGS -O2 -g1 ${P3L_FP_FLAGS} -ffunction-sections -fdata-sections)

function(p3l_luau suffix profile)
  set(libs)
  foreach(component Common Ast Bytecode Compiler VM)
    file(GLOB sources CONFIGURE_DEPENDS "${P3L_VENDOR}/${component}/src/*.cpp")
    add_library(p3l_${component}${suffix} STATIC ${sources})
    target_include_directories(p3l_${component}${suffix} PUBLIC "${P3L_VENDOR}/${component}/include")
    target_compile_options(p3l_${component}${suffix} PRIVATE ${P3L_FLAGS} -fno-rtti)
    target_compile_definitions(p3l_${component}${suffix} PRIVATE NDEBUG)
    if(profile)
      target_compile_definitions(p3l_${component}${suffix} PUBLIC LUAU_P3_PROFILE=1)
    endif()
  endforeach()
  target_link_libraries(p3l_Ast${suffix} PUBLIC p3l_Common${suffix})
  target_link_libraries(p3l_Bytecode${suffix} PUBLIC p3l_Common${suffix})
  target_link_libraries(p3l_Compiler${suffix} PUBLIC p3l_Ast${suffix} p3l_Bytecode${suffix})
  target_link_libraries(p3l_VM${suffix} PUBLIC p3l_Common${suffix})
  target_compile_options(p3l_VM${suffix} PRIVATE -fno-exceptions)
  target_compile_definitions(p3l_VM${suffix} PUBLIC LUA_USE_LONGJMP=1 "LUA_API=extern \"C\"")
  target_compile_definitions(p3l_Compiler${suffix} PUBLIC "LUACODE_API=extern \"C\"")
endfunction()

p3l_luau("" ON)
p3l_luau(_vanilla OFF)

# the deterministic number layer + the profile host
add_library(p3num STATIC "${P3L_ROOT}/src/platform/mod/script/p3num.c")
target_include_directories(p3num PUBLIC "${P3L_ROOT}/src/platform/mod/script")
target_compile_options(p3num PRIVATE ${P3L_FLAGS} -Wall -Wextra -Werror)

add_library(p3digest STATIC "${P3L_ROOT}/src/platform/content_digest.c")
target_include_directories(p3digest PUBLIC "${P3L_ROOT}/include")
target_compile_options(p3digest PRIVATE ${P3L_FLAGS})

add_library(p3script STATIC "${P3L_ROOT}/src/platform/mod/script/p3script.cpp")
target_include_directories(p3script PUBLIC "${P3L_ROOT}/src/platform/mod/script" PRIVATE "${P3L_VENDOR}/VM/src")
target_compile_options(p3script PRIVATE ${P3L_FLAGS} -Wall -Werror)
target_link_libraries(p3script PUBLIC p3num p3digest p3l_VM p3l_Compiler)
# p3num's functions are what the patched VM/Ast/Compiler call (p3n_floor, p3n_pow, p3n_str2d): link order
target_link_libraries(p3l_VM INTERFACE p3num)
target_link_libraries(p3l_Ast INTERFACE p3num)

add_executable(p3script_test "${P3L_ROOT}/tools/p3/tests/p3script_test.cpp")
target_compile_options(p3script_test PRIVATE ${P3L_FLAGS} -Wall)
target_link_libraries(p3script_test PRIVATE p3script p3num p3digest)

add_executable(p3script_bench_vanilla "${P3L_ROOT}/tools/p3/tests/p3script_bench_vanilla.cpp")
target_compile_options(p3script_bench_vanilla PRIVATE ${P3L_FLAGS})
target_link_libraries(p3script_bench_vanilla PRIVATE p3l_VM_vanilla p3l_Compiler_vanilla)

if(P3L_STATIC)
  target_link_options(p3script_test PRIVATE -static)
  target_link_options(p3script_bench_vanilla PRIVATE -static)
endif()
if(WIN32)
  set_target_properties(p3script_test p3script_bench_vanilla PROPERTIES SUFFIX ".exe")
endif()
