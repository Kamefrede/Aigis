# Targets: Linux i386 (clang -m32), 32-bit Windows (llvm-mingw i686-w64-mingw32, -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-win32.cmake), the 64-bit ones below (win64, Android, Linux x86-64).
# Port-owned code is built without -malign-double; the mirror gets it on p3decomp (070).
# _FILE_OFFSET_BITS must be set before any header (the -include below pulls in stdint.h) or CD offsets above 2 GiB truncate.
include("${CMAKE_SOURCE_DIR}/cmake/reproducible.cmake")
# The EE float rules (docs/porting.md "EE float mode"): one switch and one list of rewrites for every unit that carries them (070-mirror, 065-p4rw, 064-rwclean, 100-port, 150-port64).
option(P4_EE_FLOAT "rewrite add/sub/div/sqrt in the decomp mirror to the EE's arithmetic" ON)
set(P4_EE_FLOAT_OPS "div,sqrt,addhw" CACHE STRING "which rewrites tools/ee_float_cc.py applies to every unit that has the EE float rules (the mirror, the port natives, the P4 library and the clean layer): addhw = the host adder inline at every site on x86, AArch64 and ARM-with-VFP (the call elsewhere), add = the out-of-line p4pc_ee_add, addhwchk = addhw with every sum checked against the integer adder")
if(P4_WIN32 OR P4_WIN64)
  # Directory policy reaches every executable and DLL.
  p4_pe_reproducible_link_flags(P4_PE_REPRO_LINK_FLAGS)
  add_link_options(${P4_PE_REPRO_LINK_FLAGS})
  enable_language(ASM)
  # -mno-ms-bitfields: clang's MinGW targets default to the Microsoft bitfield layout (a bitfield of a different type starts a new storage unit);
  # MWCC packs them as the SysV/GCC layout does, and the decomp's struct-size asserts (FclShopDateBits...) say so.
  set(P4_TARGET_FLAGS -DP4_PC=1 -mfpmath=sse -msse2 -ffp-contract=off -D_FILE_OFFSET_BITS=64 -mno-ms-bitfields)
  if(P4_WIN64)
    # x86-64 has SSE2 and its own float defaults; -DP4_GUEST_CHECK=1: a host pointer that is not guest memory faults where P4_H2G meets it (include/p4pc/guest.h)
    set(P4_TARGET_FLAGS -DP4_PC=1 -ffp-contract=off -D_FILE_OFFSET_BITS=64 -mno-ms-bitfields -DP4_GUEST_CHECK=1)
  endif()
  if(P4_WIN64)
    # The 64-bit mirror and library steps (150-port64.cmake, 065-p4rw.cmake): the options and tools they share.
    set(P4_PORT64_OPT "O2" CACHE STRING "optimisation level of the rewritten mirror: O0 (a quick compile check), O1, O2, O3")
    set(P4_PORT64_JOBS "2" CACHE STRING "parallel rewrites/compiles of the mirror (the build keeps at most two compiles at once)")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS port64=${P4_PORT64_JOBS})
    # LLP64: `long` is 4 bytes as on the PS2; the layout assertions come from the i386 oracle. -mno-ms-bitfields as above, on both sides.
    set(P4_X64_TARGET "--target=x86_64-w64-mingw32 -mno-ms-bitfields")
    set(P4_X32_TARGET "--target=i686-w64-mingw32 -mno-ms-bitfields")
    set(P4_PORT64_ENV "${CMAKE_COMMAND}" -E env "PYTHONUTF8=1" "P4_PORT64_TARGET=${P4_X64_TARGET}" "P4_PORT32_TARGET=${P4_X32_TARGET}")
  endif()
  set(P4_TARGET_LINK_FLAGS)
  set(P4_PORT_DEFINES _FILE_OFFSET_BITS=64)
  set(P4_OS_SRC "${CMAKE_SOURCE_DIR}/src/platform/os/os_win32.c")
  # The exe image owns the PS2 RAM range (src/platform/os/win32_ps2ram.S): image base 0xF0000 with 64 KiB sections puts `.ps2ram`, forced to
  # be the first section, at 0x00100000. No ASLR and no base relocations, so the loader maps the exe exactly there or not at all.
  # 8 MiB of stack, as the Linux build has.
  file(WRITE "${CMAKE_BINARY_DIR}/ps2ram_layout.txt" ".ps2ram\n")
  set(P4_PS2RAM_LINK_FLAGS -Wl,--image-base=0xF0000 -Wl,--section-alignment=0x10000
    -Wl,--disable-dynamicbase -Wl,--disable-reloc-section -Wl,--stack=8388608
    "-Wl,--Xlink=/sectionlayout:${CMAKE_BINARY_DIR}/ps2ram_layout.txt")
  set(P4_PS2RAM_SRC "${CMAKE_SOURCE_DIR}/src/platform/os/win32_ps2ram.S")
  if(P4_WIN64)
    # 64-bit guest memory is one block the process allocates (p4_guest_init): no section at a fixed address, no fixed image base.
    set(P4_PS2RAM_LINK_FLAGS -Wl,--stack=8388608)
    set(P4_PS2RAM_SRC)
  endif()
  # pthread_mutex_* (src/movie/adx_dec.c): llvm-mingw's winpthreads linked statically, so there is no libwinpthread-1.dll to ship.
  link_libraries(-Wl,-Bstatic winpthread -Wl,-Bdynamic)
