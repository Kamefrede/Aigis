#!/bin/bash
# tools/p3/tests/gl_shadercheck.sh PROGRAM ISO [WORK]: compile every shader permutation of the renderer (P4PC_GL_SHADERCHECK) with Mesa as
# it is (desktop OpenGL 4.x: GLSL 330 and 400) and with Mesa held to OpenGL 3.3 / GLSL 330, under Xvfb. PROGRAM is a built p3pc (Linux);
# the disc image is only read to reach the renderer's start. Exit 0 = nothing refused.
set -u
program=$(realpath "${1:?usage: gl_shadercheck.sh PROGRAM ISO [WORK]}"); iso=$(realpath "${2:?the disc image}"); work=${3:-$(mktemp -d)}
mkdir -p "$work" && cd "$work" || exit 2
rc=0
for mode in desktop glsl330; do
  if [ $mode = glsl330 ]; then v="MESA_GL_VERSION_OVERRIDE=3.3 MESA_GLSL_VERSION_OVERRIDE=330"; else v=; fi
  env $v HOME="$work/home-$mode" P4PC_ISO="$iso" P4PC_GL_API=gl P4PC_GL_SHADERCHECK=1 P4PC_PROGCACHE=0 P4PC_HIDDEN_WINDOW=1 SDL_AUDIODRIVER=dummy \
      LIBGL_ALWAYS_SOFTWARE=1 timeout 1800 xvfb-run -a -s "-screen 0 1280x960x24" "$program" > "$work/$mode.log" 2>&1
  e=$?
  grep -a -E "p4gl: shader check|p4gl: shaders:|compile failed|link failed|refused|p4gl: [0-9]\.[0-9]" "$work/$mode.log" | head -20
  echo "gl_shadercheck: $mode: exit $e"
  [ $e = 0 ] || rc=1
done
exit $rc
