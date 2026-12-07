#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build pinned main-branch dependencies as static libraries for the
# UxPlay Windows-native build (MSYS2 CLANG64, portable x86-64-v2 baseline:
# runs on any SSE4.2/POPCNT CPU — every Win10/11 x64 machine — while FFmpeg
# and OpenSSL still pick AVX2/etc. hot paths at runtime via CPU dispatch).
# Usage: build_deps.sh <source_root> <install_prefix> <step...>
set -euo pipefail

source_root="$1"
install_prefix="$2"
shift 2

export PATH=/clang64/bin:/usr/bin
export CC=clang CXX=clang++ AR=llvm-ar RANLIB=llvm-ranlib NM=llvm-nm STRIP=llvm-strip
export PKG_CONFIG_PATH="$install_prefix/lib/pkgconfig"
# libtool.m4 ships with the CLANG64 libtool package, not the MSYS one.
export ACLOCAL_PATH=/clang64/share/aclocal:/usr/share/aclocal
tuning_flags="-O3 -march=x86-64-v2 -mtune=generic"
jobs=8
mkdir -p "$install_prefix"

build_libplist()
{
    cd "$source_root/libplist"
    NOCONFIGURE=1 ./autogen.sh
    ./configure --prefix="$install_prefix" --enable-static --disable-shared \
        --without-cython --without-tools CFLAGS="$tuning_flags" CXXFLAGS="$tuning_flags"
    make -j"$jobs"
    make install
}

build_openssl()
{
    cd "$source_root/openssl"
    perl Configure mingw64 --prefix="$install_prefix" --libdir=lib \
        no-shared no-tests no-docs no-apps no-module no-legacy no-engine \
        CC=clang AR=llvm-ar RANLIB=llvm-ranlib CFLAGS="$tuning_flags"
    make -j"$jobs" build_libs
    make install_dev
}

build_ffmpeg()
{
    cd "$source_root/ffmpeg"
    ./configure --prefix="$install_prefix" \
        --cc=clang --cxx=clang++ --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip \
        --target-os=mingw32 --arch=x86_64 \
        --enable-static --disable-shared --disable-debug --disable-doc --disable-programs \
        --disable-autodetect --enable-w32threads --enable-d3d11va \
        --disable-everything --enable-network --enable-schannel --enable-zlib \
        --disable-avdevice --disable-avfilter --disable-swscale \
        --enable-avcodec --enable-avutil --enable-swresample --enable-avformat \
        --enable-protocol=file,http,https,tcp,tls,crypto,data \
        --enable-demuxer=hls,mov,mpegts,aac,mp3,wav,matroska \
        --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc \
        --enable-decoder=h264,hevc,aac,alac,pcm_s16le,pcm_f32le \
        --enable-parser=h264,hevc,aac \
        --enable-hwaccel=h264_d3d11va,h264_d3d11va2,hevc_d3d11va,hevc_d3d11va2 \
        --extra-cflags="$tuning_flags"
    make -j"$jobs"
    make install
}

build_zlib()
{
    cd "$source_root/zlib"
    make -f win32/Makefile.gcc -j"$jobs" CC=clang AR=llvm-ar RC=llvm-windres STRIP=llvm-strip CFLAGS="$tuning_flags -Wall" libz.a
    mkdir -p "$install_prefix/include" "$install_prefix/lib/pkgconfig"
    cp zlib.h zconf.h "$install_prefix/include/"
    cp libz.a "$install_prefix/lib/"
    cat > "$install_prefix/lib/pkgconfig/zlib.pc" <<EOF
prefix=$(cygpath -m "$install_prefix")
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: zlib
Description: zlib compression library
Version: 1.4
Libs: -L\${libdir} -lz
Cflags: -I\${includedir}
EOF
}

for step in "$@"
do
    echo "=== building $step"
    "build_$step"
done
echo "=== done: $*"
