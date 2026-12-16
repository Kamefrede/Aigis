#!/usr/bin/env bash
# Builds the pinned FFmpeg for the Vita into a private prefix (lib/libavcodec.a, libswscale.a, libavutil.a and their headers) and prints the
# prefix. VitaSDK's own ffmpeg package is left alone: it lacks the mpeg2video and adpcm_adx decoders the movie player needs (#11, #49).
#
# Only what src/movie/ calls is enabled:
#   mpeg2video decoder + mpegvideo parser  mpeg2_dec.c (the SFD video, MPEG-1 and MPEG-2)
#   adpcm_adx decoder                      adx_dec.c (the SFD audio)
#   swscale                                mpeg2_dec.c's CPU YUV -> RGBA conversion, which 32-bit ARM uses (no integer YUV shader there)
# No libavformat: the port demuxes the SFD itself (sfd_demux.c). The version is the Linux build's (8.0.1), so the decoders and the converter are
# the same code on both. pthreads are on because the decoder runs on its own thread and frees its pictures' buffer pool from another. The build
# is LGPL (no --enable-gpl).
#
# NEON: GCC may use it (-mfpu=neon -ftree-vectorize), FFmpeg's hand-written NEON assembly is off (--disable-neon). With it on, every movie picture
# decodes with horizontal green bands in Vita3K, in the decoder itself (the decode thread off as well), and
# libswscale's 32-bit ARM NEON YUV -> RGB converters return 0 instead of the slice height, so sws_scale reports every conversion as failed.
# Whether the first is Vita3K's NEON or FFmpeg's needs the PCH-1000 (#49).
#
# 4-byte enums (-fno-short-enums), unlike the SDK's GCC default: FFmpeg stores enums in int fields and passes their addresses as enum pointers
# (libswscale's handle_jpeg(&sws->src_format)), which short enums turn into wrong-width writes. The two port files that read FFmpeg's structs,
# mpeg2_dec.c and adx_dec.c, are compiled with the same flag (cmake/vita-port.cmake); only ints cross from them into the platform layer.
#
# Environment: P3VITA_CACHE (default ~/.cache/p3vita; the source, build log and prefix live in its ffmpeg/).
set -euo pipefail

ffmpeg="${P3VITA_CACHE:-$HOME/.cache/p3vita}/ffmpeg"
tag=n8.0.1
config=(
  --enable-cross-compile --cross-prefix=arm-vita-eabi- --target-os=none --arch=arm --cpu=cortex-a9 --disable-neon --disable-runtime-cpudetect
  --enable-static --disable-shared --disable-programs --disable-doc --disable-debug --disable-network --disable-autodetect --disable-everything
  --disable-avformat --disable-avdevice --disable-avfilter --disable-swresample --enable-pthreads
  --enable-decoder=mpeg2video,adpcm_adx --enable-parser=mpegvideo
  --extra-cflags="-O2 -ftree-vectorize -mfloat-abi=hard -mfpu=neon -fno-short-enums"
)
stamp="$tag ${config[*]}"
export VITASDK="${VITASDK:-/usr/local/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

if [ ! -f "$ffmpeg/prefix/lib/libavcodec.a" ] || [ "$(cat "$ffmpeg/prefix/build-flags" 2>/dev/null)" != "$stamp" ]; then
  [ -d "$ffmpeg/src" ] || git clone -q --depth 1 --branch "$tag" https://github.com/FFmpeg/FFmpeg "$ffmpeg/src"
  git -C "$ffmpeg/src" fetch -q --depth 1 origin tag "$tag"
  git -C "$ffmpeg/src" checkout -q -f "$tag"
  git -C "$ffmpeg/src" clean -q -fdx
  rm -rf "$ffmpeg/prefix"
  (cd "$ffmpeg/src" && ./configure --prefix="$ffmpeg/prefix" "${config[@]}" && make -j"$(nproc)" && make install) > "$ffmpeg/build.log" 2>&1 ||
    { tail -40 "$ffmpeg/build.log" >&2; exit 1; }
  echo "$stamp" > "$ffmpeg/prefix/build-flags"
fi
echo "$ffmpeg/prefix"