elseif(P4_VITA)
  include("${CMAKE_SOURCE_DIR}/cmake/vita-flags.cmake")
elseif(P4_ANDROID64)
  # Android arm64-v8a: the NDK's clang, bionic, position independent code (libmain.so is a shared library and Android refuses text relocations: the PS2 RAM and the retail data are not at
  # fixed addresses here, as in win64: the 64-bit guest-memory model). -fsigned-char: char is unsigned on AArch64 and MIPS's is signed, and the decomp is written for that.
  # -mno-outline-atomics: the libgcc helpers the outlined atomics call (__aarch64_ldadd4_rel) are not host functions the tables step knows. NDK r27's clang 18 makes `return;` in a non-void
  # function an error (-Wreturn-type); the decomp's flag files turn off the clang 20 spelling (-Wno-return-mismatch), which this clang does not know.
  set(P4_TARGET_FLAGS -DP4_PC=1 -ffp-contract=off -D_FILE_OFFSET_BITS=64 -DP4_GUEST_CHECK=1 -fPIC -fsigned-char -mno-outline-atomics -Wno-error=return-type -Wno-return-type)
  # The 64-bit mirror and library steps (150-port64.cmake, 065-p4rw.cmake): the options and tools they share with win64.
  set(P4_PORT64_OPT "O2" CACHE STRING "optimisation level of the rewritten mirror: O0 (a quick compile check), O1, O2, O3")
  set(P4_PORT64_JOBS "2" CACHE STRING "parallel rewrites/compiles of the mirror (the build keeps at most two compiles at once)")
  set_property(GLOBAL APPEND PROPERTY JOB_POOLS port64=${P4_PORT64_JOBS})
  # The target of the rewritten units and of the layout oracle: the NDK's own triple (aarch64-none-linux-android<api>), whose i686 twin keeps the vendor, OS and API suffix and replaces
  # only the architecture (the NDK has i686 headers, no glibc ones). Match the whole triple: older CMake regex engines re-anchor ^ at each remaining suffix.
  set(P4_X64_TRIPLE "${CMAKE_C_COMPILER_TARGET}")
  string(REGEX REPLACE "^[a-z0-9_]+-(.+)$" "i686-\\1" P4_X32_TRIPLE "${P4_X64_TRIPLE}")
  set(P4_X64_TARGET "--target=${P4_X64_TRIPLE} -fsigned-char -ffp-contract=off")
  set(P4_X32_TARGET "--target=${P4_X32_TRIPLE}")
  set(P4_PORT64_ENV "${CMAKE_COMMAND}" -E env "PYTHONUTF8=1" "P4_PORT64_TARGET=${P4_X64_TARGET}" "P4_PORT64_PIC=1" "P4_PORT32_TARGET=${P4_X32_TARGET}")
  set(P4_TARGET_LINK_FLAGS)
  set(P4_PORT_DEFINES _FILE_OFFSET_BITS=64)
  set(P4_OS_SRC "${CMAKE_SOURCE_DIR}/src/platform/os/os_posix.c")
  set(P4_PS2RAM_LINK_FLAGS)
  set(P4_PS2RAM_SRC)
