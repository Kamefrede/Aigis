#!/bin/sh
# C_COMPILER_LAUNCHER of the Vita build's platform layer (cmake/vita-port.cmake): runs the compile CMake prepared for the C compiler (clang) on VitaSDK's GCC, given first.
# With P3W_CCACHE (tools/p3vita/build.sh) the compile goes through ccache: this property replaces CMAKE_C_COMPILER_LAUNCHER for the target.
gcc="$1"
shift 2
exec ${P3W_CCACHE:+"$P3W_CCACHE"} "$gcc" "$@"
