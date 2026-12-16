# The PS Vita build's p3pc (cmake/toolchain-vita.cmake; included by cmake/p3/900-link.cmake).
# No eboot on the Vita yet: it links once the GXM driver exists, so p3pc
# is a static archive of the game's objects, which the build's checks and guards run on as on the other targets.
add_library(p3pc STATIC src/loader.c "${P4_TABLES}" ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
add_dependencies(p3pc p3decomp64 p3_alias_rows)
if(TARGET p3_seam64)
  add_dependencies(p3pc p3_seam64)
endif()
target_compile_options(p3pc PRIVATE -fno-builtin)
target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
include("${CMAKE_CURRENT_LIST_DIR}/vita-p3pmu.cmake")
add_dependencies(p3pc p3pmu)
# The Vita's loader applies R_ARM_JUMP24 as a plain `b<cond>`, so a conditional `bl` carrying one loses its link (docs/p3/bug-classes.md class 31). The game code is
# Thumb-2 (vita-flags.cmake), which has none; this fails the build if one comes back (the eboot's link will run it on the linked ELF).
add_custom_command(TARGET p3pc POST_BUILD COMMAND ${P4_PYTHON} "${CMAKE_SOURCE_DIR}/tools/p3vita/check_cond_bl.py" "${P4_OBJDUMP}" $<TARGET_FILE:p3pc> VERBATIM)
