# The tables (tools/gen_port.py tables): the function-pointer patch table, a logged trap stub for every function with no native body,
# the absolute definitions of retail data symbols, and the game entry. Then the executable.
# The reviewed addressless call traps: the list every build has, plus the GL renderer's (its only callers are GL-only files).
set(P4_CALL_TRAP_FILES "${CMAKE_SOURCE_DIR}/config/call_traps.txt")
if(P3_RENDER STREQUAL "gl")
  list(APPEND P4_CALL_TRAP_FILES "${CMAKE_SOURCE_DIR}/config/call_traps_gl.txt")
endif()
set(P4_CALL_TRAP_ARGS "")
foreach(_traps IN LISTS P4_CALL_TRAP_FILES)
  list(APPEND P4_CALL_TRAP_ARGS --call-traps "${_traps}")
endforeach()

# What a Linux program that goes into a release package is linked with: the calls that would ask for a glibc newer than the release's
# floor go to the older versions (src/platform/os/linux_glibc_floor.c; the floor is checked by tools/p3/release/package.sh).
function(p4_linux_release_link target)
  target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/src/platform/os/linux_glibc_floor.c")
  target_link_options(${target} PRIVATE "LINKER:--wrap=fmod" "LINKER:--wrap=fmodf")
endfunction()

