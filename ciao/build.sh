#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
source_dir="$(cygpath -u "$1")"
work_dir="$(cygpath -u "$2")"
prefix="$(cygpath -u "$3")"
export PATH=/clang64/bin:/usr/bin
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig:/clang64/lib/pkgconfig"
export ACLOCAL_PATH=/clang64/share/aclocal:/usr/share/aclocal
if [[ "${4:-build}" != skip ]]; then
  bash "$source_dir/win_native/build_scripts/build_deps.sh" "$work_dir/deps-src" "$prefix" libplist openssl zlib ffmpeg
fi
clang "$source_dir/ciao/fxc_compat.c" -O2 -static -ld3dcompiler -o "$work_dir/fxc.exe"
cmake -S "$source_dir" -B "$work_dir/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_C_FLAGS='-march=x86-64-v2 -mtune=generic' \
  -DCMAKE_CXX_FLAGS='-march=x86-64-v2 -mtune=generic' \
  -DOPENSSL_ROOT_DIR="$(cygpath -m "$prefix")" -DOPENSSL_USE_STATIC_LIBS=TRUE \
  -DLIBPLIST="$(cygpath -m "$prefix")/lib/libplist-2.0.a" \
  -DCMAKE_PREFIX_PATH="$(cygpath -m "$prefix");$(cygpath -m /clang64)" \
  -DUXPLAY_FXC="$(cygpath -m "$work_dir/fxc.exe")" \
  -DCMAKE_EXE_LINKER_FLAGS='-static -Wl,--gc-sections' -Wno-dev
cmake --build "$work_dir/build" -j 4
ctest --test-dir "$work_dir/build/win_native" --output-on-failure
python "$source_dir/ciao/tests/test_source_package.py"
pacman -Q > "$work_dir/toolchain-packages.txt"
