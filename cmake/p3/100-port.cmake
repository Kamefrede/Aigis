# Port-owned objects (the native platform layer). Persona 4 product layers (mods, Golden mode, the battle simulator, the settings
# pages, lockstep and the P4 test harnesses) are Izanagi's and are not part of this tree.
add_library(p3port OBJECT
  src/crt.c
  src/image.c
  src/vu0.c
  src/platform/guest.c
  src/platform/p3_addr.c
  src/platform/ee_float.c
  src/platform/ps2_kernel.c
  src/platform/kernel_init.c
  src/platform/kernel_heap.c
  src/platform/kernel_thread.c
  src/platform/cri_asm_callees.c
  src/platform/rx_heap_realloc.c
  src/platform/ps2_libc.c
  src/platform/ee_bytes.c
  src/platform/ps2_dma.c
  # configuration, diagnostics, input
  src/platform/config/p4cfg.c
  src/platform/config/p3_widescreen.c
  src/platform/config/p4iso.c
  src/platform/config/p4elf_cache.c
  src/platform/config/game_profile.c
  src/platform/config/p4settings.c
  src/platform/diag/p4diag.c
  src/platform/diag/p4latency.c
  src/platform/diag/p4latency_install.c
  src/platform/diag/p4report.c
  src/platform/diag/p4update.c
  src/platform/diag/p4update_net.c
  src/platform/pad/ps2_pad.c
  src/platform/pad/pad_sdl.c
  src/platform/pad/input_script.c
  src/platform/pad/walk_script.c
  src/platform/gport.c
  src/platform/p3_parked_layers.c
  src/platform/p3_iop_stubs.c
  src/platform/p3_p4rw_hooks.c
  src/platform/rw_plugin_wrappers.c
  # files: the disc, its CVM containers and the CRI file systems
  src/platform/files/vfs.c
  src/platform/files/iso9660.c
  src/platform/files/disc_check.c
  src/platform/files/io_worker.c
  src/platform/files/sce_file.c
  src/platform/files/sce_cdvd.c
  src/platform/files/sce_adxf.c
  src/platform/files/adxf_partition.c
  src/platform/files/adxf_fsvr.c
  src/platform/files/rofs_host.c
  src/platform/files/sce_rofs.c
  # memory card
  src/platform/memcard/ps2_memcard.c
  src/platform/memcard/save_import.c
  src/platform/memcard/save_transaction.c
  src/platform/memcard/mod_save_custody.c
  src/platform/memcard/mod_save_format.c
  src/platform/memcard/mod_save_hash.c
  src/platform/memcard/import_parse.c
  src/platform/memcard/save_image.c
  src/platform/memcard/import_card.c
  src/platform/memcard/import_entry.c
  src/platform/memcard/import_max.c
  src/platform/memcard/import_settings.c
  src/platform/memcard/import_cbs.c
  third_party/miniz/miniz_tinfl.c
  # sound
  src/platform/sound/ps2_sndcom.c
  src/platform/sound/p4snd_mixer.c
  src/platform/sound/p4snd_detmath.c
  src/platform/sound/p4snd_reverb.c
  src/platform/sound/axrna.c
  src/platform/sound/sdr.c
  src/platform/sound/sdr_mem.c
  src/platform/sound/spu_pitch.c
  src/platform/sound/hd_bank.c
  src/platform/sound/vag.c
  src/platform/sound/movie_audio.c
  # RenderWare seams
  src/platform/ps2_fpbit.c
  src/platform/rw_device_handle.c
  src/platform/rw_frame_register.c
  src/platform/rw_plugin_constructors.c
  src/platform/rw_device_register.c
  src/platform/gc_compat.c
  src/platform/rw_p2_stalac.c
  src/platform/cdvd_device.c
  src/platform/rw_image_stream.c
  src/platform/profile.c
  src/platform/state_dump.c
  src/platform/capture_state.c
  src/platform/content_digest.c
  # retail EE libc/libm/heap, translated from the asm
  src/platform/ee_heap.c
  src/platform/ee_dfloat.c
  src/platform/ee_dlibm.c
  src/platform/ee_decimal.c
  src/platform/ee_dtoa.c
  src/platform/ee_printf.c
  src/platform/ee_strtod.c
  src/platform/ee_scanf.c
  # host OS shim
  "${P4_OS_SRC}"
  src/platform/os/restart.c
  # the CRI middleware functions with no decomp C
  src/movie/sfmpvp.c src/movie/mpeg2_dec.c src/movie/movie_upload.c src/movie/mwply.c src/movie/sfd_demux.c src/movie/adx_dec.c
  src/platform/sfd_condition_guard.c
  src/platform/dt.c
  # renderer
  src/viewer/p4png.c third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c
  src/render/p4gl_atomic.c src/render/p4gl_camera.c src/render/p4gl_context.c src/render/p4gl_device.c src/render/p4gl_gl.c
  src/render/p4gl_rt.c src/render/p4gl_fence.c src/render/p4gl_ring.c src/render/p4gl_profile.c src/render/p4gl_im2d.c src/render/p4gl_image.c src/render/p4gl_im3d.c
  src/render/p4gl_mdleffect.c src/render/p4gl_native.c src/render/p4gl_nativetex.c src/render/p4gl_ptank.c src/render/p4gl_raster.c
  src/render/p4gl_yuv.c src/render/p4gl_readback.c src/render/p4gl_state.c src/render/p4tmx.c
  src/render/p4texture_key.c src/platform/p4texture_dump.c src/platform/p4content_source.c src/platform/p4content.c
)
# Retail 0x004C4200 (RwFreeListForAllUsed) forwarded to the library's body; with the clean layer's plcore-mem the layer owns the address (its marker is a retail-address owner: gen_port's tables step
# refuses a second provider), so the forwarding thunk is left out.
if(NOT (P3_RWCLEAN_ACTIVE AND "plcore-mem" IN_LIST P3_RWCLEAN_SUBSYSTEMS))
  target_sources(p3port PRIVATE src/platform/rw_freelist_thunks.c)
