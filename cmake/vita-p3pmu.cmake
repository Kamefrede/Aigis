# p3pmu.skprx, the kernel plugin behind P3VITA_DIAG=pmu (src/platform/vita/p3pmu/p3pmu.c), and the weak stubs of its syscalls an eboot links: with the
# plugin absent a call of one jumps to address 0 on a Vita, so pmu_vita.c asks import_vita.h first and says so. Included by the game (vita-link.cmake); sets P4_PMU_SKPRX and P4_PMU_STUBS, and the p3pmu target that builds them. VitaSDK's vita_create_self and vita_create_stubs, as commands.
set(_p4_pmu_src "${CMAKE_CURRENT_LIST_DIR}/../src/platform/vita/p3pmu")
set(_p4_pmu_out "${CMAKE_BINARY_DIR}/p3pmu")
set(_p4_pmu_bin "${VITASDK}/bin")
set(_p4_pmu_functions p3pmuInfo p3pmuConfigure p3pmuRead)
set(_p4_pmu_stub_objects "")
foreach(_p4_fn IN LISTS _p4_pmu_functions)
  list(APPEND _p4_pmu_stub_objects "${_p4_pmu_out}/stubs/${_p4_fn}.wo")
endforeach()
add_custom_command(OUTPUT "${_p4_pmu_out}/p3pmu.skprx" "${_p4_pmu_out}/libP3Pmu_stub_weak.a"
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_p4_pmu_out}/stubs"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${_p4_pmu_out}"
  COMMAND "${_p4_pmu_bin}/arm-vita-eabi-gcc" -std=gnu17 -Wall -Wextra -Werror -O2 -nostartfiles -nostdlib -Wl,-q -o "${_p4_pmu_out}/p3pmu.elf" "${_p4_pmu_src}/p3pmu.c"
    -lSceCpuForDriver_stub -lSceSysmemForDriver_stub -lSceSysrootForDriver_stub -lSceSysclibForDriver_stub
  COMMAND "${_p4_pmu_bin}/vita-elf-create" -e "${_p4_pmu_src}/p3pmu.yml" "${_p4_pmu_out}/p3pmu.elf" "${_p4_pmu_out}/p3pmu.velf"
  COMMAND "${_p4_pmu_bin}/vita-make-fself" -c "${_p4_pmu_out}/p3pmu.velf" "${_p4_pmu_out}/p3pmu.skprx"
  COMMAND "${_p4_pmu_bin}/vita-elf-export" k "${_p4_pmu_out}/p3pmu.elf" "${_p4_pmu_src}/p3pmu.yml" "${_p4_pmu_out}/p3pmu-exports.yml"
  COMMAND "${_p4_pmu_bin}/vita-libs-gen" "${_p4_pmu_out}/p3pmu-exports.yml" "${_p4_pmu_out}/stubs"
  COMMAND "${_p4_pmu_bin}/arm-vita-eabi-as" --defsym GEN_WEAK_EXPORTS=1 "${_p4_pmu_out}/stubs/P3Pmu_P3PmuForUser_p3pmuInfo.S" -o "${_p4_pmu_out}/stubs/p3pmuInfo.wo"
  COMMAND "${_p4_pmu_bin}/arm-vita-eabi-as" --defsym GEN_WEAK_EXPORTS=1 "${_p4_pmu_out}/stubs/P3Pmu_P3PmuForUser_p3pmuConfigure.S" -o "${_p4_pmu_out}/stubs/p3pmuConfigure.wo"
  COMMAND "${_p4_pmu_bin}/arm-vita-eabi-as" --defsym GEN_WEAK_EXPORTS=1 "${_p4_pmu_out}/stubs/P3Pmu_P3PmuForUser_p3pmuRead.S" -o "${_p4_pmu_out}/stubs/p3pmuRead.wo"
  COMMAND "${CMAKE_COMMAND}" -E rm -f "${_p4_pmu_out}/libP3Pmu_stub_weak.a"
  COMMAND "${_p4_pmu_bin}/arm-vita-eabi-ar" rcs "${_p4_pmu_out}/libP3Pmu_stub_weak.a" ${_p4_pmu_stub_objects}
  DEPENDS "${_p4_pmu_src}/p3pmu.c" "${_p4_pmu_src}/p3pmu.h" "${_p4_pmu_src}/p3pmu.yml" VERBATIM COMMENT "Building p3pmu.skprx and its stubs")
add_custom_target(p3pmu DEPENDS "${_p4_pmu_out}/p3pmu.skprx" "${_p4_pmu_out}/libP3Pmu_stub_weak.a")
set(P4_PMU_SKPRX "${_p4_pmu_out}/p3pmu.skprx")
set(P4_PMU_STUBS "${_p4_pmu_out}/libP3Pmu_stub_weak.a")
