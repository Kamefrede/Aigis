# shellcheck shell=bash
# The cmake options of the configurations that tools/p3vita/build-base.sh keeps ready-made builds of (docs/platform/building.md).
# The scripts that build them source this file, so their options, and so the ready-made build tools/p3vita/build.sh finds, are the same.
# Each function sets the array `options`; $cache must be set.
options_repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"

linux_options() { # [guest fixed base]
    # P4_EE_FLOAT=OFF as on the Vita, so the Linux build is the Vita's visual and gameplay reference.
    options=(-DCMAKE_C_COMPILER=clang -DP3_P4RW_DECOMP="$cache/p4pin" -DP3_P4RW_IZANAGI="$cache/izroot" -DP4_EE_FLOAT=OFF)
    [[ -z "${1:-}" ]] || options+=(-DP4_GUEST_FIXED_BASE="$1")
    [[ -z "${P3VITA_RENDER:-}" ]] || options+=(-DP3_RENDER="$P3VITA_RENDER") # packet: the headless counting-sink build
}

vita_options() { # <FFmpeg prefix>
    # P4_EE_FLOAT=OFF: the port computes floats natively on the Vita instead of emulating the EE's rounding.
    options=(-DCMAKE_TOOLCHAIN_FILE="$options_repo/cmake/toolchain-vita.cmake" -DP3_P4RW_DECOMP="$cache/p4pin" -DP3_P4RW_IZANAGI="$cache/izroot"
        -DP4_PORT64_JOBS=6 -DP4_EE_FLOAT=OFF -DP4_FFMPEG_PREFIX="$1")
}
