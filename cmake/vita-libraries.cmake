# The PS Vita build's libraries (cmake/toolchain-vita.cmake; included by cmake/p3/060-libraries.cmake): VitaSDK's SDL3 (`vdpm sdl3`), newlib and
# the SDK stub libraries GCC links by default, and FFmpeg for the movies.
set(P4_VITA_LIB "${VITASDK}/arm-vita-eabi/lib")
find_library(P4_SDL3_LIB NAMES SDL3 PATHS "${P4_VITA_LIB}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/vita-kubridge.cmake")
# taiHEN's loader for p3pmu.skprx (src/platform/vita/pmu_vita.c), weak: its taihenUnsafe library is meant for unsafe selfs, and a safe eboot whose import
# stayed unbound still starts.
set(P4_VITA_PMU_STUBS taihen_stub_weak)
set(P4_LIBM_LIB "")
# FFmpeg with the movie decoders (mpeg2video, adpcm_adx; VitaSDK's ffmpeg package lacks both) and libswscale: tools/p3vita/build-ffmpeg.sh makes the prefix.
set(P4_FFMPEG_PREFIX "" CACHE PATH "the FFmpeg build to link (lib/libavcodec.a, libswscale.a, libavutil.a; tools/p3vita/build-ffmpeg.sh)")
foreach(_p4_lib avcodec swscale avutil)
  string(TOUPPER "${_p4_lib}" _p4_var)
  find_library(P4_${_p4_var}_LIB NAMES ${_p4_lib} PATHS "${P4_FFMPEG_PREFIX}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
  if(NOT P4_${_p4_var}_LIB)
    message(FATAL_ERROR "No lib${_p4_lib}.a in P4_FFMPEG_PREFIX='${P4_FFMPEG_PREFIX}': build it with tools/p3vita/build-ffmpeg.sh and pass -DP4_FFMPEG_PREFIX=<its prefix>")
  endif()
endforeach()
set(P4_FFMPEG_INC "${P4_FFMPEG_PREFIX}/include")
# The shader compiler's extension patch (src/render/gxm/gxm.c): not VitaSDK's package, which is GPL-3.0.
# It links after P4_VITA_PMU_STUBS, or the weak taihen stub would answer its calls too and make the whole taihen import weak.
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "VITASDK=${VITASDK}" "${CMAKE_SOURCE_DIR}/tools/p3vita/build-shacccg-ext.sh" OUTPUT_VARIABLE P4_SHACCCG_EXT_PREFIX
  OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(P4_SHACCCG_EXT_LIB "${P4_SHACCCG_EXT_PREFIX}/lib/libSceShaccCgExt.a")
# SDL3's own dependencies (its sdl3.pc) and the stubs GCC's specs link after newlib (arm-vita-eabi-gcc -dumpspecs, `*lib:`)
set(P4_VITA_SDL3_STUBS SceGxm_stub SceDisplay_stub SceCtrl_stub SceAppMgr_stub SceAppUtil_stub SceAudio_stub SceAudioIn_stub SceSysmodule_stub SceIofilemgr_stub
  SceCommonDialog_stub SceTouch_stub SceHid_stub SceMotion_stub ScePower_stub SceProcessmgr_stub SceCamera_stub)
set(P4_VITA_SPEC_STUBS SceRtc_stub SceSysmem_stub SceKernelThreadMgr_stub SceKernelModulemgr_stub SceIofilemgr_stub SceProcessmgr_stub SceLibKernel_stub SceNet_stub
  SceNetCtl_stub SceSysmodule_stub)
# Names the host provides for gen_port's tables step: every library the executable links, or their functions become trap stubs that shadow them.
execute_process(COMMAND "${VITASDK}/bin/arm-vita-eabi-gcc" -print-libgcc-file-name OUTPUT_VARIABLE P4_BUILTINS_LIB OUTPUT_STRIP_TRAILING_WHITESPACE)
set(P4_HOST_LIB_ARGS --host-lib "${P4_VITA_LIB}/libc.a" --host-lib "${P4_VITA_LIB}/libm.a" --host-lib "${P4_VITA_LIB}/libpthread.a" --host-lib "${P4_BUILTINS_LIB}"
  --host-lib "${P4_SDL3_LIB}" --host-name kuKernelAllocMemBlock --host-lib "${P4_VITA_LIB}/libstdc++.a" --host-lib "${P4_AVCODEC_LIB}"
  --host-lib "${P4_SWSCALE_LIB}" --host-lib "${P4_AVUTIL_LIB}" --host-lib "${P4_SHACCCG_EXT_LIB}")
# The GXM back half (src/render/gxm/): GXM, the display, the runtime shader compiler and what its extension patch calls.
set(P4_VITA_GXM_STUBS SceGxm_stub SceDisplay_stub SceShaccCg_stub SceSysmodule_stub taihen_stub SceKernelModulemgr_stub)
set(_p4_vita_stubs ${P4_VITA_SDL3_STUBS} ${P4_VITA_SPEC_STUBS} ${P4_VITA_PMU_STUBS} ${P4_VITA_GXM_STUBS})
list(REMOVE_DUPLICATES _p4_vita_stubs)
foreach(_p4_stub IN LISTS _p4_vita_stubs)
  list(APPEND P4_HOST_LIB_ARGS --host-lib "${P4_VITA_LIB}/lib${_p4_stub}.a")
endforeach()
# p3pmu.skprx's syscalls come from its stub library, built with the executable (cmake/vita-link.cmake).
foreach(_p4_pmu IN ITEMS p3pmuInfo p3pmuConfigure p3pmuRead)
  list(APPEND P4_HOST_LIB_ARGS --host-name "${_p4_pmu}")
endforeach()
# The linker supplies the real calls behind memory_vita.c's thread and allocator wrappers and log_vita.c's exit wrapper (--wrap).
foreach(_p4_real IN ITEMS sceKernelCreateThread sceKernelDeleteThread sceKernelExitDeleteThread sceKernelExitProcess _sbrk_r malloc calloc realloc free)
  list(APPEND P4_HOST_LIB_ARGS --host-name "__real_${_p4_real}")
endforeach()
set(P4_CLANG "${CMAKE_C_COMPILER}" CACHE FILEPATH "clang the 64-bit mirror's rewrite and layout oracle run (tools/port64/unit64.py)")
set(P4_GEN_TOOL_ARGS --ptr64 --arm --nm "${P4_NM}" --objdump "${P4_OBJDUMP}")
set(P4_RW_BIND_ARGS --nm "${P4_NM}" --objcopy "${P4_OBJCOPY}" ${P4_HOST_LIB_ARGS})
function(p4_ps2_exe target)
endfunction()