elseif(P4_LINUX64)
  # Linux x86-64 (System V, LP64; -DP3_LINUX64=ON): clang for x86_64-linux-gnu, a position independent dynamic glibc executable. It must be a PIE: a non-PIE x86-64 image sits at 0x400000, inside the
  # first 64 MiB, where p4_h2g_slow (src/platform/guest.c) takes a host "pointer" for an offset (the SPU2 RAM allocator's addresses) and does not translate it: the first function pointer of the
  # executable's own image that was stored into guest memory came back as a word the function table does not know (the first Linux x86-64 run, rwc_registry.c). The guest block is mmap'ed,
  # nothing needs a fixed address. x86-64 has SSE2 and its own float defaults; char is signed as on i386. -DP4_GUEST_CHECK=1: a host pointer that is not guest memory faults where P4_H2G
  # meets it (include/p4pc/guest.h). The 64-bit mirror and library steps (150-port64.cmake, 065-p4rw.cmake) take their options from here, as in win64 and Android (P4_PORT64_PIC: the rewritten
  # units are compiled -fPIC, as in the Android build; the port's sources are -fPIE).
  set(P4_TARGET_FLAGS --target=x86_64-linux-gnu -m64 -DP4_PC=1 -ffp-contract=off -D_FILE_OFFSET_BITS=64 -DP4_GUEST_CHECK=1 -fPIE)
  set(P4_TARGET_LINK_FLAGS --target=x86_64-linux-gnu -m64 -pie)
  set(P4_PORT64_OPT "O2" CACHE STRING "optimisation level of the rewritten mirror: O0 (a quick compile check), O1, O2, O3")
  set(P4_PORT64_JOBS "2" CACHE STRING "parallel rewrites/compiles of the mirror (the build keeps at most two compiles at once)")
  set_property(GLOBAL APPEND PROPERTY JOB_POOLS port64=${P4_PORT64_JOBS})
  # The rewritten units are compiled for x86_64-linux-gnu; the layout assertions come from the i386 oracle (i386-linux-gnu -m32 -malign-double: tools/port64/unit64.py).
  set(P4_X64_TARGET "--target=x86_64-linux-gnu -m64")
  set(P4_X32_TARGET "--target=i386-linux-gnu")
  set(P4_PORT64_ENV "${CMAKE_COMMAND}" -E env "PYTHONUTF8=1" "P4_PORT64_TARGET=${P4_X64_TARGET}" "P4_PORT64_PIC=1" "P4_PORT32_TARGET=${P4_X32_TARGET}")
  set(P4_PORT_DEFINES _FILE_OFFSET_BITS=64)
  set(P4_OS_SRC "${CMAKE_SOURCE_DIR}/src/platform/os/os_posix.c")
  set(P4_PS2RAM_LINK_FLAGS)
  set(P4_PS2RAM_SRC)
else()
  # Linux i386 (clang -m32).
  set(P4_TARGET_FLAGS --target=i386-linux-gnu -m32 -DP4_PC=1 -mfpmath=sse -msse2 -ffp-contract=off -D_FILE_OFFSET_BITS=64)
  set(P4_TARGET_LINK_FLAGS --target=i386-linux-gnu -m32 -no-pie)
  # 64-bit file and time APIs for port-owned targets only: the mirror never calls host stat.
  set(P4_PORT_DEFINES _FILE_OFFSET_BITS=64 _TIME_BITS=64)
  set(P4_OS_SRC "${CMAKE_SOURCE_DIR}/src/platform/os/os_posix.c")
  set(P4_PS2RAM_LINK_FLAGS)
  set(P4_PS2RAM_SRC)
  if(P4_GUEST_FIXED_BASE)
    # The 64-bit guest-memory model at a fixed base (010-project.cmake): every unit sees the base (include/p4pc/guest.h), and P4_H2G faults on a host pointer that is not guest memory, as in
    # the other 64-bit builds. The mirror is rewritten for i386 itself, with the mirror's -malign-double (the layout oracle's). The P4 RenderWare library's units are rewritten against
    # Izanagi's include/, whose guest.h knows no fixed base: this tree's guest.h is included first, and the include guard they share keeps Izanagi's out.
    list(APPEND P4_TARGET_FLAGS -DP4_GUEST_FIXED_BASE=${P4_GUEST_FIXED_BASE} -DP4_GUEST_CHECK=1)
    set(P4_PORT64_OPT "O2" CACHE STRING "optimisation level of the rewritten mirror: O0 (a quick compile check), O1, O2, O3")
    set(P4_PORT64_JOBS "2" CACHE STRING "parallel rewrites/compiles of the mirror (the build keeps at most two compiles at once)")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS port64=${P4_PORT64_JOBS})
    set(P4_X64_TARGET "--target=i386-linux-gnu -m32 -malign-double -mfpmath=sse -msse2 -DP4_GUEST_FIXED_BASE=${P4_GUEST_FIXED_BASE} -include ${CMAKE_SOURCE_DIR}/include/p4pc/guest.h")
    set(P4_PORT64_ENV "${CMAKE_COMMAND}" -E env "PYTHONUTF8=1" "P4_PORT64_TARGET=${P4_X64_TARGET}")
  endif()
endif()
option(P4PC_GLES "Default to the OpenGL ES 3.0 renderer path instead of desktop OpenGL 3.3 core" ON)
if(P4PC_GLES)
  list(APPEND P4_PORT_DEFINES P4PC_GL_API_ES_DEFAULT=1)
