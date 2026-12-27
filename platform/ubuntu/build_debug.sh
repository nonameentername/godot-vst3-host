#!/bin/bash
set -e

echo TAG_VERSION=$TAG_VERSION
echo BUILD_SHA=$BUILD_SHA

dir=$(realpath .)

if [ ! -x "$dir/modules/vcpkg/vcpkg" ]; then
    "$dir/modules/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
fi

build_dir=$dir/build/linux/debug

cmake -S "$dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_VERBOSE_MAKEFILE=1 \
    -DVST3_HOST_BUILD_TESTS=ON

cmake --build "$build_dir" -j"$(nproc)"
