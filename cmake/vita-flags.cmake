# The PS Vita build's flags (cmake/toolchain-vita.cmake; included by cmake/p3/050-flags.cmake): the fixed-base 64-bit guest-memory model (010-project.cmake) on armv7-a, with the
# guest block at P4_GUEST_FIXED_BASE reserved through kubridge (src/platform/vita/os_vita.c).
#
# Two compilers share these options (cmake/vita-port.cmake): clang builds the game code, VitaSDK's GCC the platform layer. A target that GCC compiles sets P4_VITA_GCC, and the
# clang-only options below are left out of its compile lines. -mthumb: in ARM mode clang predicates calls (`blne f`), which the assembler must relocate with
# R_ARM_JUMP24 and the Vita's loader applies as a plain `b<cond>` (docs/p3/bug-classes.md class 31); Thumb-2 calls are R_ARM_THM_CALL, as in the GCC-built layer.
# -fsigned-char: MIPS's char is signed and the decomp is written for that; VitaSDK's GCC already makes char signed.
set(P4_VITA_CLANG_TARGET --target=armv7a-none-eabihf -mthumb -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard "--sysroot=${VITASDK}/arm-vita-eabi"
  "-isystem${VITASDK}/arm-vita-eabi/include" -D__vita__=1 -fno-math-errno)
# GCC 15 defaults to C23, where `f()` declares no parameters; clang 21's default (and the decomp's dialect) is gnu17.
set(P4_TARGET_FLAGS "$<$<BOOL:$<TARGET_PROPERTY:P4_VITA_GCC>>:-std=gnu17>")
foreach(_p4_flag IN LISTS P4_VITA_CLANG_TARGET)
  list(APPEND P4_TARGET_FLAGS "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:P4_VITA_GCC>>>:${_p4_flag}>")
endforeach()
list(APPEND P4_TARGET_FLAGS -fsigned-char -DP4_PC=1 -ffp-contract=off -DP4_GUEST_FIXED_BASE=${P4_GUEST_FIXED_BASE} -DP4_GUEST_CHECK=1)
# __FILE__ names a file from the tree's root, not where the tree was built: assert keeps those strings in the package. The last matching option wins.
set(_p4_vita_prefix_maps "-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=" "-fmacro-prefix-map=${CMAKE_BINARY_DIR}/=" "-fmacro-prefix-map=${CMAKE_BINARY_DIR}/gen/=")
list(APPEND P4_TARGET_FLAGS ${_p4_vita_prefix_maps})
# vita-elf-create puts the SCE module data (about 5 KB of import tables) after the text segment, and fails when the 64 KiB-aligned data segment starts closer than that:
# __sce_headroom (VitaSDK's linker script) moves the data segment up by another 64 KiB boundary, whatever the text size.
set(P4_TARGET_LINK_FLAGS -Wl,-q -Wl,--defsym,__sce_headroom=0x2000)
set(P4_PORT_DEFINES _FILE_OFFSET_BITS=64)
set(P4_OS_SRC "${CMAKE_SOURCE_DIR}/src/platform/vita/os_vita.c")
set(P4_PS2RAM_LINK_FLAGS)
set(P4_PS2RAM_SRC)
# The 64-bit mirror and library steps (150-port64.cmake, 065-p4rw.cmake) rewrite and compile for this target; the layout oracle stays i386 (ARM EABI aligns double and long long
# to 8 bytes, as the oracle's -malign-double does). The P4 RenderWare library's units see this tree's guest.h first, as in the fixed-base Linux build (050-flags.cmake).
set(P4_PORT64_OPT "O2" CACHE STRING "optimisation level of the rewritten mirror: O0 (a quick compile check), O1, O2, O3")
set(P4_PORT64_JOBS "2" CACHE STRING "parallel rewrites/compiles of the mirror (the build keeps at most two compiles at once)")
set_property(GLOBAL APPEND PROPERTY JOB_POOLS port64=${P4_PORT64_JOBS})
list(JOIN P4_VITA_CLANG_TARGET " " _p4_vita_target)
list(JOIN _p4_vita_prefix_maps " " _p4_vita_prefix_maps)
set(P4_X64_TARGET "${_p4_vita_target} -fsigned-char -ffp-contract=off -DP4_GUEST_FIXED_BASE=${P4_GUEST_FIXED_BASE} -include ${CMAKE_SOURCE_DIR}/include/p4pc/guest.h ${_p4_vita_prefix_maps}")
set(P4_PORT64_ENV "${CMAKE_COMMAND}" -E env "PYTHONUTF8=1" "P4_PORT64_TARGET=${P4_X64_TARGET}")
