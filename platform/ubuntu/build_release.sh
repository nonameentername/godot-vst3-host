#!/bin/bash
set -e

echo TAG_VERSION=$TAG_VERSION
echo BUILD_SHA=$BUILD_SHA

dir=$(realpath .)

if [ ! -x "$dir/modules/vcpkg/vcpkg" ]; then
    "$dir/modules/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
fi

build_dir=$dir/build/linux/release

cmake -S "$dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_VERBOSE_MAKEFILE=1 \
    -DVST3_HOST_BUILD_TESTS=OFF

cmake --build "$build_dir" -j"$(nproc)"

out_dir=$dir/addons/audio-plugin-host/bin/linux/backends
mkdir -p "$out_dir"
cp -f "$build_dir/backends/libaudio_plugin_host_vst3.so" "$out_dir/"
