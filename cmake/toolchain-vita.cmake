# Cross toolchain for the PS Vita build (armv7-a, VFPv3/NEON, hard float) against VitaSDK.
#
#   export VITASDK=/usr/local/vitasdk
#   cmake -S . -B build-vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-vita.cmake \
#         -DP3_P4RW_DECOMP=... -DP3_P4RW_IZANAGI=... [-DP4_GUEST_FIXED_BASE=0xA0000000]
#
# Two compilers, one per side of the enum ABI: clang (the C compiler here) builds the game code (the rewritten mirror, the P4 RenderWare library and the clean
# layer through tools/port64, the tables) with 4-byte enums, as the decomp's layouts need; VitaSDK's GCC builds the platform layer
# (p3port and src/platform/vita, cmake/vita-port.cmake) with the SDK's short enums, as its prebuilt libraries were built. GCC also links. Needs SDL3 and kubridge
# from vdpm (`vdpm sdl3 kubridge`). Build steps: cmake/vita-flags.cmake, vita-libraries.cmake, vita-port.cmake, vita-link.cmake.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR armv7-a)
set(VITA TRUE)

if(NOT DEFINED ENV{VITASDK})
  message(FATAL_ERROR "the Vita build needs VITASDK set to the VitaSDK prefix (e.g. /usr/local/vitasdk)")
endif()
set(VITASDK "$ENV{VITASDK}")

find_program(_p4_vita_clang NAMES clang clang-21 REQUIRED)
set(CMAKE_C_COMPILER "${_p4_vita_clang}")
set(CMAKE_AR "${VITASDK}/bin/arm-vita-eabi-ar")
set(CMAKE_RANLIB "${VITASDK}/bin/arm-vita-eabi-ranlib")
# gen_port.py and tools/p3/p4rw_bind.py read the objects with these (ARM ELF names and relocations).
find_program(P4_NM NAMES llvm-nm llvm-nm-21 REQUIRED)
find_program(P4_OBJDUMP NAMES llvm-objdump llvm-objdump-21 REQUIRED)
find_program(P4_OBJCOPY NAMES llvm-objcopy llvm-objcopy-21 REQUIRED)

# The link is GCC's: VitaSDK's crt0, newlib and the SDK stub libraries, and the relocations (-Wl,-q) vita-elf-create needs.
set(CMAKE_C_LINK_EXECUTABLE "${VITASDK}/bin/arm-vita-eabi-gcc <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES>")

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH "${VITASDK}/arm-vita-eabi")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
