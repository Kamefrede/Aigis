# The 64-bit Windows build (docs/port64.md, docs/p3/WINDOWS.md "x64"): the 64-bit guest-memory model of Izanagi's player. Guest memory is one block at
# an arbitrary address (include/p4pc/guest.h), so every unit of the mirror is rewritten (tools/port64/gptr_rewrite.py: pointer storage in guest memory is a
# 4-byte guest address, loads and stores translate, retail data is reached through p4_g2h) and compiled for x86_64-w64-mingw32; the port sources are compiled
# for it as they are. The steps are Izanagi's (cmake/sources/080, 340, 350, 360 in its tree): tools/port64/unit64.py abi (what each unit and each port source
# defines, as pointer/integer classes), merge (one table), build (preprocess, layout oracle, rewrite, compile; a pointer/integer conversion is an error).
if(P4_PORT64)
  set(P4_G64 "${P4_GEN}/${P4_OBJ64}")
  set(P4_PORT64_TOOLS "${CMAKE_SOURCE_DIR}/tools/port64/unit64.py" "${CMAKE_SOURCE_DIR}/tools/port64/gptr_rewrite.py" "${CMAKE_SOURCE_DIR}/tools/gen_port.py")
  if(P4_VITA)
    list(APPEND P4_PORT64_TOOLS "${CMAKE_SOURCE_DIR}/tools/p3/arm_calls.py")
  endif()

  # The ABI of every unit (the non-static functions it defines) ...
  set(P4_PORT64_ABIS)
  set(P4_PORT64_UNITS)
  foreach(unit IN LISTS P4_UNIT_SRCS)
    string(REPLACE "${P4_GEN}/decomp/" "" rel "${unit}")
    set(abi "${P4_G64}/abi/${rel}.abi.json")
    add_custom_command(OUTPUT "${abi}"
      COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/port64/unit64.py" abi --gen "${P4_GEN}" --root "${CMAKE_SOURCE_DIR}"
              --unit "${rel}" --out "${abi}" --clang "${P4_CLANG}"
      DEPENDS "${unit}" ${P4_PORT64_TOOLS} DEPFILE "${abi}.d" JOB_POOL port64 VERBATIM)
    list(APPEND P4_PORT64_ABIS "${abi}")
    list(APPEND P4_PORT64_UNITS "${rel}")
  endforeach()
  # ... and of every port source (the natives the decomp calls: a native's register ABI is the one its definition gives).
  set(P4_PORT64_PORT_ABIS)
  set(P4_PORT64_SEAMS)
  foreach(tgt p3port p3portee)
    get_target_property(srcs ${tgt} SOURCES)
    get_target_property(incs ${tgt} INCLUDE_DIRECTORIES)
    get_target_property(defs ${tgt} COMPILE_DEFINITIONS)
    set(cflags "--cflag=-DP4_GUEST_CHECK=1")
    foreach(i IN LISTS incs)
      list(APPEND cflags "--cflag=-I${i}")
    endforeach()
    foreach(d IN LISTS defs)
      list(APPEND cflags "--cflag=-D${d}")
    endforeach()
    foreach(s IN LISTS srcs)
      if(s MATCHES "\\.c$" AND NOT s MATCHES "third_party/")
        if(IS_ABSOLUTE "${s}")
          set(abs "${s}")
        else()
          set(abs "${CMAKE_SOURCE_DIR}/${s}")
        endif()
        file(RELATIVE_PATH generated_rel "${P4_GEN}" "${abs}")
        if(NOT IS_ABSOLUTE "${generated_rel}" AND NOT generated_rel MATCHES "^\\.\\./")
          set(abi "${P4_G64}/abi/generated/${generated_rel}.abi.json")
        else()
          file(RELATIVE_PATH rel "${CMAKE_SOURCE_DIR}" "${abs}")
          set(abi "${P4_G64}/abi/port/${rel}.abi.json")
        endif()
        add_custom_command(OUTPUT "${abi}"
          COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/port64/unit64.py" abi --gen "${P4_GEN}" --root "${CMAKE_SOURCE_DIR}"
                  --src "${abs}" --out "${abi}" --clang "${P4_CLANG}" ${cflags}
          DEPENDS "${abs}" ${P4_PORT64_TOOLS} DEPFILE "${abi}.d" JOB_POOL port64 VERBATIM)
        list(APPEND P4_PORT64_PORT_ABIS "${abi}")
        # What every call of the source passes (tools/port64/seam_calls.py): the seam checker compares it with the merged table below.
        string(REGEX REPLACE "\\.abi\\.json$" "" abi_stem "${abi}")
        string(REPLACE "${P4_G64}/abi/" "${P4_G64}/seam/" seam "${abi_stem}.calls.json")
        add_custom_command(OUTPUT "${seam}"
          COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/port64/seam_calls.py" collect --root "${CMAKE_SOURCE_DIR}"
                  --src "${abs}" --out "${seam}" --clang "${P4_CLANG}" ${cflags}
          DEPENDS "${abs}" "${CMAKE_SOURCE_DIR}/tools/port64/seam_calls.py" "${CMAKE_SOURCE_DIR}/tools/port64/gptr_rewrite.py" DEPFILE "${seam}.d" JOB_POOL port64 VERBATIM)
        list(APPEND P4_PORT64_SEAMS "${seam}")
      endif()
    endforeach()
  endforeach()
  file(GENERATE OUTPUT "${P4_G64}/abi-files.txt" CONTENT "$<JOIN:${P4_PORT64_ABIS};${P4_PORT64_PORT_ABIS},\n>\n")
  add_custom_command(OUTPUT "${P4_G64}/abi_merged.json"
    COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/port64/unit64.py" merge --clang "${P4_CLANG}" --gen "${P4_GEN}" --root "${CMAKE_SOURCE_DIR}"
            --decomp "${P4_DECOMP}" --abi-files "${P4_G64}/abi-files.txt" --out "${P4_G64}/abi_merged.json"
    DEPENDS ${P4_PORT64_ABIS} ${P4_PORT64_PORT_ABIS} ${P4_PORT64_TOOLS} ${P4_DECOMP_SYMBOL_FILES} "${CMAKE_SOURCE_DIR}/tools/mipsdiff/sigs.txt"
            "${CMAKE_SOURCE_DIR}/config/native_names.txt" "${P4_GEN}/units.txt" "${P4_GEN}/stripped_functions.tsv" "${P4_G64}/abi-files.txt" VERBATIM)
  # The seam check: a port source (compiled as it is) passes what its own declaration says; the definition's row (the table above) says what the callee takes. A
  # host pointer where the callee takes a guest word, or the reverse, is a defect only a 64-bit run finds (docs/p3/WINDOWS.md "x64"). Accepted findings: config/seam_ledger.tsv.
  option(P3_CHECK_SEAM64 "Fail the 64-bit build on an unreviewed host-pointer / guest-word seam finding (tools/port64/seam_calls.py)" ON)
  file(GENERATE OUTPUT "${P4_G64}/seam-files.txt" CONTENT "$<JOIN:${P4_PORT64_SEAMS},\n>\n")
  add_custom_command(OUTPUT "${P4_G64}/seam.ok"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/port64/seam_calls.py" check --abi "${P4_G64}/abi.json" --calls-list "${P4_G64}/seam-files.txt"
            --ledger "${CMAKE_SOURCE_DIR}/config/seam_ledger.tsv" --stamp "${P4_G64}/seam.ok"
    DEPENDS ${P4_PORT64_SEAMS} "${P4_G64}/abi.json" "${P4_G64}/seam-files.txt" "${CMAKE_SOURCE_DIR}/config/seam_ledger.tsv" "${CMAKE_SOURCE_DIR}/tools/port64/seam_calls.py"
    VERBATIM COMMENT "Checking the port natives' calls against the definitions' register classes (config/seam_ledger.tsv)")
  if(P3_CHECK_SEAM64)
    add_custom_target(p3_seam64 ALL DEPENDS "${P4_G64}/seam.ok")
  endif()

  # Where the P4 RenderWare library supplies a Persona 3 function, the library definition's register classes are the callee's (tools/p3/p4rw_abi.py).
  set(P4_RW_ABI_ARGS)
  set(P4_RW_ABI_DEPS)
  if(P4RW_BINDINGS)
    set(P4_RW_ABI_ARGS --rw-abi "${P4RW_GEN}/${P4_OBJ64}/abi.json" --bindings "${P4RW_BINDINGS}")
    set(P4_RW_ABI_DEPS "${P4RW_GEN}/${P4_OBJ64}/abi.json" "${P4RW_BINDINGS}")
  endif()
  add_custom_command(OUTPUT "${P4_G64}/abi.json"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_abi.py" --abi "${P4_G64}/abi_merged.json" ${P4_RW_ABI_ARGS}
            --decomp "${P4_DECOMP}" --gen "${P4_GEN}" --out "${P4_G64}/abi.json" --report "${P4_G64}/abi_p4rw.tsv"
    DEPENDS "${P4_G64}/abi_merged.json" ${P4_RW_ABI_DEPS} "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_abi.py" "${CMAKE_SOURCE_DIR}/config/abi_alias_rows.tsv" "${P4_GEN}/units.txt" VERBATIM)

  # Four RenderWare units only compile with the P4 RenderWare library's bindings (the mirror drops the drafts the library supplies: the same four fail the
  # i386 build without it). Until that library is rewritten for 64-bit too, the 64-bit build leaves them out and their functions are logged traps.
  if(NOT P4RW_BINDINGS)
    set(P4_PORT64_NO_RW_UNITS src/rw/rprandom.c src/rw/rtanim.c src/rw/rpworld.c src/rw/rwplcore.c)
    list(REMOVE_ITEM P4_PORT64_UNITS ${P4_PORT64_NO_RW_UNITS})
  endif()

  if(P4RW_BINDINGS)
    # The library's own table with the Persona 3 rows of what it imports (`F` bindings): the second pass of the library (065-p4rw.cmake) is compiled against it.
    add_custom_command(OUTPUT "${P4RW_GEN}/${P4_OBJ64}/abi_final.json"
      COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_abi.py" --abi "${P4_G64}/abi.json" --rw-abi "${P4RW_GEN}/${P4_OBJ64}/abi.json" --bindings "${P4RW_BINDINGS}"
              --decomp "${P4_DECOMP}" --gen "${P4_GEN}" --out "${P4_G64}/abi_after_rw.json" --rw-out "${P4RW_GEN}/${P4_OBJ64}/abi_final.json"
      DEPENDS "${P4_G64}/abi.json" "${P4RW_GEN}/${P4_OBJ64}/abi.json" "${P4RW_BINDINGS}" "${CMAKE_SOURCE_DIR}/tools/p3/p4rw_abi.py" VERBATIM)
  endif()

  # The rewritten mirror: one object per unit (the EE arithmetic launcher as the i386 mirror has).
  set(P4_PORT64_LAUNCHER "--launcher=${P4_PYTHON}|${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py|--modes=${P4_EE_FLOAT_OPS}")
  set(P4_PORT64_OBJS)
  # On the Vita each unit also writes its calls and definitions as ARM passes them, and one step compares them (tools/p3/arm_calls.py, docs/bug-classes.md class 34).
  set(P4_ARM_CALLS)
  set(_arm_calls)
  set(_arm_calls_arg)
  foreach(rel IN LISTS P4_PORT64_UNITS)
    set(obj "${P4_G64}/units/${rel}.64.o")
    if(P4_VITA)
      set(_arm_calls "${obj}.calls")
      set(_arm_calls_arg "--arm-calls=${_arm_calls}")
      list(APPEND P4_ARM_CALLS "${_arm_calls}")
    endif()
    add_custom_command(OUTPUT "${obj}" ${_arm_calls}
      COMMAND ${P4_PORT64_ENV} "${P4_PYTHON}" -W ignore "${CMAKE_SOURCE_DIR}/tools/port64/unit64.py" build --gen "${P4_GEN}" --root "${CMAKE_SOURCE_DIR}"
              --decomp "${P4_DECOMP}" --unit "${rel}" --abi "${P4_G64}/abi.json" --out "${obj}" --clang "${P4_CLANG}" --check --opt "${P4_PORT64_OPT}"
              ${P4_PORT64_LAUNCHER} ${P4_AUTO_INIT_ARGS} ${_arm_calls_arg}
      DEPENDS "${P4_GEN}/decomp/${rel}" "${P4_G64}/abi.json" ${P4_PORT64_TOOLS} ${P4_DECOMP_SYMBOL_FILES} DEPFILE "${obj}.d" JOB_POOL port64 VERBATIM)
    list(APPEND P4_PORT64_OBJS "${obj}")
  endforeach()
  add_custom_target(p3decomp64 DEPENDS ${P4_PORT64_OBJS})
  if(P4_VITA)
    option(P3_CHECK_ARM_CALLS "Fail the Vita build on a call that passes an argument where its callee does not read it (tools/p3/arm_calls.py)" ON)
    file(GENERATE OUTPUT "${P4_G64}/arm-calls.txt" CONTENT "$<JOIN:${P4_ARM_CALLS},\n>\n")
    set(_arm_check "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/arm_calls.py" check --ledger "${CMAKE_SOURCE_DIR}/config/arm_call_ledger.tsv")
    set(_arm_rw_command)
    if(P4RW_ARM_CALLS)
      file(GENERATE OUTPUT "${P4RW_GEN}/arm-calls.txt" CONTENT "$<JOIN:${P4RW_ARM_CALLS},\n>\n")
      set(_arm_rw_command COMMAND ${_arm_check} --list "${P4RW_GEN}/arm-calls.txt" --abi "${P4RW_GEN}/${P4_OBJ64}/abi_final.json")
    endif()
    add_custom_command(OUTPUT "${P4_G64}/arm_calls.ok"
      COMMAND ${_arm_check} --list "${P4_G64}/arm-calls.txt" --abi "${P4_G64}/abi.json"
      ${_arm_rw_command}
      COMMAND "${CMAKE_COMMAND}" -E touch "${P4_G64}/arm_calls.ok"
      DEPENDS ${P4_ARM_CALLS} ${P4RW_ARM_CALLS} "${P4_G64}/abi.json" "${CMAKE_SOURCE_DIR}/config/arm_call_ledger.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/arm_calls.py"
      VERBATIM COMMENT "Checking every call of the game code by ARM's argument registers (config/arm_call_ledger.tsv)")
    if(P3_CHECK_ARM_CALLS)
      add_custom_target(p3_check_arm_calls ALL DEPENDS "${P4_G64}/arm_calls.ok")
    endif()
  endif()
  message(STATUS "port64: ${P4_PORT64_JOBS} parallel jobs; ${P4_PORT64_OPT} objects in ${P4_G64}/units")
endif()
