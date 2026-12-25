# The PS Vita build's platform layer (cmake/toolchain-vita.cmake; included by cmake/p3/100-port.cmake).
#
# The enum ABI splits the build (research/vita-port-lessons.md): the game code keeps clang's 4-byte enums, the platform layer keeps the short enums of VitaSDK's GCC and of the
# libraries it calls (SDL3, newlib, the SDK), and only fixed-width integers cross. p3port is the platform layer: GCC compiles it (P4_VITA_GCC leaves clang's target options out,
# cmake/vita-flags.cmake, and cmake/vita-gcc.sh runs the compile on GCC). No record a port source shares with the game changes layout with the enum width.
set_target_properties(p3port PROPERTIES P4_VITA_GCC ON C_COMPILER_LAUNCHER "sh;${CMAKE_SOURCE_DIR}/cmake/vita-gcc.sh;${VITASDK}/bin/arm-vita-eabi-gcc")

# What is not ported to the Vita yet stops with a log line that names it (src/platform/vita/unported.c): the crash marker and restart (os_vita.c) and the POSIX calls newlib
# lacks (posix_unported.c).
target_sources(p3port PRIVATE src/platform/vita/unported.c src/platform/vita/posix_unported.c src/platform/vita/printf_vita.c)
# orpheus.log through a ring and a writer thread, so a printing thread never waits for the card (log_vita.h).
target_sources(p3port PRIVATE src/platform/vita/log_vita.c)
# The process ends with newlib's heap and streams in place (exit_vita.c).
target_sources(p3port PRIVATE src/platform/vita/exit_vita.c)
# Files that stay readable across a suspend and a wake (kept_file_vita.h), and the screen that tells a player why the game cannot run
# (message_vita.h), with the font of VitaSDK's debug screen sample.
target_sources(p3port PRIVATE src/platform/vita/kept_file_vita.c src/platform/vita/message_vita.c)
target_include_directories(p3port PRIVATE "${VITASDK}/share/gcc-arm-vita-eabi/samples/common")
# The ARM coroutine switch, which carries the thread's stack bounds (coro_vita.c).
target_sources(p3port PRIVATE src/platform/vita/coro_vita.c)
# shacccg_ext.h of the library the game links, in front of VitaSDK's (cmake/vita-libraries.cmake).
target_include_directories(p3port PRIVATE "${P4_SHACCCG_EXT_PREFIX}/include")
# The movie decoders read FFmpeg's structs, and FFmpeg is built with 4-byte enums (tools/p3vita/build-ffmpeg.sh): they are too. Only ints cross from them to the rest
# of the platform layer (mpeg2_dec.h, adx_dec.h).
set_property(SOURCE src/movie/mpeg2_dec.c src/movie/adx_dec.c APPEND PROPERTY COMPILE_OPTIONS -fno-short-enums)
# The development diagnostics for hardware runs (P3VITA_DIAG in env.txt): heartbeat.log (#43), the memory high-water marks (#55), the clock switch and the power
# tick (#81), and the CPU counters (#79: pmu_vita.c reads them from the p3pmu.skprx plugin, cmake/vita-p3pmu.cmake).
target_sources(p3port PRIVATE src/platform/vita/audio_vita.c src/platform/vita/diag_vita.c src/platform/vita/heartbeat_vita.c src/platform/vita/memory_vita.c src/platform/vita/power_vita.c
  src/platform/vita/pmu_vita.c src/platform/vita/pmu_span.c src/platform/vita/pmu_diag_vita.c)
target_include_directories(p3port PRIVATE src/platform/vita)