if(P4_PORT64)
  # The 64-bit tables (--ptr64 --coff64 for win64, --ptr64 --arm64 --pic for Android, --ptr64 --pic for Linux x86-64: 060-libraries.cmake): the function table, the traps, the retail data that is reached through p4_g2h instead of by absolute symbols; the objects
  # are the rewritten mirror (150-port64.cmake) and the port sources compiled for x64.
  file(GENERATE OUTPUT "${P4_GEN}/objects64.txt"
    CONTENT "$<JOIN:${P4_PORT64_OBJS};$<TARGET_OBJECTS:p3port>;$<TARGET_OBJECTS:p3portee>;${P4RW_OBJECTS},\n>\n")
  set(P4_TABLES "${P4_GEN}/p3pc_tables64.c")
  add_custom_command(
    OUTPUT "${P4_TABLES}"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/gen_port.py" tables
            --decomp "${P4_DECOMP}" --build "${P4_GEN}" --objects-file "${P4_GEN}/objects64.txt" --abi "${P4_G64}/abi.json"
            ${P4_RETAIL_ARGS} ${P4_CALL_TRAP_ARGS} --p4rw-bindings "${P4RW_BINDINGS}" --out "${P4_TABLES}" ${P4_GEN_TOOL_ARGS} ${P4_HOST_LIB_ARGS}
    DEPENDS p3decomp64 p3port p3portee ${P4RW_OBJECTS} ${P4RW_BINDINGS} ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> "${P4_G64}/abi.json"
      "${P4_GEN}/units.txt" "${P4_GEN}/objects64.txt" "${CMAKE_SOURCE_DIR}/tools/gen_port.py"
      "${CMAKE_SOURCE_DIR}/config/port_symbols.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols_manual.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols_statics.txt"
      "${CMAKE_SOURCE_DIR}/config/port_owned.txt" "${CMAKE_SOURCE_DIR}/config/native_names.txt"
      "${CMAKE_SOURCE_DIR}/config/unbound_natives.txt" "${CMAKE_SOURCE_DIR}/include/p4pc/libc_rename.h"
      ${P4_CALL_TRAP_FILES} "${CMAKE_SOURCE_DIR}/config/retail_fnptr_words.txt" "${CMAKE_SOURCE_DIR}/config/retail_fnptr_starts.txt"
      "${CMAKE_SOURCE_DIR}/config/host_symbols_allow.txt"
    VERBATIM
    COMMENT "Generating the 64-bit port tables")
  # A linker alias and the function it jumps to have the same register classes (tools/p3/check_alias_rows.py; accepted differences: config/alias_row_ledger.tsv).
  add_custom_command(OUTPUT "${P4_G64}/alias_rows.ok"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/check_alias_rows.py" --tables "${P4_TABLES}" --abi "${P4_G64}/abi.json"
            --ledger "${CMAKE_SOURCE_DIR}/config/alias_row_ledger.tsv" --stamp "${P4_G64}/alias_rows.ok"
    DEPENDS "${P4_TABLES}" "${P4_G64}/abi.json" "${CMAKE_SOURCE_DIR}/config/alias_row_ledger.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/check_alias_rows.py"
    VERBATIM COMMENT "Checking the rows of the linker aliases (config/alias_row_ledger.tsv)")
  add_custom_target(p3_alias_rows ALL DEPENDS "${P4_G64}/alias_rows.ok")
  if(P4_ANDROID64)
    # The game as SDL's `main` library (docs/platform/android.md): the activity loads libmain.so and calls SDL_main (src/platform/android/android_main.c), which runs the loader's p4pc_main on a
    # thread whose stack is the guest arena. The target keeps the name p3pc (the guards below hang on it); its file is libmain.so. libmain.so is the whole product: no p3pc executable.
    add_library(p3pc SHARED src/loader.c src/platform/android/android_main.c "${P4_TABLES}" ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
    set_target_properties(p3pc PROPERTIES OUTPUT_NAME main)
    add_dependencies(p3pc p3decomp64 p3_alias_rows)
    if(TARGET p3_seam64)
      add_dependencies(p3pc p3_seam64)
    endif()
    target_link_libraries(p3pc m dl log android ${P4_SDL3_LIB} ${P4_FFMPEG_LIBS})
    target_compile_options(p3pc PRIVATE -fno-builtin)
    target_include_directories(p3pc PRIVATE src/platform/files)
    target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
    # 16 KiB pages (Android 15 devices), no build id (the same bytes from any host), exit() wrapped so that the status reaches the log (android_main.c). Every call between the game's own
    # translation units went through a PLT stub and a GOT load (a global function of a shared library can be interposed): nothing is interposed (libmain.so exports no name that libc, libm,
    # SDL3 or FFmpeg also define), so -Bsymbolic-functions binds them directly (JNI, SDL_main and dlsym still find the exported names). P4_ANDROID_BIND_SYMBOLIC=OFF restores the PLT.
    option(P4_ANDROID_BIND_SYMBOLIC "Link libmain.so with -Bsymbolic-functions (OFF restores the PLT for the game's own calls)" ON)
    set(P4_ANDROID_MAIN_BIND "")
    if(P4_ANDROID_BIND_SYMBOLIC)
      set(P4_ANDROID_MAIN_BIND -Wl,-Bsymbolic-functions)
    endif()
    target_link_options(p3pc PRIVATE -Wl,-z,max-page-size=16384 -Wl,--build-id=none -Wl,--wrap=exit ${P4_ANDROID_MAIN_BIND})
    # The launcher's disc image check (docs/platform/android.md "Checking the disc image"): the rules of the game's own start (src/platform/files/disc_check.c) behind one JNI function, in a library of its own so
    # that the setup screen does not load the game (SDL, FFmpeg) to use them. It rides along with libmain.so (tools/p3/android_apk.sh packs both).
    add_library(p3disccheck SHARED src/platform/android/disc_check_jni.c src/platform/files/disc_check.c src/platform/files/iso9660.c)
    set_target_properties(p3disccheck PROPERTIES OUTPUT_NAME disccheck)
    target_include_directories(p3disccheck PRIVATE include src/platform/files)
    target_compile_definitions(p3disccheck PRIVATE ${P4_PORT_DEFINES})
    target_link_options(p3disccheck PRIVATE -Wl,-z,max-page-size=16384 -Wl,--build-id=none)
    add_dependencies(p3pc p3disccheck)
  elseif(P4_LINUX64)
    # Linux x86-64: p3pc, a dynamic glibc executable like the i386 one (the 64-bit objects of the mirror, the port and the library, the 64-bit tables)
    add_executable(p3pc src/loader.c "${P4_TABLES}" ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
    add_dependencies(p3pc p3decomp64 p3_alias_rows)
    if(TARGET p3_seam64)
      add_dependencies(p3pc p3_seam64)
    endif()
    target_link_libraries(p3pc m ${P4_SDL3_LIB} ${P4_FFMPEG_LIBS})
    target_compile_options(p3pc PRIVATE -fno-builtin)
    target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
    # The libraries beside the program are found first (RUNPATH $ORIGIN): a release package ships its own SDL3 and LGPL FFmpeg there (tools/p3/release/package.sh), whose sonames are the ones this
    # executable names (libSDL3.so.0, libavcodec.so.61 ...); without them in the folder the system's are used. The same executable serves both, so the one the matrix tested is the one that ships.
    target_link_options(p3pc PRIVATE "LINKER:-rpath,\$ORIGIN")
    if(P4_LINUX64_PREFIX)
      target_link_options(p3pc PRIVATE "LINKER:-rpath,${P4_LINUX64_PREFIX}/lib")   # (a build tree's own run against the prefix's libraries)
    endif()
    p4_linux_release_link(p3pc)
  elseif(P4_VITA)
    include("${CMAKE_SOURCE_DIR}/cmake/vita-link.cmake")
  else()
  add_executable(p3pc src/loader.c "${P4_TABLES}" ${P4_PORT64_OBJS} $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
  add_dependencies(p3pc p3decomp64 p3_alias_rows)
  if(TARGET p3_seam64)
    add_dependencies(p3pc p3_seam64)
  endif()
  target_compile_options(p3pc PRIVATE -fno-builtin)
  target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
  if(P4_WIN64)
    target_link_libraries(p3pc ${P4_SDL3_LIB} ${P4_FFMPEG_LIBS})
    target_link_options(p3pc PRIVATE -Wl,--subsystem,windows -Wl,-e,mainCRTStartup)
  else()
    # the fixed-base Linux build (010-project.cmake)
    target_link_libraries(p3pc m ${P4_SDL3_LIB} ${P4_FFMPEG_LIBS})
  endif()
  p4_ps2_exe(p3pc)
  endif()
else()
  file(GENERATE OUTPUT "${P4_GEN}/objects.txt"
    CONTENT "$<JOIN:$<TARGET_OBJECTS:p3decomp>;$<TARGET_OBJECTS:p3port>;$<TARGET_OBJECTS:p3portee>;${P4RW_OBJECTS},\n>\n")
  set(P4_TABLES "${P4_GEN}/p3pc_tables.c")
  add_custom_command(
    OUTPUT "${P4_TABLES}"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/gen_port.py" tables
            --decomp "${P4_DECOMP}" --build "${P4_GEN}" --objects-file "${P4_GEN}/objects.txt"
            ${P4_RETAIL_ARGS} ${P4_CALL_TRAP_ARGS} --p4rw-bindings "${P4RW_BINDINGS}" --out "${P4_TABLES}" ${P4_GEN_TOOL_ARGS} ${P4_HOST_LIB_ARGS}
    DEPENDS p3decomp p3port p3portee ${P4RW_OBJECTS} ${P4RW_BINDINGS} $<TARGET_OBJECTS:p3decomp> $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee>
      "${P4_GEN}/units.txt" "${P4_GEN}/objects.txt" "${CMAKE_SOURCE_DIR}/tools/gen_port.py"
      "${CMAKE_SOURCE_DIR}/config/port_symbols.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols_manual.txt" "${CMAKE_SOURCE_DIR}/config/port_symbols_statics.txt"
      "${CMAKE_SOURCE_DIR}/config/port_owned.txt" "${CMAKE_SOURCE_DIR}/config/native_names.txt"
      "${CMAKE_SOURCE_DIR}/config/unbound_natives.txt" "${CMAKE_SOURCE_DIR}/include/p4pc/libc_rename.h"
      ${P4_CALL_TRAP_FILES} "${CMAKE_SOURCE_DIR}/config/retail_fnptr_words.txt" "${CMAKE_SOURCE_DIR}/config/retail_fnptr_starts.txt"
      "${CMAKE_SOURCE_DIR}/config/host_symbols_allow.txt"
    VERBATIM
    COMMENT "Generating port tables")

  add_executable(p3pc src/loader.c "${P4_TABLES}" $<TARGET_OBJECTS:p3decomp> $<TARGET_OBJECTS:p3port> $<TARGET_OBJECTS:p3portee> ${P4RW_OBJECTS})
  target_link_libraries(p3pc m ${P4_SDL3_LIB} ${P4_FFMPEG_LIBS})
  target_compile_options(p3pc PRIVATE -fno-builtin)
  target_compile_definitions(p3pc PRIVATE ${P4_PORT_DEFINES})
  if(P4_WIN32)
    # A GUI subsystem prevents Windows from allocating a visible console for an automated launch; main() and redirected stdio stay.
    target_link_options(p3pc PRIVATE -Wl,--subsystem,windows -Wl,-e,mainCRTStartup)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Linux i386, like x86-64: the libraries a release package carries beside the program are the ones it loads (RUNPATH $ORIGIN and nothing else;
    # without them in the folder the system's are used). CMake's own build-tree run path would name the build image's library directory instead.
    set_target_properties(p3pc PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "\$ORIGIN")
    p4_linux_release_link(p3pc)
  endif()
  p4_ps2_exe(p3pc)
endif()

# Every retail-address literal in the port code (src/, include/, overrides/) is reviewed: retargeted to the Persona 3 address with its evidence, a number
# that is not an address, port-owned, or a logged failure (include/p4pc/p3_addr.h). A Persona 4 address left in the port reads or writes whatever
# Persona 3 keeps there, silently; tools/p3/check_literals.py fails the build on any literal that is not recorded in config/p3_literals.tsv.
option(P3_CHECK_LITERALS "Fail the build on an unreviewed retail-address literal (tools/p3/check_literals.py)" ON)
if(P3_CHECK_LITERALS)
  add_custom_target(p3_check_literals ALL
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/check_literals.py" --root "${CMAKE_SOURCE_DIR}"
    COMMENT "Checking retail-address literals (config/p3_literals.tsv)" VERBATIM)
  add_dependencies(p3pc p3_check_literals)
endif()

# A generated translation must pass its callee as many arguments as the callee takes (tools/p3/check_translation_arity.py, docs/p3/bug-classes.md): the missing ones are
# stale stack on the host (0x00532420 dropped the loop flag of ADXT_SetLpFlg). The accepted findings are in config/call_arity_ledger.tsv.
option(P3_CHECK_ARITY "Fail the build on a generated call that passes fewer arguments than its callee takes (tools/p3/check_translation_arity.py)" ON)
if(P3_CHECK_ARITY)
  add_custom_target(p3_check_arity ALL
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/check_translation_arity.py" --root "${CMAKE_SOURCE_DIR}"
    COMMENT "Checking the argument counts of the generated calls (config/call_arity_ledger.tsv)" VERBATIM)
  add_dependencies(p3pc p3_check_arity)
endif()

# A result the decomp never returns is whatever `eax` holds on the host (docs/p3/bug-classes.md, "result in eax by accident"): a definition that ends a path without `return`
# (clang -Wreturn-type over every mirror unit) or is `void` where retail's callers read $v0 (tools/p3/data/retail_sigs.tsv). tools/p3/audit_returns.py judges each against
# config/return_ledger.tsv (reviewed: nobody reads the result); the rest is fixed by a row of config/mirror_fixes_late.txt until the decomp source returns the value.
# A stamp file keeps it to the builds in which the mirror, the ledger or the retail table changed (about 20 s, one compile at a time). win32 only: the Linux and x64
# pipelines do not carry the front-end command lines this reads.
option(P3_CHECK_RETURNS "Fail the build on an unreviewed missing return value (tools/p3/audit_returns.py)" ON)
if(P3_CHECK_RETURNS AND P4_WIN32)
  add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/p3_check_returns.stamp"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/audit_returns.py" --build "${CMAKE_BINARY_DIR}" --decomp "${P4_DECOMP}" --ninja "${CMAKE_MAKE_PROGRAM}" -j 1
    COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/p3_check_returns.stamp"
    DEPENDS ${P4_MIRROR_FILES} "${CMAKE_SOURCE_DIR}/tools/p3/audit_returns.py" "${CMAKE_SOURCE_DIR}/config/return_ledger.tsv"
      "${CMAKE_SOURCE_DIR}/tools/p3/data/retail_sigs.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/abi_lib.py"
    COMMENT "Checking the results the mirror returns (config/return_ledger.tsv)" VERBATIM)
  add_custom_target(p3_check_returns ALL DEPENDS "${CMAKE_BINARY_DIR}/p3_check_returns.stamp")
  add_dependencies(p3pc p3_check_returns)
endif()

# MWCC does not treat an out-of-bounds array subscript as undefined behaviour, clang -O2 does: a loop over twenty entries of a ten-entry local was compiled into "the path past the tenth entry
# cannot happen" (mdlFileFindListedCategory, class 24 of docs/p3/bug-classes.md). tools/p3/audit_bounds.py compiles every mirror unit twice in one go (clang -Warray-bounds; and the unit at
# -O2 with -fsanitize=array-bounds -fsanitize-trap=array-bounds as LLVM IR, K_Assert noreturn) and lists the accesses the compiler itself proves out of bounds on a path it keeps; a finding that is
# not in config/bounds_ledger.tsv (reviewed, with the reason) fails the build. Results are cached per unit (build/bounds_cache), a stamp keeps it to builds in which the mirror, the ledger or
# the tool changed: about 75 s cold at one compile at a time, under a second warm. Linux and win32; the x64 build rewrites its mirror and is not checked.
option(P3_CHECK_BOUNDS "Fail the build on an unreviewed compiler-visible out-of-bounds array access (tools/p3/audit_bounds.py)" ON)
# The check always compiles for Linux i386 (the tool's default target flags) with the clang the build finds, whatever the build's target, and one ledger serves every build. What the optimiser proves out of
# bounds depends on the clang VERSION: the image's 19.1.7 sees 21 sites, a local Windows build's msys2 clang 21 or llvm-mingw's 23 see 3 more (bcmCreateSupportList, K_FldFrame_UpdateCollisMoverTask: count-bounded
# loops the newer unroller leaves behind the sanitizer's trap); the ledger rows for those say `clang>=21`, and its IR rows are keyed by the function's retail address (a decomp rename keeps them).
if(P3_CHECK_BOUNDS AND NOT P4_PORT64)
  find_program(P3_BOUNDS_CLANG NAMES clang clang-19)
  if(NOT P3_BOUNDS_CLANG)
    message(STATUS "p3_check_bounds: no clang on the PATH, the out-of-bounds check is skipped (tools/p3/audit_bounds.py)")
  else()
    add_custom_command(
      OUTPUT "${CMAKE_BINARY_DIR}/p3_check_bounds.stamp"
      COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/audit_bounds.py" --gen "${P4_GEN}" --root "${CMAKE_SOURCE_DIR}" --clang "${P3_BOUNDS_CLANG}"
        --ledger "${CMAKE_SOURCE_DIR}/config/bounds_ledger.tsv" --cache "${CMAKE_BINARY_DIR}/bounds_cache" -j 1
      COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_BINARY_DIR}/p3_check_bounds.stamp"
      DEPENDS ${P4_MIRROR_FILES} "${CMAKE_SOURCE_DIR}/tools/p3/audit_bounds.py" "${CMAKE_SOURCE_DIR}/config/bounds_ledger.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/bounds_noreturn.h"
      COMMENT "Checking the array accesses the compiler sees out of bounds (config/bounds_ledger.tsv)" VERBATIM)
    add_custom_target(p3_check_bounds ALL DEPENDS "${CMAKE_BINARY_DIR}/p3_check_bounds.stamp")
    add_dependencies(p3pc p3_check_bounds)
  endif()
endif()

# The seam ABI guard of Izanagi's RenderWare clean layer (tools/p3/rwclean_seam_abi.py, docs/p3/RWCLEAN.md "The seam ABI guard"; Izanagi's tools/port64/seam_abi.py is the idea): the
# layer's definitions of the owned retail functions against every view of them the build compiles (the generated mirror, the port's sources and headers) and the facts tables
# (tools/p3/data/callee_arity.tsv, callee_float_ret.tsv): an argument count a caller does not meet, a float result a caller declares void or int (the x87 leak of i386 and win32), a
# pointer where the layer takes an integer in a port source, and (x64, with the ABI table) a spelling of an owned address whose row is not the layer's. All three targets; the x64
# build also checks the table's rows. Accepted findings: config/rwclean_seam_ledger.tsv. A stamp keeps it to builds in which something it reads changed (seconds).
option(P3_CHECK_RWCLEAN_SEAM "Fail the build on an unreviewed seam ABI finding between the RenderWare clean layer and its callers (tools/p3/rwclean_seam_abi.py)" ON)
if(P3_CHECK_RWCLEAN_SEAM AND P3_RWCLEAN_ACTIVE AND P4RW_BINDINGS)
  file(GENERATE OUTPUT "${P4_GEN}/rwclean-seam-port-sources.txt"
    CONTENT "$<JOIN:$<TARGET_PROPERTY:p3port,SOURCES>;$<TARGET_PROPERTY:p3portee,SOURCES>,\n>\n")
  set(_seam_args --izanagi "${P3_RWCLEAN_DIR}" --mirror "${P4_GEN}/decomp" --bindings "${P4RW_BINDINGS}" --stripped "${P4_GEN}/stripped_functions.tsv"
    --port-sources "${P4_GEN}/rwclean-seam-port-sources.txt" --stamp "${CMAKE_BINARY_DIR}/p3_rwclean_seam.stamp")
  set(_seam_deps ${P4_MIRROR_FILES} "${P4RW_BINDINGS}")
  # What the tool scans besides the mirror: the port's headers (include/) and the compiled sources of p3port / p3portee. Without these in DEPENDS an edit of a port native alone left the
  # stamp current and the guard did not run (docs/p3/RWCLEAN.md "The seam ABI guard": it was run by hand after such an edit). Generated sources (the build id) are not in it.
  file(GLOB_RECURSE _seam_port_headers CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/include/*.h" "${CMAKE_SOURCE_DIR}/include/*.c")
  set(_seam_port_srcs)
  foreach(_seam_tgt p3port p3portee)
    get_target_property(_seam_tsrcs ${_seam_tgt} SOURCES)
    foreach(_seam_src IN LISTS _seam_tsrcs)
      if(NOT IS_ABSOLUTE "${_seam_src}")
        set(_seam_src "${CMAKE_SOURCE_DIR}/${_seam_src}")
      endif()
      string(FIND "${_seam_src}" "${CMAKE_BINARY_DIR}" _seam_in_bin)
      if(_seam_in_bin EQUAL -1)
        list(APPEND _seam_port_srcs "${_seam_src}")
      endif()
    endforeach()
  endforeach()
  list(APPEND _seam_deps ${_seam_port_headers} ${_seam_port_srcs})
  if(P4_PORT64)
    list(APPEND _seam_args --abi "${P4_G64}/abi.json" --lib-abi "${P4RW_GEN}/${P4_OBJ64}/abi_final.json")
    list(APPEND _seam_deps "${P4_G64}/abi.json" "${P4RW_GEN}/${P4_OBJ64}/abi_final.json")
  endif()
  add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/p3_rwclean_seam.stamp"
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_seam_abi.py" --root "${CMAKE_SOURCE_DIR}" ${_seam_args}
    DEPENDS ${_seam_deps} "${CMAKE_SOURCE_DIR}/tools/p3/rwclean_seam_abi.py" "${CMAKE_SOURCE_DIR}/config/rwclean_seam_ledger.tsv" "${CMAKE_SOURCE_DIR}/config/rwclean/p3_fns.tsv"
      "${CMAKE_SOURCE_DIR}/tools/p3/data/callee_arity.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/callee_float_ret.tsv" "${CMAKE_SOURCE_DIR}/tools/p3/data/retail_sigs.tsv"
    COMMENT "Checking the clean layer's seam ABI (config/rwclean_seam_ledger.tsv)" VERBATIM)
  add_custom_target(p3_rwclean_seam ALL DEPENDS "${CMAKE_BINARY_DIR}/p3_rwclean_seam.stamp")
  add_dependencies(p3pc p3_rwclean_seam)
endif()

# The cheap ABI checks (tools/p3/check_abi.py, docs/p3/bug-classes.md): a hand-written or carried override whose shape is not the retail function's, a table call
# with no arguments, a struct returned by value for a function an override defines with an explicit pointer. The accepted findings are in config/abi_ledger.tsv.
option(P3_CHECK_ABI "Fail the build on an unreviewed ABI finding (tools/p3/check_abi.py)" ON)
if(P3_CHECK_ABI)
  add_custom_target(p3_check_abi ALL
    COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/p3/check_abi.py" --root "${CMAKE_SOURCE_DIR}" --mirror "${P4_GEN}/decomp"
    DEPENDS p3_mirror
    COMMENT "Checking ABI shapes (config/abi_ledger.tsv)" VERBATIM)
  add_dependencies(p3pc p3_check_abi)
endif()

# The second name a mod manager can be pointed at (docs/MODS.md "One-time setup"): Aemulus Package Manager accepts a launcher only when its
# file name contains "pcsx2" (ConfigWindowP3F.xaml.cs, SetupPCSX2Shortcut), and builds PCSX2's command line with the disc image for every name
# that is not exactly "pcsx2.exe" (MainWindow.xaml.cs, LaunchCommand, the Qt form). pcsx2-orpheus.exe is a small launcher that starts the
# p3pc.exe beside it with exactly the arguments, working directory and environment it was given and exits with the game's exit code
# (src/platform/win32/pcsx2_orpheus.c); a package therefore ships one game executable, and an update of p3pc.exe is followed by it. It is a
# dependency of p3pc, so every build that builds the game builds it, and a release package copies it beside p3pc.exe
# (tools/p3/win/package.sh, tools/p3/release/package.sh). Windows only: the other targets have no mod manager that asks for a name.
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  add_executable(p3pc_modlauncher WIN32 src/platform/win32/pcsx2_orpheus.c)
  set_target_properties(p3pc_modlauncher PROPERTIES OUTPUT_NAME pcsx2-orpheus)
  target_compile_options(p3pc_modlauncher PRIVATE -Wall -Wextra)
  add_dependencies(p3pc p3pc_modlauncher)

  # Both programs say what they are: version information (publisher, product, release and project address: Explorer's Details tab, and what
  # Windows and virus scanners read) and a manifest that runs them as the user who started them (no elevation, no guessing from the file name,
  # no UAC file redirection, as in the 64-bit build). A program without either looks like nobody's.
  execute_process(COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/build_id.py" --source "${CMAKE_SOURCE_DIR}" --print-version
    OUTPUT_VARIABLE ORPHEUS_VERSION_TEXT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(ORPHEUS_VERSION_TEXT MATCHES "^v([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    set(ORPHEUS_VERSION_NUMBERS "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
    set(ORPHEUS_VERSION_DOTTED "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}.0")
  else()
    set(ORPHEUS_VERSION_TEXT "development build")
    set(ORPHEUS_VERSION_NUMBERS "0,0,0,0")
    set(ORPHEUS_VERSION_DOTTED "0.0.0.0")
  endif()
  function(orpheus_version_resource target ORPHEUS_NAME ORPHEUS_DESCRIPTION)
    set(dir "${CMAKE_BINARY_DIR}/res")
    configure_file("${CMAKE_SOURCE_DIR}/src/platform/win32/orpheus.rc.in" "${dir}/${ORPHEUS_NAME}.rc" @ONLY)
    configure_file("${CMAKE_SOURCE_DIR}/src/platform/win32/orpheus.manifest.in" "${dir}/${ORPHEUS_NAME}.manifest" @ONLY)
    add_custom_command(OUTPUT "${dir}/${ORPHEUS_NAME}.res.o"
      COMMAND "${CMAKE_RC_COMPILER}" -O coff -i "${ORPHEUS_NAME}.rc" -o "${ORPHEUS_NAME}.res.o"
      DEPENDS "${dir}/${ORPHEUS_NAME}.rc" "${dir}/${ORPHEUS_NAME}.manifest"
      WORKING_DIRECTORY "${dir}" VERBATIM)
    target_sources(${target} PRIVATE "${dir}/${ORPHEUS_NAME}.res.o")
  endfunction()
  if(NOT CMAKE_RC_COMPILER)
    enable_language(RC)
  endif()
  orpheus_version_resource(p3pc p3pc "Orpheus")
  orpheus_version_resource(p3pc_modlauncher pcsx2-orpheus "Orpheus launcher for mod managers")
endif()
