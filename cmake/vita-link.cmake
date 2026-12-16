# The PS Vita build's p3pc (cmake/toolchain-vita.cmake; included by cmake/p3/900-link.cmake).
# No eboot on the Vita yet: it links once the GXM driver and the root fix for the loader's conditional-`bl` relocations (docs/p3/bug-classes.md class 31) exist, so p3pc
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
