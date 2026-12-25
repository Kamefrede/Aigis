# The capture replay VPK (design-capture-replay.md section 3): GXM only, no SDL3, no game code. Every file touches SDK enums, so GCC builds
# all of it (research/vita-port-lessons.md "Build"), with the Vita build's link flags (cmake/vita-flags.cmake).
#   cmake -S tools/p3vita/replay -B build-replay -G Ninja -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake && ninja -C build-replay
cmake_minimum_required(VERSION 3.20)
project(p3replay C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "P3 replay")
set(VITA_TITLEID "P3RP00001")
set(VITA_VERSION "01.00")

set(GXM ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/render/gxm)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "VITASDK=${VITASDK}" "${CMAKE_CURRENT_SOURCE_DIR}/../build-shacccg-ext.sh" OUTPUT_VARIABLE SHACCCG_EXT
  OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY) # the game's, not VitaSDK's
add_executable(p3replay main.c ${GXM}/gxm.c ${GXM}/png.c)
target_compile_definitions(p3replay PRIVATE P3GXM_BENCH=1)
target_compile_options(p3replay PRIVATE -std=gnu17 -O2 -Wall -Wextra -I${CMAKE_CURRENT_SOURCE_DIR}/../../../src/render/packet -I${GXM} -I${SHACCCG_EXT}/include)
# -q keeps relocations (the loader may place the ELF anywhere); __sce_headroom as cmake/vita-flags.cmake explains.
target_link_options(p3replay PRIVATE -Wl,-q -Wl,--defsym,__sce_headroom=0x2000)
target_link_libraries(p3replay SceGxm_stub SceDisplay_stub "${SHACCCG_EXT}/lib/libSceShaccCgExt.a" SceShaccCg_stub taihen_stub SceKernelModulemgr_stub SceSysmodule_stub SceKernelThreadMgr_stub SceLibKernel_stub m)

vita_create_self(eboot.bin p3replay UNSAFE)
vita_create_vpk(p3replay.vpk ${VITA_TITLEID} eboot.bin VERSION ${VITA_VERSION} NAME ${VITA_APP_NAME})
