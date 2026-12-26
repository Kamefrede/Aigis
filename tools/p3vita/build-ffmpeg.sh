#!/usr/bin/env bash
# Builds the pinned FFmpeg for the Vita into a private prefix (lib/libavcodec.a, libswscale.a, libavutil.a and their headers) and prints the
# prefix. VitaSDK's own ffmpeg package is left alone: it lacks the mpeg2video decoder the movie player needs.
#
# Only what src/movie/ calls is enabled, and one decoder that it no longer calls:
#   mpeg2video decoder + mpegvideo parser  mpeg2_dec.c (the SFD video, MPEG-1 and MPEG-2)
#   adpcm_adx decoder                      unused: adx_dec.c decodes the SFD audio itself
#   swscale                                mpeg2_dec.c's CPU YUV -> RGBA conversion, which 32-bit ARM uses (no integer YUV shader there)
# No libavformat: the port demuxes the SFD itself (sfd_demux.c). The version is the Linux build's (8.0.1), so the decoders and the converter are
# the same code on both. pthreads are on because the decoder runs on its own thread and frees its pictures' buffer pool from another. The build
# is LGPL (no --enable-gpl).
#
# NEON: FFmpeg's hand-written NEON assembly is on, with ffmpeg-vita.patch applied. The opening movie decodes in 3.1 M guest instructions per
# picture in Vita3K, 6.0 M with the ARMv6 assembly alone. The patch makes the NEON IDCT decode the ARMv6 IDCT's pixels, which FFmpeg's
# does not, and keeps libswscale on its C paths: every movie picture stays the one the Vita decoded before. The green bands that FFmpeg's
# NEON IDCT gave in Vita3K were Vita3K's: it does not implement VSUBHN, which the patch replaces.
#
# 4-byte enums (-fno-short-enums), unlike the SDK's GCC default: FFmpeg stores enums in int fields and passes their addresses as enum pointers
# (libswscale's handle_jpeg(&sws->src_format)), which short enums turn into wrong-width writes. The port file that reads FFmpeg's structs,
# mpeg2_dec.c, is compiled with the same flag (cmake/vita-port.cmake); only ints cross from it into the platform layer.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita; the source, build log and prefix live in its ffmpeg/).
set -euo pipefail

ffmpeg="${P3VITA_CACHE:-$HOME/.cache/p3vita}/ffmpeg"
patch="$(cd "$(dirname "$0")" && pwd)/ffmpeg-vita.patch"
tag=n8.0.1
config=(
  --enable-cross-compile --cross-prefix=arm-vita-eabi- --target-os=none --arch=arm --cpu=cortex-a9 --enable-neon --disable-runtime-cpudetect
  --enable-static --disable-shared --disable-programs --disable-doc --disable-debug --disable-network --disable-autodetect --disable-everything
  --disable-avformat --disable-avdevice --disable-avfilter --disable-swresample --enable-pthreads
  --enable-decoder=mpeg2video,adpcm_adx --enable-parser=mpegvideo
  --extra-cflags="-O2 -ftree-vectorize -mfloat-abi=hard -mfpu=neon -fno-short-enums"
)
stamp="$tag ${config[*]} $(sha1sum <"$patch" | cut -d' ' -f1)"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

if [ ! -f "$ffmpeg/prefix/lib/libavcodec.a" ] || [ "$(cat "$ffmpeg/prefix/build-flags" 2>/dev/null)" != "$stamp" ]; then
  [ -d "$ffmpeg/src" ] || git clone -q --depth 1 --branch "$tag" https://github.com/FFmpeg/FFmpeg "$ffmpeg/src"
  git -C "$ffmpeg/src" fetch -q --depth 1 origin tag "$tag"
  git -C "$ffmpeg/src" checkout -q -f "$tag"
  git -C "$ffmpeg/src" clean -q -fdx
  git -C "$ffmpeg/src" apply "$patch"
  rm -rf "$ffmpeg/prefix"
  (cd "$ffmpeg/src" && ./configure --prefix="$ffmpeg/prefix" "${config[@]}" && make -j"$(nproc)" && make install) > "$ffmpeg/build.log" 2>&1 ||
    { tail -40 "$ffmpeg/build.log" >&2; exit 1; }
  echo "$stamp" > "$ffmpeg/prefix/build-flags"
fi
echo "$ffmpeg/prefix"
