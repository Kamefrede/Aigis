# The import stub of the kubridge plugin's call (src/platform/vita/kubridge.yml). Included by vita-libraries.cmake; sets P4_KUBRIDGE_LIB. The import is strong,
# as in kubridge's own libkubridge_stub.a: without the plugin the game still starts. The call then answers 0 in Vita3K and jumps to address 0
# on hardware, so os_vita.c asks import_vita.h first and shows its error screen.
set(_p4_ku_yml "${CMAKE_CURRENT_LIST_DIR}/../src/platform/vita/kubridge.yml")
set(_p4_ku_out "${CMAKE_BINARY_DIR}/kubridge")
set(P4_KUBRIDGE_LIB "${_p4_ku_out}/libP3Kubridge_stub.a")
add_custom_command(OUTPUT "${P4_KUBRIDGE_LIB}"
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_p4_ku_out}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${_p4_ku_out}"
  COMMAND "${VITASDK}/bin/vita-libs-gen" "${_p4_ku_yml}" "${_p4_ku_out}/stubs"
  COMMAND "${VITASDK}/bin/arm-vita-eabi-as" --defsym GEN_WEAK_EXPORTS=0 "${_p4_ku_out}/stubs/kubridge_kubridge_kuKernelAllocMemBlock.S" -o "${_p4_ku_out}/stubs/kuKernelAllocMemBlock.o"
  COMMAND "${VITASDK}/bin/arm-vita-eabi-ar" rcs "${P4_KUBRIDGE_LIB}" "${_p4_ku_out}/stubs/kuKernelAllocMemBlock.o"
  DEPENDS "${_p4_ku_yml}" VERBATIM COMMENT "Making the kubridge import stub")
add_custom_target(p3kubridge DEPENDS "${P4_KUBRIDGE_LIB}")