endif()
if(NOT P4_EE_FLOAT)
  # native floats: every direct call of an EE float helper becomes the native operation (include/p4pc/native_float.h), and the launchers
  # rewrite the division and the square root only: they are to nearest on the EE and toward zero on the game thread, where a quotient that
  # should be whole came out one step under and a clip of 44 frames never reached its last one
  set(P4_EE_FLOAT_OPS "divnear,sqrtnear")
  # -fno-math-errno (the Vita target has it already): sqrtf is the instruction, with no errno fallback call to the host libm, which
  # tools/gen_port.py refuses in a decomp unit (libc_rename.h's rwSqrtMacro, which the EE rewrite used to turn into p4pc_ee_sqrt)
  list(APPEND P4_TARGET_FLAGS -fno-math-errno -include "${CMAKE_SOURCE_DIR}/include/p4pc/native_float.h")
  if(P4_PORT64_ENV)
    list(TRANSFORM P4_PORT64_ENV REPLACE "^(P4_PORT(64|32)_TARGET=.*)$" "\\1 -fno-math-errno -include ${CMAKE_SOURCE_DIR}/include/p4pc/native_float.h")
  endif()
endif()
add_compile_options(${P4_TARGET_FLAGS})
set(P4_OPT "O2" CACHE STRING "optimisation level of every unit: O0, O1, O2, O3")
set(P4_DEBUG_INFO "g1" CACHE STRING "debug info of every unit: g (full), g1 (line tables), empty (none)")
add_compile_options(-${P4_OPT} -fno-strict-aliasing -fwrapv -fno-omit-frame-pointer)
if(P4_DEBUG_INFO)
  add_compile_options(-${P4_DEBUG_INFO})
endif()
include_directories("${CMAKE_SOURCE_DIR}/include")
# The forced include is C-only: the Windows build also assembles win32_ps2ram.S.
add_compile_options("$<$<COMPILE_LANGUAGE:C>:SHELL:-include p4pc/compat.h>")
if(NOT P4_ANDROID64 AND NOT P4_LINUX64)
  add_compile_options(-fno-pic)
endif()
add_link_options(${P4_TARGET_LINK_FLAGS})
set(P4_AUTO_INIT_ARGS)
# Deterministic memory (docs/p3/bug-classes.md classes 25 and 26; the default since 2026-12-07): every local of the mirror starts as zero, so a read of a stack variable that the
# game never wrote sees the same value on every target (i386: -ftrivial-auto-var-init=zero on the decomp units, 070-mirror.cmake; x64: unit64.py --auto-init, and the p4rw / rwclean
# units of the x64 build too). The heap side is P4PC_HEAP_ZERO (ee_heap.c, on unless =0). -DP3_AUTO_INIT=none builds the old, history-dependent mirror (an A/B build; stale stack
# bytes then steer fights on win64 and win32: `gc`, `l10bt`); -DP3_AUTO_INIT=pattern is the diagnostic flavour. The older spelling -DP4_AUTO_INIT=zero|pattern still works and wins.
set(P3_AUTO_INIT "zero" CACHE STRING "deterministic memory: zero (default), pattern or none: -ftrivial-auto-var-init of the mirror units (i386 and rewritten x64) and the x64 p4rw units")
set(P4_AUTO_INIT "" CACHE STRING "legacy spelling of P3_AUTO_INIT (zero or pattern; empty = use P3_AUTO_INIT)")
set(P3_AUTO_INIT_MODE "${P3_AUTO_INIT}")
if(P4_AUTO_INIT)
  set(P3_AUTO_INIT_MODE "${P4_AUTO_INIT}")
endif()
if(P3_AUTO_INIT_MODE STREQUAL "none" OR P3_AUTO_INIT_MODE STREQUAL "off" OR P3_AUTO_INIT_MODE STREQUAL "0")
  set(P3_AUTO_INIT_MODE "")
elseif(NOT P3_AUTO_INIT_MODE STREQUAL "" AND NOT P3_AUTO_INIT_MODE STREQUAL "zero" AND NOT P3_AUTO_INIT_MODE STREQUAL "pattern")
  message(FATAL_ERROR "P3_AUTO_INIT / P4_AUTO_INIT must be zero, pattern or none (got '${P3_AUTO_INIT_MODE}')")
endif()
if(P3_AUTO_INIT_MODE)
  set(P4_AUTO_INIT_ARGS --auto-init ${P3_AUTO_INIT_MODE})
endif()
message(STATUS "p3: auto-init of the mirror's locals: ${P3_AUTO_INIT_MODE}")
set(P4_STACK_SCAN_ARGS)
