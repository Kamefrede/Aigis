# Configure-time inputs: the unit list and each unit's flags (gen_port.py units). CMake reruns when one of these changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/tools/gen_port.py"
  "${CMAKE_SOURCE_DIR}/tools/p3_mirror.py"
  "${CMAKE_SOURCE_DIR}/tools/game_profile.py"
  "${CMAKE_SOURCE_DIR}/config/units.txt"
  "${CMAKE_SOURCE_DIR}/config/excluded_units.txt"
  "${CMAKE_SOURCE_DIR}/config/inactive_movie_decoder.json"
  "${CMAKE_SOURCE_DIR}/config/rw_clean.json"
  "${P4_DECOMP}/config/cflags.txt")

execute_process(
  COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/gen_port.py" units --decomp "${P4_DECOMP}" --build "${P4_GEN}"
  RESULT_VARIABLE p4_rc OUTPUT_VARIABLE p4_out ERROR_VARIABLE p4_err)
message(STATUS "${p4_out}")
if(NOT p4_rc EQUAL 0)
  message(FATAL_ERROR "gen_port units failed:
${p4_err}")
endif()
include("${P4_GEN}/rw_clean.cmake")

# Each unit line is "<mirror path>|<flags>"; flags are tab-separated (paths may contain spaces).
file(STRINGS "${P4_GEN}/units.txt" P4_UNIT_LINES)
set(P4_UNIT_SRCS)
foreach(line IN LISTS P4_UNIT_LINES)
  string(FIND "${line}" "|" bar)
  string(SUBSTRING "${line}" 0 ${bar} unit)
  math(EXPR rest "${bar} + 1")
  string(SUBSTRING "${line}" ${rest} -1 flags)
  string(REPLACE "\t" ";" flags "${flags}")
  set_source_files_properties("${unit}" PROPERTIES COMPILE_OPTIONS "${flags}")
  list(APPEND P4_UNIT_SRCS "${unit}")
endforeach()

# The mirror (gen_port.py mirror) writes every file of the decomp's src/ and include/ into ${P4_GEN}/decomp. All of them are
# outputs of one custom command, so a changed input reruns it; write-if-changed keeps unchanged outputs' mtimes.
file(GLOB_RECURSE P4_OVERRIDES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/overrides/*")
file(GLOB_RECURSE P4_DECOMP_FILES CONFIGURE_DEPENDS LIST_DIRECTORIES false "${P4_DECOMP}/src/*" "${P4_DECOMP}/include/*")
set(P4_MIRROR_FILES ${P4_UNIT_SRCS})
foreach(f IN LISTS P4_DECOMP_FILES)
  string(REPLACE "${P4_DECOMP}/" "${P4_GEN}/decomp/" m "${f}")
  list(APPEND P4_MIRROR_FILES "${m}")
endforeach()
list(REMOVE_DUPLICATES P4_MIRROR_FILES)
# Unity parts (#include "x.c") are pasted into their unit and deleted from the mirror: they are not outputs.
file(STRINGS "${CMAKE_SOURCE_DIR}/config/unity_parts.txt" P4_UNITY_PARTS REGEX "^src/")
foreach(part IN LISTS P4_UNITY_PARTS)
  list(REMOVE_ITEM P4_MIRROR_FILES "${P4_GEN}/decomp/${part}")
endforeach()
# Optional vendor stand-ins (tools/p3/standins.py): the Persona 4 decomp's byte-matched C for the vendor functions Persona 3 has no compiled
# body for, generated into the build tree from YOUR checkout (never committed). Empty: those functions stay traps.
set(P3_STANDIN_P4 "" CACHE PATH "Persona 4 decomp checkout whose C stands in for identical-twin vendor functions (optional)")
option(P3_STANDIN_SDK_SOURCE "also take stand-ins from the P4 decomp's src/renderware (Criterion SDK source: see docs/rw_clean.md)" OFF)
set(P3_STANDIN_ENV)
set(P3_STANDIN_FILES)
if(P3_STANDIN_P4)
  set(P3_STANDIN_DIR "${P4_GEN}/standins")
  set(_sdk_arg)
  if(P3_STANDIN_SDK_SOURCE)
    set(_sdk_arg --sdk-source)
  endif()
  execute_process(COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/standins.py" --p4 "${P3_STANDIN_P4}" --out "${P3_STANDIN_DIR}" ${_sdk_arg}
    RESULT_VARIABLE _st_rc ERROR_VARIABLE _st_err)
  message(STATUS "${_st_err}")
  if(NOT _st_rc EQUAL 0)
    message(FATAL_ERROR "standins.py failed: ${_st_err}")
  endif()
  file(GLOB P3_STANDIN_FILES CONFIGURE_DEPENDS "${P3_STANDIN_DIR}/*.c")
  set(P3_STANDIN_ENV_VAR "P3_STANDIN_DIR=${P3_STANDIN_DIR}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tools/p3/standins.py"
    "${CMAKE_SOURCE_DIR}/config/standins_deny.txt" "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv")
endif()
set(_p3_mirror_env ${P3_STANDIN_ENV_VAR})
if(P4RW_BINDINGS)
  list(APPEND _p3_mirror_env "P3_P4RW_BINDINGS=${P4RW_BINDINGS}")
endif()
if(_p3_mirror_env)
  set(P3_STANDIN_ENV ${CMAKE_COMMAND} -E env ${_p3_mirror_env})
endif()
set(P4_DECOMP_SYMBOL_FILES
  "${P4_DECOMP}/config/symbol_addrs.txt"
  "${P4_DECOMP}/config/symbols_recovered.txt")
# stripped_functions.tsv is written by the same step (gen_port.py mirror): a BYPRODUCT, so that ninja knows the rule that makes it. The 64-bit ABI merge reads it
# (150-port64.cmake); without the declaration a fresh build directory failed at ninja's load with "'gen/stripped_functions.tsv', needed by
# 'gen/obj64w/abi_merged.json', missing and no known rule" (an older directory had the file left on disk from an earlier mirror).
# The Orpheus mod API (docs/p3/MODAPI.md): ON places the checked sites of config/modapi/sites.tsv into the mirror (gen_port.py mirror --modapi,
# tools/p3/modapi_sites.py) and links the host (src/platform/mod/); with no package named at run time it is hard off. OFF compiles it out:
# the mirror pass does not run, no host file is built, and the mirror is the one without the mod API.
option(P3_MODAPI "the mod API: checked sites in the mirror and the linked provider host (hard off unless a package is named)" ON)
set(P3_MODAPI_MIRROR_ARGS)
set(P3_MODAPI_MIRROR_BYPRODUCTS)
if(P3_MODAPI)
  set(P3_MODAPI_MIRROR_ARGS --modapi)
  set(P3_MODAPI_MIRROR_BYPRODUCTS "${P4_GEN}/modapi_manifest.tsv")
endif()
add_custom_command(
  OUTPUT ${P4_MIRROR_FILES}
  BYPRODUCTS "${P4_GEN}/stripped_functions.tsv" ${P3_MODAPI_MIRROR_BYPRODUCTS}
  COMMAND ${P3_STANDIN_ENV} "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/gen_port.py" mirror --decomp "${P4_DECOMP}" --build "${P4_GEN}" ${P3_MODAPI_MIRROR_ARGS}
  DEPENDS ${P4_DECOMP_FILES} ${P4_DECOMP_SYMBOL_FILES} ${P4_OVERRIDES} ${P3_STANDIN_FILES} ${P4RW_BINDINGS}
    "${CMAKE_SOURCE_DIR}/config/modapi/sites.tsv" "${CMAKE_SOURCE_DIR}/config/modapi/rand_sites.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/modapi_sites.py" "${CMAKE_SOURCE_DIR}/include/p3mod/site_bridge.h"
    "${CMAKE_SOURCE_DIR}/config/units.txt" "${CMAKE_SOURCE_DIR}/config/excluded_units.txt"
    "${CMAKE_SOURCE_DIR}/config/rw_clean.json" "${P4_GEN}/rw_clean.json"
    "${CMAKE_SOURCE_DIR}/config/port_owned.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols.txt"
    "${CMAKE_SOURCE_DIR}/config/port_symbols_manual.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols_statics.txt"
    "${CMAKE_SOURCE_DIR}/config/mirror_fixes.txt" "${CMAKE_SOURCE_DIR}/config/vendor_drafts.txt" "${CMAKE_SOURCE_DIR}/config/vendor_decls.txt" "${CMAKE_SOURCE_DIR}/config/mirror_fixes_late.txt" "${CMAKE_SOURCE_DIR}/config/mirror_zero_init.txt" "${CMAKE_SOURCE_DIR}/config/widescreen_sites.tsv" "${CMAKE_SOURCE_DIR}/config/native_names.txt"
    "${CMAKE_SOURCE_DIR}/config/mirror_contracts.json" "${CMAKE_SOURCE_DIR}/config/unbound_natives.txt" "${CMAKE_SOURCE_DIR}/config/p3_thunk_arity.tsv"
    "${CMAKE_SOURCE_DIR}/tools/gen_port.py" "${CMAKE_SOURCE_DIR}/tools/p3/p3_widescreen.py" "${CMAKE_SOURCE_DIR}/tools/p3_mirror.py" "${CMAKE_SOURCE_DIR}/tools/p3_views.py" "${CMAKE_SOURCE_DIR}/tools/p3_placed.py" "${CMAKE_SOURCE_DIR}/tools/p3_narrow.py"
    "${CMAKE_SOURCE_DIR}/tools/p3/data/function_state.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/commented_statics.py" "${CMAKE_SOURCE_DIR}/tools/p3/asm_vu.py"
    "${CMAKE_SOURCE_DIR}/include/p4pc/libc_rename.h"
  VERBATIM
  COMMENT "Mirroring the decomp (gen_port mirror)")
add_custom_target(p3_mirror DEPENDS ${P4_MIRROR_FILES})

# The decomp mirror: every unit, with the EE arithmetic launcher (tools/ee_float_cc.py) when enabled.
add_library(p3decomp OBJECT ${P4_UNIT_SRCS})
if(P4_PORT64)
  # The 64-bit build does not compile the mirror as it is: every unit goes through the rewrite (150-port64.cmake).
  set_target_properties(p3decomp PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()
# m2c-typed pointers through integers, callbacks with a pointer parameter where the callee takes an int, bare `return;` in a
# non-void function: accepted for the mirror only. -malign-double reproduces MWCC's struct layout. -fno-delete-null-pointer-checks keeps the load that follows a
# failed `K_ASSERT(p != NULL)`, which clang otherwise deletes so that the function runs on into the next one (tools/port64/unit64.py, issue 105).
target_compile_options(p3decomp PRIVATE -malign-double -Wno-int-conversion -Wno-incompatible-function-pointer-types
  -Wno-return-mismatch -DP4_DECOMP_UNIT=1 -mno-implicit-float -fno-delete-null-pointer-checks)
# deterministic memory (050-flags.cmake, docs/p3/bug-classes.md class 25): every local of every i386 mirror unit starts as zero (-DP3_AUTO_INIT=none turns it off). The x64 build
# rewrites the units instead (150-port64.cmake, --auto-init); p3decomp is not part of it.
if(P3_AUTO_INIT_MODE)
  target_compile_options(p3decomp PRIVATE -ftrivial-auto-var-init=${P3_AUTO_INIT_MODE})
endif()
# dev: extra compile options for every decomp unit, ';'-separated (stack-layout bisecting: -DP3_DECOMP_EXTRA_FLAGS="-ftrivial-auto-var-init=pattern" in a build directory of its own, docs/p3/bug-classes.md; it comes after the default -ftrivial-auto-var-init=zero above, and the last one wins)
set(P3_DECOMP_EXTRA_FLAGS "" CACHE STRING "dev: extra compile options for every decomp unit")
# dev: only the units whose path matches this regular expression get them (bisecting a sanitizer build by unit: -DP3_DECOMP_EXTRA_UNITS="/Battle/"); empty = every unit
set(P3_DECOMP_EXTRA_UNITS "" CACHE STRING "dev: regular expression selecting the decomp units that get P3_DECOMP_EXTRA_FLAGS")
if(P3_DECOMP_EXTRA_FLAGS)
  foreach(_ft_unit IN LISTS P4_UNIT_SRCS)
    if(NOT P3_DECOMP_EXTRA_UNITS OR _ft_unit MATCHES "${P3_DECOMP_EXTRA_UNITS}")
      set_property(SOURCE "${_ft_unit}" APPEND PROPERTY COMPILE_OPTIONS ${P3_DECOMP_EXTRA_FLAGS})
    endif()
  endforeach()
endif()
function(p4_printf_launcher target root modes)
  set(phase_args "--modes=${modes}" "--printf-root=${root}")
  if(P4_WIN32)
    list(APPEND phase_args "--printf-symbol-prefix=_")
  endif()
  set_target_properties(${target} PROPERTIES C_COMPILER_LAUNCHER
    "${P4_PYTHON};${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py;${phase_args}")
  get_target_property(phase_sources ${target} SOURCES)
  set_property(SOURCE ${phase_sources} APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py"
    "${CMAKE_SOURCE_DIR}/tools/port64/printf_rewrite.py"
    "${CMAKE_SOURCE_DIR}/tools/port64/gptr_rewrite.py")
endfunction()
set(P4_DECOMP_ARITHMETIC none)
if(P4_EE_FLOAT)
  set(P4_DECOMP_ARITHMETIC "${P4_EE_FLOAT_OPS}")
endif()
p4_printf_launcher(p3decomp "${P4_GEN}/decomp" "${P4_DECOMP_ARITHMETIC}")
