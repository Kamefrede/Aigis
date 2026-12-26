# Builds Vita3K at upstream commit 7babe8b2 (build 4549) with our fixes and prints the binary. The headless harness
# (vita3k-headless.sh) runs it by default. The fixes are patch series in tools/p3vita/vita3k-patches/: vita3k/ applies onto upstream
# Vita3K at 7babe8b2, dynarmic/ onto the external/dynarmic commit it pins. One line each:
#   vtstmsk-repeat-count        VTSTMSK honours its repeat count: SceShaccCg's min() on an ivec3 read stale masks for its second and third
#                               channels, so the exact GS ADD/SUB blend in integers saturated. Upstreamable as is.
#   vtst-repeat-count           VTST honours its repeat count the same way, writing each result to the next predicate. On
#                               vtstmsk-repeat-count, whose predicate code it extends. Upstreamable as is.
#   thread-cpu-time             sceKernelGetThreadInfo reports the calling thread's CPU time in runClocks (it stayed 0), so the game's own CPU
#                               measurement reads in Vita3K.
#   dynarmic-guest-mxcsr        dynarmic switches back to the guest MXCSR after every SVC: with cycle counting off (Vita3K) the guest's VFP code ran
#                               round-to-nearest after the first HLE call whatever FPSCR said, so the EE float mode (round toward zero) never held
#                               in Vita3K. The dynarmic/ series. Upstreamable as is.
#   mspace-malloc-stats         sceClibMspaceMallocStats and sceClibMspaceMallocUsableSize are implemented (they returned without writing), so
#                               vglMemFree reads vitaGL's pools in Vita3K instead of stack garbage. Upstreamable as is.
#   host-single-commands        A single command (sceGxmFinish's Nop) is allocated on the host, not from the immediate context's command ring:
#                               freed ahead of the scene's unsubmitted commands, it let a long scene overwrite commands not run yet, and the
#                               renderer crashed on garbage opcodes. Upstreamable as is.
#   surface-texture-addressing  a texture whose data is a colour surface is sampled with the texture's U/V address modes: the GL renderer left the
#                               surface on GL_REPEAT, so the field's clamped shadow map repeated over the floor as extra shadows and legs.
#                               Upstreamable as is.
#   per-draw-counters           with VITA3K_DRAW_COUNTERS naming a CSV, one line per GXM draw (frame, scene, rank, program instruction and texture
#                               read counts, blend and depth state, the OpenGL backend's GL_SAMPLES_PASSED and fragment shader invocation queries) and
#                               one per scene (render target size), for a GPU cost model. Off and free without
#                               the variable. Upstreamable as is.
#   rtc-set-time-t              sceRtcSetTime_t computes its ticks in 64 bits: the 32-bit product wrapped every 4,295 s, so newlib's localtime_r
#                               put every local time in the first hour of 1970. Upstreamable as is.
#   transfer-format-conversion  sceGxmTransferCopy converts between the colour formats through 8-bit RGBA instead of copying nothing when they
#                               differ: vitaGL's glReadPixels of a GL_RGB framebuffer as GL_RGBA read back zeros. Upstreamable.
#   gl-surface-dirty-tracking   the OpenGL backend write-protects a colour surface's memory when a scene renders to it, as the Vulkan backend
#                               does: a guest write marks the surface dirty, so a texture allocated over a freed render target is read from guest
#                               memory instead of the stale surface. Upstreamable.
#   gl-depth-sampling-format    the OpenGL backend samples a depth-stencil surface only for a depth-format texture, as the Vulkan backend
#                               does: a colour texture allocated over a freed depth buffer read the dead depth values.
#                               Upstreamable.
#   gl-surface-sample-stride    the OpenGL backend samples a cached colour surface only through a texture with the surface's byte stride, as
#                               the Vulkan backend does: the boot GL probes' deleted 4x4 targets (never marked dirty, smaller than a page) were
#                               served to later textures at their address, so the Adamah crystals drew grey. Upstreamable.
#   smbo-base-offset-banks      SMBO's base offsets move only the temporary, primary attribute, output and secondary attribute banks: they
#                               were added to internal registers too, so i0 read as i45, the GLSL failed and the native destination-alpha
#                               program's draws (Morning Star's floor ring) were dropped. Upstreamable.
#   gl-region-clip-fbo          the OpenGL backend clips a region at its own rows whatever the viewport's y sign: inside a framebuffer it flipped
#                               the clip upside down, so a scissored cell of the shadow-camera atlas was clipped to the mirrored cell and its
#                               shadow vanished. The Vulkan backend already clips this way. Upstreamable.
#   strict-alignment            with VITA3K_STRICT_ALIGNMENT=1, an access the Vita's Cortex-A9 faults on when misaligned (SCTLR.A=0: LDRD/STRD,
#                               LDM/STM, VLDR/VSTR/VLDM/VSTM, exclusives, VLDn/VSTn with an alignment qualifier) ends the app with its PC and
#                               address in the log; x86 let them through, so a hardware-only crash in p4pkt_end passed in Vita3K. A dynarmic
#                               patch (a check_alignment option, x64 backend only) and a vita3k one. Off and unchanged without the variable.
#   near-clip                   with VITA3K_NEAR_CLIP=1, what lies nearer than the near plane is cut at it, as on a PCH-1000: the vertex shader
#                               clamped each vertex's depth to 0, so geometry before the camera was flattened onto the near plane and drawn.
#                               Off and unchanged without the variable. Cached shaders of the two modes lie in folders of their own.
# Qt 6.11 (newer than Ubuntu's) comes from aqtinstall through uvx, as in Vita3K's CI. A binary built from another commit is rebuilt.
#
# One Vita3K binary can serve several projects, so the build lives in ~/.cache/vita-shared/vita3k, with its
# clone, Qt and logs, since the binary loads Qt from where it was built.
#
# Environment: P3VITA_VITA3K_HOME (default ~/.cache/vita-shared/vita3k; the build's clone, the build and Qt live in its src/, build/ and qt/).
set -euo pipefail

