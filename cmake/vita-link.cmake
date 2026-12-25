# The PS Vita build's executable and VPK (cmake/toolchain-vita.cmake; included by cmake/p3/900-link.cmake): GCC links p3pc (with -Wl,-q, cmake/vita-flags.cmake), VitaSDK's
# tools make it the eboot and pack the VPK. The renderer is the packet build (P3_RENDER=packet, cmake/p3/100-port.cmake): no GL, the frames go to the counting sink.
# The title ID and the LiveArea are placeholders until packaging is decided.
set(P4_VITA_TITLE_ID "P3VT00001" CACHE STRING "the VPK's title ID (placeholder: nine characters, four letters and five digits)")
set(P4_VITA_TITLE "Persona 3 FES" CACHE STRING "the VPK's title")
add_executable(p3pc src/loader.c "${P4_TABLES}" ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
add_dependencies(p3pc p3decomp64 p3_alias_rows)
if(TARGET p3_seam64)
  add_dependencies(p3pc p3_seam64)
endif()
target_compile_options(p3pc PRIVATE -fno-builtin)
target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
include("${CMAKE_CURRENT_LIST_DIR}/vita-p3pmu.cmake")
add_dependencies(p3pc p3pmu)
target_link_libraries(p3pc "${P4_AVCODEC_LIB}" "${P4_SWSCALE_LIB}" "${P4_AVUTIL_LIB}" "${P4_SDL3_LIB}" "${P4_KUBRIDGE_LIB}" pthread stdc++ m ${P4_VITA_SDL3_STUBS}
  "${P4_PMU_STUBS}" ${P4_VITA_PMU_STUBS} "${P4_SHACCCG_EXT_LIB}" ${P4_VITA_GXM_STUBS})
# newlib here lacks the C99 printf length modifiers (%zu, %td, %jd): src/platform/vita/printf_vita.c rewrites them in front of newlib's reentrant ones.
foreach(_p4_printf IN ITEMS printf iprintf fprintf fiprintf sprintf siprintf snprintf sniprintf vprintf vfprintf vsprintf vsnprintf)
  target_link_options(p3pc PRIVATE "-Wl,--wrap=${_p4_printf}")
endforeach()
# src/platform/vita/memory_vita.c learns every thread's stack from its create and delete calls, SDL's and pthreads' included.
foreach(_p4_thread IN ITEMS sceKernelCreateThread sceKernelDeleteThread sceKernelExitDeleteThread)
  target_link_options(p3pc PRIVATE "-Wl,--wrap=${_p4_thread}")
endforeach()
# src/platform/vita/log_vita.c writes what orpheus.log's ring still holds before the process ends: every exit, abort and _Exit ends in sceKernelExitProcess.
target_link_options(p3pc PRIVATE "-Wl,--wrap=sceKernelExitProcess")
# memory_vita.c says when newlib's heap cannot grow (malloc is about to return NULL).
# It also gives blocks of 1 MiB and up their own memblock: the link sends every malloc, calloc, realloc and free through it.
target_link_options(p3pc PRIVATE "-Wl,--wrap=_sbrk_r" "-Wl,--wrap=malloc" "-Wl,--wrap=calloc" "-Wl,--wrap=realloc" "-Wl,--wrap=free")
set(_p4_vita_bin "${VITASDK}/bin")
set(_p4_vita_out "${CMAKE_BINARY_DIR}/vita")
# The Vita's loader applies R_ARM_JUMP24 as a plain `b<cond>`, so a conditional `bl` carrying one loses its link (docs/p3/bug-classes.md class 31). The game code is
# Thumb-2 (vita-flags.cmake), which has none; the linked ELF is checked, so a library or a later object that brings one back fails the build.
add_custom_command(OUTPUT "${_p4_vita_out}/eboot.bin" "${CMAKE_BINARY_DIR}/p3pc.self"
  COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3vita/check_cond_bl.py" "${P4_OBJDUMP}" "$<TARGET_FILE:p3pc>"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${_p4_vita_out}"
  COMMAND "${_p4_vita_bin}/vita-elf-create" "$<TARGET_FILE:p3pc>" "${_p4_vita_out}/p3pc.velf"
  COMMAND "${_p4_vita_bin}/vita-make-fself" -s "${_p4_vita_out}/p3pc.velf" "${_p4_vita_out}/eboot.bin"
  COMMAND "${CMAKE_COMMAND}" -E copy "${_p4_vita_out}/eboot.bin" "${CMAKE_BINARY_DIR}/p3pc.self"
  DEPENDS p3pc "${CMAKE_SOURCE_DIR}/tools/p3vita/check_cond_bl.py" VERBATIM COMMENT "Making the Vita eboot")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/p3pc.vpk"
  COMMAND "${_p4_vita_bin}/vita-mksfoex" -s "TITLE_ID=${P4_VITA_TITLE_ID}" "${P4_VITA_TITLE}" "${_p4_vita_out}/param.sfo"
  COMMAND "${_p4_vita_bin}/vita-pack-vpk" -s "${_p4_vita_out}/param.sfo" -b "${_p4_vita_out}/eboot.bin" -a "${P4_PMU_SKPRX}=p3pmu.skprx"
    "${CMAKE_BINARY_DIR}/p3pc.vpk"
  DEPENDS "${_p4_vita_out}/eboot.bin" "${P4_PMU_SKPRX}" VERBATIM COMMENT "Packing p3pc.vpk")
add_custom_target(p3pc_vpk ALL DEPENDS "${CMAKE_BINARY_DIR}/p3pc.vpk")
