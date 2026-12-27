# The Persona 4 RenderWare library: the P4 decomp's RenderWare units, mirrored by Izanagi's own passes and compiled with their own headers, linked beside the
# Persona 3 mirror (never spliced into a P3 unit) and bound to Persona 3 through the identical-twin map (tools/p3/p4rw_bind.py, docs/p3/M2-REPORT.md).
#
# Two build inputs, both read-only checkouts that are never committed here:
#   P3_P4RW_DECOMP    the Persona 4 decomposition at Izanagi's pin (public commit 3a2814000d, the tree of 18016afe: `git archive 3a2814000d | tar -x`)
#   P3_P4RW_IZANAGI   an Izanagi checkout (tools/, config/, overrides/, include/): its gen_port.py mirrors the P4 decomp
# Unset: no library, and the RenderWare functions Persona 3 has no body for stay traps.
set(P3_P4RW_DECOMP "" CACHE PATH "Persona 4 decomp checkout (Izanagi's pin) whose RenderWare units are built as a library (optional)")
set(P3_P4RW_IZANAGI "" CACHE PATH "Izanagi checkout: its mirror tools, config, overrides and include/ build the library (optional)")
set(P4RW_BINDINGS "")
set(P4RW_OBJECTS)
set(P4RW_ENV)
if(P3_P4RW_DECOMP AND P3_P4RW_IZANAGI)
  set(P4RW_GEN "${P4_GEN}/p4rw")
  file(MAKE_DIRECTORY "${P4RW_GEN}")
  execute_process(COMMAND "${P4_PYTHON}" "${P3_P4RW_IZANAGI}/tools/gen_port.py" units --decomp "${P3_P4RW_DECOMP}" --build "${P4RW_GEN}"
    RESULT_VARIABLE _p4rw_rc OUTPUT_VARIABLE _p4rw_out ERROR_VARIABLE _p4rw_err)
  if(NOT _p4rw_rc EQUAL 0)
    message(FATAL_ERROR "Izanagi gen_port units failed: ${_p4rw_err}")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/config/p4rw_units.txt" "${P3_P4RW_IZANAGI}/config/units.txt")
  file(STRINGS "${CMAKE_SOURCE_DIR}/config/p4rw_units.txt" P4RW_UNIT_LIST REGEX "^src/")
  file(STRINGS "${P4RW_GEN}/units.txt" _p4rw_unit_lines)
  set(P4RW_SRCS)
  set(P4RW_OBJECTS)
  foreach(line IN LISTS _p4rw_unit_lines)
    string(FIND "${line}" "|" bar)
    string(SUBSTRING "${line}" 0 ${bar} unit)
    string(REPLACE "${P4RW_GEN}/decomp/" "" rel "${unit}")
    list(FIND P4RW_UNIT_LIST "${rel}" idx)
    if(NOT idx EQUAL -1)
      math(EXPR rest "${bar} + 1")
      string(SUBSTRING "${line}" ${rest} -1 flags)
      string(REPLACE "\t" ";" flags "${flags}")
      set_source_files_properties("${unit}" PROPERTIES COMPILE_OPTIONS "${flags}")
      list(APPEND P4RW_SRCS "${unit}")
      string(REPLACE "/" "__" flat "${rel}")
      list(APPEND P4RW_OBJECTS "${P4RW_GEN}/obj/${flat}.o")
    endif()
  endforeach()
  # the clean layer's objects (cmake/p3/064-rwclean.cmake) are renamed and bound by the same p4rw_bind.py run, beside the library's
  list(APPEND P4RW_OBJECTS ${P3_RWCLEAN_OBJECTS})
  list(LENGTH P4RW_SRCS _p4rw_n)
  list(LENGTH P4RW_UNIT_LIST _p4rw_want)
  if(NOT _p4rw_n EQUAL _p4rw_want)
    message(FATAL_ERROR "P4 RenderWare library: ${_p4rw_n} of the ${_p4rw_want} units in config/p4rw_units.txt are in Izanagi's unit list")
  endif()
  file(GLOB_RECURSE _p4rw_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${P3_P4RW_DECOMP}/src/renderware/*.c" "${P3_P4RW_DECOMP}/src/rw/*.c" "${P3_P4RW_DECOMP}/src/promoted/*.c")
  file(GLOB _p4rw_overrides CONFIGURE_DEPENDS "${P3_P4RW_IZANAGI}/overrides/*.c")
  add_custom_command(
    OUTPUT ${P4RW_SRCS}
    COMMAND "${P4_PYTHON}" "${P3_P4RW_IZANAGI}/tools/gen_port.py" mirror --decomp "${P3_P4RW_DECOMP}" --build "${P4RW_GEN}"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_literals.py" --gen "${P4RW_GEN}" --units "${CMAKE_SOURCE_DIR}/config/p4rw_units.txt"
            --p4 "${P3_P4RW_DECOMP}" --izanagi "${P3_P4RW_IZANAGI}"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_fixes.py" --gen "${P4RW_GEN}" --rows "${CMAKE_SOURCE_DIR}/config/p4rw_fixes.txt"
    DEPENDS ${_p4rw_inputs} ${_p4rw_overrides} "${P3_P4RW_IZANAGI}/tools/gen_port.py" "${P3_P4RW_IZANAGI}/config/units.txt"
      "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_fixes.py" "${CMAKE_SOURCE_DIR}/config/p4rw_fixes.txt"
      "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_literals.py" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py" "${CMAKE_SOURCE_DIR}/tools/p3/data/datamap2.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/p4rw_manual.tsv"
      "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv"
    VERBATIM
    COMMENT "Mirroring the P4 decomp for the RenderWare library (Izanagi gen_port mirror)")

  if(P4_PORT64)
    # The 64-bit model: Izanagi's own unit64.py (its rewriter and layout oracle, run against its include/ and the P4 pin) rewrites and compiles the library's units
    # for x86_64; the ABI table is the library's own (its units and Izanagi's signature rows). Persona 3's native and decomp ABIs meet it at the bindings.
    set(P4RW_G64 "${P4RW_GEN}/${P4_OBJ64}")
    set(_rw_unit64 "${P3_P4RW_IZANAGI}/tools/port64/unit64.py")
    set(_rw_tools "${_rw_unit64}" "${P3_P4RW_IZANAGI}/tools/port64/gptr_rewrite.py" "${P3_P4RW_IZANAGI}/tools/gen_port.py")
    set(_rw_abis)
    foreach(unit IN LISTS P4RW_SRCS)
      string(REPLACE "${P4RW_GEN}/decomp/" "" rel "${unit}")
      set(abi "${P4RW_G64}/abi/${rel}.abi.json")
      add_custom_command(OUTPUT "${abi}"
        COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${_rw_unit64}" abi --gen "${P4RW_GEN}" --root "${P3_P4RW_IZANAGI}"
                --unit "${rel}" --out "${abi}" --clang "${P4_CLANG}"
        DEPENDS "${unit}" ${_rw_tools} DEPFILE "${abi}.d" JOB_POOL port64 VERBATIM)
      list(APPEND _rw_abis "${abi}")
    endforeach()
    file(GENERATE OUTPUT "${P4RW_G64}/abi-files.txt" CONTENT "$<JOIN:${_rw_abis},\n>\n")
    # The library's table (its units' definitions, merged). With the clean layer selected it is abi_lib.json and abi.json is that table with the layer's definitions on top
    # (tools/p3/rwclean_abi.py: unit64.py merge would drop every name both define whose rows differ).
    set(_rw_merged "${P4RW_G64}/abi.json")
    if(P3_RWCLEAN_ACTIVE)
      set(_rw_merged "${P4RW_G64}/abi_lib.json")
    endif()
    add_custom_command(OUTPUT "${_rw_merged}"
      COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" "${_rw_unit64}" merge --clang "${P4_CLANG}" --gen "${P4RW_GEN}" --root "${P3_P4RW_IZANAGI}"
              --decomp "${P3_P4RW_DECOMP}" --abi-files "${P4RW_G64}/abi-files.txt" --out "${_rw_merged}"
      DEPENDS ${_rw_abis} ${_rw_tools} "${P3_P4RW_IZANAGI}/tools/mipsdiff/sigs.txt" "${P3_P4RW_IZANAGI}/config/native_names.txt" "${P4RW_GEN}/units.txt"
              "${P4RW_G64}/abi-files.txt" VERBATIM)
    set(_rw_launcher "--launcher=${P4_PYTHON}|${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py|--modes=${P4_EE_FLOAT_OPS}")
    # Izanagi's RenderWare clean layer (064-rwclean.cmake): its sources are units of a generation directory of their own (the library's mirror deletes what it does not own),
    # rewritten and compiled by the library's own steps (the same unit64.py, the same launcher), their Persona 3 addresses already Persona 3's (p4rw_unit64.py --p3-addresses).
    set(P4RWC_GEN "${P4RW_GEN}/rwc")
    set(P4RWC_SRC_FILES)
    set(P4RWC_ABIS)
    if(P3_RWCLEAN_ACTIVE)
      list(JOIN P3_RWCLEAN_SOURCES "," _rwc_csv)
      execute_process(COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_x64_gen.py" --izanagi "${P3_RWCLEAN_DIR}" --units "${P4RW_GEN}/units.txt" --out "${P4RWC_GEN}"
        --bind "${CMAKE_SOURCE_DIR}/config/rwclean/bind/p3.h" --sources "${_rwc_csv}" --port-dir "${P3_RWCLEAN_PORT_DIR}" RESULT_VARIABLE _rwc_rc OUTPUT_QUIET ERROR_VARIABLE _rwc_err)
      if(NOT _rwc_rc EQUAL 0)
        message(FATAL_ERROR "RenderWare clean layer (64-bit): rwclean_x64_gen.py: ${_rwc_err}")
      endif()
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${P3_RWCLEAN_DIR}/src/rwclean/rwc.h" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_x64_gen.py" "${P4RW_GEN}/units.txt")
      foreach(_rwc_s IN LISTS P3_RWCLEAN_SOURCES)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${P3_RWCLEAN_DIR}/${_rwc_s}")
        get_filename_component(_rwc_n "${_rwc_s}" NAME)
        if(P3_RWCLEAN_PORT_DIR AND EXISTS "${P3_RWCLEAN_PORT_DIR}/${_rwc_n}")
          set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${P3_RWCLEAN_PORT_DIR}/${_rwc_n}")
        endif()
        set(_rwc_abi "${P4RW_G64}/rwc_abi/${_rwc_s}.abi.json")
        add_custom_command(OUTPUT "${_rwc_abi}"
          COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${_rw_unit64}" abi --gen "${P4RWC_GEN}" --root "${P3_P4RW_IZANAGI}"
                  --unit "${_rwc_s}" --out "${_rwc_abi}" --clang "${P4_CLANG}"
          DEPENDS "${P4RWC_GEN}/decomp/${_rwc_s}" "${P4RWC_GEN}/decomp/src/rwclean/rwc.h" "${P4RWC_GEN}/decomp/src/rwclean/bind/p3.h" ${_rw_tools}
          DEPFILE "${_rwc_abi}.d" JOB_POOL port64 VERBATIM)
        list(APPEND P4RWC_ABIS "${_rwc_abi}")
        list(APPEND P4RWC_SRC_FILES "${P4RWC_GEN}/decomp/${_rwc_s}")
      endforeach()
      set(_rwc_layer_args)
      foreach(_rwc_abi IN LISTS P4RWC_ABIS)
        list(APPEND _rwc_layer_args --layer "${_rwc_abi}")
      endforeach()
      add_custom_command(OUTPUT "${P4RW_G64}/abi.json"
        COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_abi.py" --lib "${P4RW_G64}/abi_lib.json" ${_rwc_layer_args}
                --out "${P4RW_G64}/abi.json" --report "${P4RW_G64}/abi_rwclean.tsv" --src-dir "${P3_RWCLEAN_DIR}/src/rwclean"
        DEPENDS "${P4RW_G64}/abi_lib.json" ${P4RWC_ABIS} "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_abi.py" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_bind.py" VERBATIM)
    endif()
    set(P4RW_RAW_OBJS)
    foreach(unit IN LISTS P4RW_SRCS)
      string(REPLACE "${P4RW_GEN}/decomp/" "" rel "${unit}")
      set(obj "${P4RW_G64}/units/${rel}.64.o")
      add_custom_command(OUTPUT "${obj}"
        COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" --izanagi "${P3_P4RW_IZANAGI}"
                --p4 "${P3_P4RW_DECOMP}" --gen "${P4RW_GEN}" --unit "${rel}" --abi "${P4RW_G64}/abi.json" --out "${obj}" --clang "${P4_CLANG}" --opt "${P4_PORT64_OPT}" ${P4_AUTO_INIT_ARGS}
                ${_rw_launcher}
        DEPENDS "${unit}" "${P4RW_G64}/abi.json" ${_rw_tools} "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py"
                "${CMAKE_SOURCE_DIR}/tools/p3/retarget.py" "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv"
                "${CMAKE_SOURCE_DIR}/tools/p3/data/datamap2.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/p4rw_manual.tsv"
                DEPFILE "${obj}.d" JOB_POOL port64 VERBATIM)
      list(APPEND P4RW_RAW_OBJS "${obj}")
    endforeach()
    file(GENERATE OUTPUT "${P4RW_GEN}/raw_objects.txt" CONTENT "$<JOIN:${P4RW_RAW_OBJS},\n>\n")
    set(P4RW_RAW_DEPS ${P4RW_RAW_OBJS})
    set(P4RWC_OBJS1)
    set(P4RWC_BIND1_ARGS)
    if(P3_RWCLEAN_ACTIVE)
      foreach(_rwc_s IN LISTS P3_RWCLEAN_SOURCES)
        set(obj "${P4RW_G64}/units/${_rwc_s}.64.o")
        add_custom_command(OUTPUT "${obj}"
          COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" --izanagi "${P3_P4RW_IZANAGI}"
                  --p4 "${P3_P4RW_DECOMP}" --gen "${P4RWC_GEN}" --unit "${_rwc_s}" --abi "${P4RW_G64}/abi.json" --out "${obj}" --clang "${P4_CLANG}" --opt "${P4_PORT64_OPT}" ${P4_AUTO_INIT_ARGS}
                  --p3-addresses ${_rw_launcher}
          DEPENDS "${P4RWC_GEN}/decomp/${_rwc_s}" "${P4RWC_GEN}/decomp/src/rwclean/rwc.h" "${P4RWC_GEN}/decomp/src/rwclean/bind/p3.h" "${P4RW_G64}/abi.json" ${_rw_tools}
                  "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" DEPFILE "${obj}.d" JOB_POOL port64 VERBATIM)
        list(APPEND P4RWC_OBJS1 "${obj}")
      endforeach()
      file(GENERATE OUTPUT "${P4RW_GEN}/rwclean_objects.txt" CONTENT "$<JOIN:${P4RWC_OBJS1},\n>\n")
      list(APPEND P4RW_RAW_DEPS ${P4RWC_OBJS1} "${P4RW_GEN}/rwclean_objects.txt" "${CMAKE_SOURCE_DIR}/config/rwclean/p3_fns.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_bind.py")
      set(P4RWC_BIND1_ARGS --rwclean-objects "${P4RW_GEN}/rwclean_objects.txt")
    endif()
  else()
  # Izanagi's headers (its p4pc/compat.h, libc_rename.h with P4 addresses) first; the library never sees the P3 include/ ahead of them.
  add_library(p4rw_raw OBJECT ${P4RW_SRCS})
  target_include_directories(p4rw_raw BEFORE PRIVATE "${P3_P4RW_IZANAGI}/include")
  target_compile_options(p4rw_raw PRIVATE -malign-double -Wno-int-conversion -Wno-incompatible-function-pointer-types -Wno-return-mismatch
    -DP4_DECOMP_UNIT=1 -mno-implicit-float -w)
  set(_p4rw_launcher "${P4_PYTHON};${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py;--modes=${P4_EE_FLOAT_OPS};--printf-root=${P4RW_GEN}/decomp")
  if(P4_WIN32)
    list(APPEND _p4rw_launcher "--printf-symbol-prefix=_")
  endif()
  set_target_properties(p4rw_raw PROPERTIES C_COMPILER_LAUNCHER "${_p4rw_launcher}")

  file(GENERATE OUTPUT "${P4RW_GEN}/raw_objects.txt" CONTENT "$<JOIN:$<TARGET_OBJECTS:p4rw_raw>,\n>\n")
  set(P4RW_RAW_DEPS p4rw_raw $<TARGET_OBJECTS:p4rw_raw>)
  list(APPEND P4RW_RAW_DEPS ${P3_RWCLEAN_RAW_DEPS})
  endif()
  set(P4RW_BINDINGS "${P4RW_GEN}/p4rw_bindings.tsv")
  # The 32-bit build binds once. The 64-bit build binds twice: the first pass (objects rewritten with the library's own ABI table) gives the bindings Persona 3's mirror and
  # ABI table are made from; the second recompiles the library with the Persona 3 ABI rows of its imports (tools/p3/p4rw_abi.py --rw-out) and is what links.
  set(P4RW_BIND1_OUTS ${P4RW_OBJECTS})
  set(P4RW_BIND1_DIR "${P4RW_GEN}/obj")
  if(P4_PORT64)
    set(P4RW_BIND1_OUTS)
    set(P4RW_BIND1_DIR "${P4RW_GEN}/obj1")
  endif()
  add_custom_command(
    OUTPUT ${P4RW_BINDINGS} ${P4RW_BIND1_OUTS}
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py" --objects "${P4RW_GEN}/raw_objects.txt"
            --p4 "${P3_P4RW_DECOMP}" --izanagi "${P3_P4RW_IZANAGI}" --out-dir "${P4RW_BIND1_DIR}" --bindings "${P4RW_BINDINGS}" ${P4_RW_BIND_ARGS} ${P4RWC_BIND1_ARGS}
    DEPENDS ${P4RW_RAW_DEPS} "${P4RW_GEN}/raw_objects.txt" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py"
      "${CMAKE_SOURCE_DIR}/tools/p3/retarget.py" "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv"
      "${CMAKE_SOURCE_DIR}/tools/p3/data/datamap2.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/p4rw_manual.tsv"
    VERBATIM
    COMMENT "Binding the P4 RenderWare library to Persona 3 (p4rw_bind)")
  if(P4_PORT64)
    # pass 2: the same units against the ABI table that has the Persona 3 callee rows of the library's imports
    set(P4RW_RAW_OBJS2)
    set(P4RW_ARM_CALLS)
    set(_arm_calls)
    set(_arm_calls_arg)
    foreach(unit IN LISTS P4RW_SRCS)
      string(REPLACE "${P4RW_GEN}/decomp/" "" rel "${unit}")
      set(obj "${P4RW_G64}/units2/${rel}.64.o")
      if(P4_VITA)
        set(_arm_calls "${obj}.calls")
        set(_arm_calls_arg "--arm-calls=${_arm_calls}")
        list(APPEND P4RW_ARM_CALLS "${_arm_calls}")
      endif()
      add_custom_command(OUTPUT "${obj}" ${_arm_calls}
        COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" --izanagi "${P3_P4RW_IZANAGI}"
                --p4 "${P3_P4RW_DECOMP}" --gen "${P4RW_GEN}" --unit "${rel}" --abi "${P4RW_G64}/abi_final.json" --out "${obj}" --clang "${P4_CLANG}" --opt "${P4_PORT64_OPT}" ${P4_AUTO_INIT_ARGS}
                ${_rw_launcher} ${_arm_calls_arg}
        DEPENDS "${unit}" "${P4RW_G64}/abi_final.json" ${_rw_tools} "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" "${CMAKE_SOURCE_DIR}/tools/p3/arm_calls.py" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py"
                "${CMAKE_SOURCE_DIR}/tools/p3/retarget.py" "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv"
                "${CMAKE_SOURCE_DIR}/tools/p3/data/datamap2.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/p4rw_manual.tsv"
                DEPFILE "${obj}.d" JOB_POOL port64 VERBATIM)
      list(APPEND P4RW_RAW_OBJS2 "${obj}")
    endforeach()
    # the clean layer's second rewrite: against the ABI table that has the Persona 3 rows of what the library and the layer import
    set(P4RWC_OBJS2)
    set(P4RWC_DEPS2)
    set(P4RWC_BIND2_ARGS)
    if(P3_RWCLEAN_ACTIVE)
      foreach(_rwc_s IN LISTS P3_RWCLEAN_SOURCES)
        set(obj "${P4RW_G64}/units2/${_rwc_s}.64.o")
        if(P4_VITA)
          set(_arm_calls "${obj}.calls")
          set(_arm_calls_arg "--arm-calls=${_arm_calls}")
          list(APPEND P4RW_ARM_CALLS "${_arm_calls}")
        endif()
        add_custom_command(OUTPUT "${obj}" ${_arm_calls}
          COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" --izanagi "${P3_P4RW_IZANAGI}"
                  --p4 "${P3_P4RW_DECOMP}" --gen "${P4RWC_GEN}" --unit "${_rwc_s}" --abi "${P4RW_G64}/abi_final.json" --out "${obj}" --clang "${P4_CLANG}" --opt "${P4_PORT64_OPT}" ${P4_AUTO_INIT_ARGS}
                  --p3-addresses ${_rw_launcher} ${_arm_calls_arg}
          DEPENDS "${P4RWC_GEN}/decomp/${_rwc_s}" "${P4RWC_GEN}/decomp/src/rwclean/rwc.h" "${P4RWC_GEN}/decomp/src/rwclean/bind/p3.h" "${P4RW_G64}/abi_final.json" ${_rw_tools}
                  "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_unit64.py" "${CMAKE_SOURCE_DIR}/tools/p3/arm_calls.py" DEPFILE "${obj}.d" JOB_POOL port64 VERBATIM)
        list(APPEND P4RWC_OBJS2 "${obj}")
      endforeach()
      file(GENERATE OUTPUT "${P4RW_GEN}/rwclean_objects2.txt" CONTENT "$<JOIN:${P4RWC_OBJS2},\n>\n")
      set(P4RWC_DEPS2 ${P4RWC_OBJS2} "${P4RW_GEN}/rwclean_objects2.txt")
      set(P4RWC_BIND2_ARGS --rwclean-objects "${P4RW_GEN}/rwclean_objects2.txt")
    endif()
    file(GENERATE OUTPUT "${P4RW_GEN}/raw_objects2.txt" CONTENT "$<JOIN:${P4RW_RAW_OBJS2},
>
")
    add_custom_command(
      OUTPUT ${P4RW_OBJECTS} "${P4RW_GEN}/p4rw_bindings2.tsv"
      COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py" --objects "${P4RW_GEN}/raw_objects2.txt"
              --p4 "${P3_P4RW_DECOMP}" --izanagi "${P3_P4RW_IZANAGI}" --out-dir "${P4RW_GEN}/obj" --bindings "${P4RW_GEN}/p4rw_bindings2.tsv" ${P4_RW_BIND_ARGS} ${P4RWC_BIND2_ARGS}
      DEPENDS ${P4RW_RAW_OBJS2} ${P4RWC_DEPS2} "${P4RW_GEN}/raw_objects2.txt" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_bind.py"
        "${CMAKE_SOURCE_DIR}/tools/p3/retarget.py" "${CMAKE_SOURCE_DIR}/tools/p3/data/twinmap.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/addrmap.tsv"
        "${CMAKE_SOURCE_DIR}/tools/p3/data/datamap2.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/p4rw_manual.tsv"
      VERBATIM
      COMMENT "Binding the second pass of the P4 RenderWare library (p4rw_bind)")
  endif()
  set_source_files_properties(${P4RW_OBJECTS} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
  set(P4RW_ENV ${CMAKE_COMMAND} -E env "P3_P4RW_BINDINGS=${P4RW_BINDINGS}")
endif()