home="${P3VITA_VITA3K_HOME:-$HOME/.cache/vita-shared/vita3k}"
src="$home/src"
build="$home/build"
qt="$home/qt/6.11.0/gcc_64"
patches="$(cd "$(dirname "$0")" && pwd)/vita3k-patches"
commit=7babe8b2c2878fd84159e631218bbc14313a3619
binary="$build/bin/Release/Vita3K"
stamp="$commit $(cat "$patches"/vita3k/*.patch "$patches"/dynarmic/*.patch | sha256sum | cut -c1-16)"

if [ ! -x "$binary" ] || [ "$(cat "$build/p3vita-stamp" 2>/dev/null)" != "$stamp" ]; then
  [ -d "$src/.git" ] || git init -q "$src"
  git -C "$src" fetch -q --depth 1 https://github.com/Vita3K/Vita3K.git "$commit"
  git -C "$src" checkout -q -f --detach "$commit"
  git -C "$src" clean -qfd
  git -C "$src" submodule update -q --init --recursive --force --depth 1 -j8
  git -C "$src/external/dynarmic" checkout -q -f . && git -C "$src/external/dynarmic" clean -qfd
  # One at a time: git apply takes several patches as one, and a series touches a file more than once.
  for patch in "$patches"/vita3k/*.patch; do git -C "$src" apply "$patch"; done
  for patch in "$patches"/dynarmic/*.patch; do git -C "$src/external/dynarmic" apply "$patch"; done
  [ -d "$qt" ] || uvx --from aqtinstall aqt install-qt linux desktop 6.11.0 linux_gcc_64 -m qtmultimedia -O "$home/qt" > "$home/qt.log" 2>&1
  # clang takes the newest GCC it finds, which may lack libstdc++ (Ubuntu 26.04 ships gcc-16 without libstdc++-16-dev).
  gcc_dir="$(dirname "$(ls -d /usr/lib/gcc/x86_64-linux-gnu/*/libstdc++.so | sort -V | tail -1)")"
  # SDL_X11_XSCRNSAVER=OFF: libxss-dev is not installed and Vita3K does not need the screensaver extension headless.
  (cd "$src" && Qt6_ROOT="$qt" cmake --preset linux-ninja-clang -B "$build" -DSDL_X11_XSCRNSAVER=OFF \
    -DCMAKE_C_FLAGS="--gcc-install-dir=$gcc_dir" -DCMAKE_CXX_FLAGS="--gcc-install-dir=$gcc_dir") > "$home/configure.log" 2>&1
  cmake --build "$build" --config Release > "$home/build.log" 2>&1
  echo "$stamp" > "$build/p3vita-stamp"
fi
echo "$binary"