endif()
target_compile_definitions(p3port PRIVATE ${P4_PORT_DEFINES})
target_include_directories(p3port PRIVATE src/movie src/render src/platform/files "${P4_FFMPEG_INC}" "${CMAKE_SOURCE_DIR}/third_party")

# Dev measurement only (docs/p3/OVERHEAD.md, tools/p3/perf/): -DP4_EE_COUNT=ON counts the calls of the EE adder/divider/square root and how often their result differs
# from the host's plain round-toward-zero unit (a `p4pc ee_count:` line every 1000 flips). Off in every shipping build; the results of the game are the same either way.
option(P3_GL_TRACE "Enable P4PC_GL_TRACE, the per-frame render-thread GL call trace" OFF)
if(P3_GL_TRACE)
  target_compile_definitions(p3port PRIVATE P3_GL_TRACE=1)
endif()

option(P4_EE_COUNT "count the EE float rules' triggers (dev measurement)" OFF)
if(P4_EE_COUNT)
  set_source_files_properties(src/platform/ee_float.c PROPERTIES COMPILE_DEFINITIONS P4PC_EE_COUNT=1)
endif()

# The build id (include/p4pc/build_id.h): which git commit, and whether the tree was dirty, this binary was built from.
set(P4_BUILD_ID_C "${P4_GEN}/p4_build_id.c")
execute_process(COMMAND "${P4_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/build_id.py" --source "${CMAKE_SOURCE_DIR}" --out "${P4_BUILD_ID_C}"
  RESULT_VARIABLE _p4_build_id_rc OUTPUT_QUIET ERROR_QUIET)
if(NOT _p4_build_id_rc EQUAL 0 OR NOT EXISTS "${P4_BUILD_ID_C}")
  file(WRITE "${P4_BUILD_ID_C}" "#include \"p4pc/build_id.h\"\nconst char *p4_build_id(void) { return \"unknown\"; }\nconst char *p4_build_commit(void) { return \"unknown\"; }\nint p4_build_dirty(void) { return 0; }\nconst char *p4_build_version(void) { return \"\"; }\n")
endif()
target_sources(p3port PRIVATE "${P4_BUILD_ID_C}")

# CRI and RenderWare natives with float arithmetic (no decomp C): compiled through tools/ee_float_cc.py like the decomp mirror, so their
# add/sub/div/sqrt are the EE's (include/p4pc/eefloat.h).
file(GLOB P4_CRI_SRC CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/cri/*.c")
list(FILTER P4_CRI_SRC EXCLUDE REGEX "/(aixp|acs|cri_glue|nadx_coef|nadx_adxt)\.c$")
target_sources(p3port PRIVATE ${P4_CRI_SRC})
set(P4_PORTEE_SRCS src/cri/aixp.c src/cri/acs.c src/cri/cri_glue.c src/cri/nadx_coef.c src/cri/nadx_adxt.c src/platform/rw_skin_callees.c src/platform/rw_rtanim.c
  src/platform/rw_rtanim_record.c src/platform/rw_normalize2.c src/platform/rw_normalize3.c src/platform/rw_skytran.c src/platform/ee_libm.c)
# the port transcriptions the clean layer retires (`port_sources` of the pinned config/rw_clean.json, cmake/p3/064-rwclean.cmake): it owns their addresses
if(P3_RWCLEAN_PORT_DROP)
  list(REMOVE_ITEM P4_PORTEE_SRCS ${P3_RWCLEAN_PORT_DROP})
endif()
add_library(p3portee OBJECT ${P4_PORTEE_SRCS})
target_compile_definitions(p3portee PRIVATE ${P4_PORT_DEFINES})
target_include_directories(p3portee PRIVATE src/movie src/render src/platform/files "${P4_FFMPEG_INC}" "${CMAKE_SOURCE_DIR}/third_party")
if(P4_EE_FLOAT)
  set_target_properties(p3portee PROPERTIES C_COMPILER_LAUNCHER "${P4_PYTHON};${CMAKE_SOURCE_DIR}/tools/ee_float_cc.py;--modes=${P4_EE_FLOAT_OPS}")
endif()
