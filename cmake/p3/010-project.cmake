# The decomp checkout (the p3fes-decomp submodule) and the optional retail executable.
set(P4_DECOMP "${CMAKE_SOURCE_DIR}/decomp" CACHE PATH
    "Persona 3 FES decompilation checkout (provides src/, include/, config/)")
set(P4_RETAIL "" CACHE FILEPATH
    "Optional retail SLUS_216.21 executable (never committed): checks config/retail_fnptr_words.txt")
set(P4_LIBC32 "/usr/lib32/libc.so.6" CACHE FILEPATH
    "32-bit libc used to exclude libc names from the undefined set (Linux build)")
set(P4_WIN32_PREFIX "/opt/p4win32" CACHE PATH
    "SDL3 and FFmpeg for i686-w64-mingw32 (ci/win32/build_deps.sh); Windows build only")
set(P4_WIN64_PREFIX "/opt/p4win64" CACHE PATH
    "SDL3 and FFmpeg for x86_64-w64-mingw32 (ci/win32/build_deps.sh <prefix> <llvm-mingw> x86_64-w64-mingw32); 64-bit Windows build only")

if(NOT EXISTS "${P4_DECOMP}/config/symbol_addrs.txt")
  message(FATAL_ERROR "P4_DECOMP is not a Persona 3 decomp checkout (git submodule update --init decomp): ${P4_DECOMP}")
endif()
set(P4_RETAIL_ARGS)
if(P4_RETAIL)
  if(NOT EXISTS "${P4_RETAIL}")
    message(FATAL_ERROR "P4_RETAIL is missing: '${P4_RETAIL}'")
  endif()
  set(P4_RETAIL_ARGS --retail "${P4_RETAIL}")
else()
  message(STATUS "P4_RETAIL unset: the tables use config/retail_fnptr_words.txt")
endif()

find_program(P4_PYTHON NAMES python3 python REQUIRED)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(P4_GEN "${CMAKE_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${P4_GEN}")

# The Linux i386 build (docs/p3/M1-REPORT.md) and the 32-bit Windows build (llvm-mingw i686-w64-mingw32, selected by
# -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-win32.cmake; docs/p3/WINDOWS.md).
# The 64-bit Windows build (-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-win64.cmake, x86_64-w64-mingw32) is the 64-bit guest-memory model of Izanagi's
# docs/port64.md: the mirror is rewritten per unit (tools/port64) instead of compiled as is, and the tables are generated with --ptr64 --coff64.
set(P4_WIN64 FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$")
  set(P4_WIN64 TRUE)
  set(P4_WIN32 FALSE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(P4_WIN32 TRUE)
else()
  set(P4_WIN32 FALSE)
endif()
set(P4_ANDROID FALSE)
set(P4_ANDROID64 FALSE)
set(P4_APPLE FALSE)
# The Android build (docs/platform/android.md): -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a. The game is the shared library
# libmain.so that SDL's activity loads (src/platform/android/android_main.c) and it is the 64-bit guest-memory model, like win64: the mirror is rewritten per unit and the tables are
# generated with --ptr64 --arm64 --pic. arm64-v8a is the only ABI (the i386 model has no ARM counterpart, and the x86 and x86_64 emulator images are not built).
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  set(P4_ANDROID TRUE)
  if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "the Android build is arm64-v8a only (ANDROID_ABI='${ANDROID_ABI}')")
  endif()
  set(P4_ANDROID64 TRUE)
endif()
# The PS Vita build (-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-vita.cmake): the fixed-base model below on armv7-a, the guest block reserved through kubridge.
set(P4_VITA FALSE)
if(VITA)
  set(P4_VITA TRUE)
endif()
# The Linux i386 build with a fixed guest base (docs/port64.md): -DP4_GUEST_FIXED_BASE=0x98000000 runs the 64-bit guest-memory model on the 32-bit host, with the guest block at
# that address and the base a compile-time constant (include/p4pc/guest.h): the address model of the Vita build, debuggable on the desktop. Empty: the identity model.
set(P4_GUEST_FIXED_BASE "" CACHE STRING "guest base address of the Linux i386 build's 64-bit guest-memory model (e.g. 0x98000000); empty = the identity model")
if(P4_GUEST_FIXED_BASE AND (P4_WIN32 OR P4_WIN64 OR P4_ANDROID OR P3_LINUX64))
  message(FATAL_ERROR "P4_GUEST_FIXED_BASE is for the Linux i386 and Vita builds only")
endif()
if(P4_VITA AND NOT P4_GUEST_FIXED_BASE)
  # the Vita has only this model; 0xA0000000 is the fallback base when 0x98000000 is taken (research/vita-port-lessons.md)
  set(P4_GUEST_FIXED_BASE "0x98000000")
endif()
# The 64-bit guest-memory model: the rewritten mirror (cmake/p3/150-port64.cmake). Its object directory under the generated tree names the target, because the tools that read
# the objects find them by it (tools/gen_port.py tables, tools/p3/p4rw_bind.py): obj64w for x86_64 Windows, obj64a for Android, obj64l for x86_64 Linux, obj64 for the fixed-base Linux i386 build.
# The Linux x86-64 build (docs/platform/linux.md): -DP3_LINUX64=ON on a Linux x86-64 host. System V x86-64 (LP64) through the same 64-bit model: the mirror is rewritten per unit, the tables are
# generated with --ptr64 (ELF x86-64 objects), the executable is p3pc as for Linux i386 (a dynamic glibc program linking the host's SDL3 and FFmpeg) and needs no 32-bit libraries.
option(P3_LINUX64 "build the Linux x86-64 executable (the 64-bit guest-memory model, cmake/p3/150-port64.cmake) instead of the i386 one" OFF)
set(P4_LINUX64 FALSE)
if(P3_LINUX64)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    message(FATAL_ERROR "P3_LINUX64 builds the Linux x86-64 executable: this is ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}")
  endif()
  set(P4_LINUX64 TRUE)
endif()
set(P4_PORT64 FALSE)
set(P4_OBJ64 "")
if(P4_WIN64)
  set(P4_PORT64 TRUE)
  set(P4_OBJ64 "obj64w")
elseif(P4_ANDROID64)
  set(P4_PORT64 TRUE)
  set(P4_OBJ64 "obj64a")
elseif(P4_LINUX64)
  set(P4_PORT64 TRUE)
  set(P4_OBJ64 "obj64l")
elseif(P4_GUEST_FIXED_BASE)
  set(P4_PORT64 TRUE)
  set(P4_OBJ64 "obj64")
endif()
