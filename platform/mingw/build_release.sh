#!/bin/bash
set -e

echo TAG_VERSION=$TAG_VERSION
echo BUILD_SHA=$BUILD_SHA

dir=$(realpath .)

if [ ! -x "$dir/modules/vcpkg/vcpkg" ]; then
    "$dir/modules/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
fi

build_dir=$dir/build/windows/release

cmake -S "$dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_VERBOSE_MAKEFILE=1 \
    -DCMAKE_SYSTEM_NAME=MinGW \
    -DVCPKG_CMAKE_SYSTEM_NAME=Windows \
    -DVCPKG_TARGET_ARCHITECTURE=x64 \
    -DVCPKG_TARGET_TRIPLET=x64-mingw-static \
    -DVCPKG_DEFAULT_TRIPLET=x64-mingw-static \
    -DVCPKG_HOST_TRIPLET=x64-linux \
    -DCMAKE_C_COMPILER=/usr/bin/x86_64-w64-mingw32-gcc \
    -DCMAKE_CXX_COMPILER=/usr/bin/x86_64-w64-mingw32-g++ \
    -DCMAKE_SYSROOT=/usr/x86_64-w64-mingw32 \
    -DVST3_HOST_BUILD_TESTS=OFF

cmake --build "$build_dir" -j"$(nproc)"

out_dir=$dir/addons/audio-plugin-host/bin/windows/backends
mkdir -p "$out_dir"
cp -f "$build_dir/backends/audio_plugin_host_vst3.dll" "$out_dir/"
