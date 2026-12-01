#!/bin/sh
# A minimal, static FFmpeg for the release build: only what SiN's movies need
# (AVI files with Cinepak or Indeo 5 video and PCM audio, GOG and the disc; Ogg
# files with Theora video and Vorbis audio, Steam; scaling to RGBA and
# resampling). LGPL, no external libraries, no system frameworks. Development
# builds can keep using Homebrew's FFmpeg.
#   sh work/tools/build_ffmpeg.sh [prefix]     (default: work/engine/build-ffmpeg)
# Then: FFMPEG_PREFIX=<prefix> sh work/engine/build_macos.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PREFIX=${1:-$HERE/../engine/build-ffmpeg}
VERSION=7.1.1
SHA256=733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
[ -f "$PREFIX/lib/pkgconfig/libavcodec.pc" ] && { echo "FFmpeg $VERSION already in $PREFIX"; exit 0; }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
curl -sSfL "https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz" -o "$WORK/ffmpeg.tar.xz"
echo "$SHA256  $WORK/ffmpeg.tar.xz" | shasum -a 256 -c -
tar -xf "$WORK/ffmpeg.tar.xz" -C "$WORK"
cd "$WORK/ffmpeg-$VERSION"
./configure --prefix="$PREFIX" --cc=clang \
	--enable-static --disable-shared --disable-programs --disable-doc --disable-network --disable-autodetect \
	--disable-everything \
	--enable-avformat --enable-avcodec --enable-swscale --enable-swresample \
	--enable-protocol=file --enable-demuxer=avi,ogg \
	--enable-decoder=cinepak,indeo5,pcm_u8,pcm_s16le,theora,vorbis
make -j"$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
make install
echo "FFmpeg $VERSION (minimal, static) installed in $PREFIX"
